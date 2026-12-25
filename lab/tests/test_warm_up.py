"""Cold start: thick oil, raised idle and late ignition until the catalyst converts (§3.6)."""

from collections.abc import Callable

import pytest

from tuning_lab import units
from tuning_lab.constants import AMBIENT_TEMPERATURE_K, WARM_ENGINE_TEMPERATURE_K
from tuning_lab.engine_definition import EngineDefinition, load_engine
from tuning_lab.mvm import exhaust_port_temperature_k
from tuning_lab.paths import engine_path
from tuning_lab.simulation import EngineSimulation, SimulationState
from tuning_lab.warm_up import coldness


@pytest.fixture(scope="module")
def engine() -> EngineDefinition:
    return load_engine(engine_path("i6_30_na"))


@pytest.fixture(scope="module")
def cold_run(engine: EngineDefinition) -> list[SimulationState]:
    simulation = EngineSimulation(engine)
    simulation.restart(cold=True)
    return [simulation.step(0.0, 0.0) for _ in range(30_000)]


def mean(states: list[SimulationState], value: Callable[[SimulationState], float]) -> float:
    return sum(map(value, states)) / len(states)


def rpm(state: SimulationState) -> float:
    return units.rad_s_to_rpm(state.speed_rad_s)


def test_coldness_runs_from_ambient_to_the_thermostat() -> None:
    assert coldness(AMBIENT_TEMPERATURE_K) == 1.0
    assert coldness(WARM_ENGINE_TEMPERATURE_K) == 0.0
    assert coldness(200.0) == 1.0
    assert coldness(400.0) == 0.0


def test_little_flow_loses_much_heat_in_the_ports() -> None:
    idle = exhaust_port_temperature_k(1280.0, 363.15, 0.004, 3.0)
    full_load = exhaust_port_temperature_k(1280.0, 363.15, 0.2, 3.0)
    assert idle < 900.0
    assert full_load > 1260.0
    assert exhaust_port_temperature_k(1280.0, 363.15, 0.0, 3.0) == 363.15


def test_warm_idle_has_a_plausible_exhaust_temperature(engine: EngineDefinition) -> None:
    simulation = EngineSimulation(engine)
    state = [simulation.step(0.0, 0.0) for _ in range(5000)][-1]
    assert 400.0 < units.kelvin_to_celsius(state.engine.exhaust_temperature_k) < 700.0


def test_a_warm_engine_never_sees_the_warm_up_control(engine: EngineDefinition) -> None:
    simulation = EngineSimulation(engine)
    states = [simulation.step(0.0, 0.0) for _ in range(2000)]
    assert all(s.command.idle_air == 0.0 and not s.command.catalyst_heating for s in states)
    assert states[-1].engine_temperature_k == WARM_ENGINE_TEMPERATURE_K


def test_cold_start_raises_the_idle_until_the_catalyst_is_hot(
    cold_run: list[SimulationState],
) -> None:
    heating = cold_run[6000:9000]
    after = cold_run[25_000:30_000]
    assert all(s.command.catalyst_heating for s in heating)
    assert not any(s.command.catalyst_heating for s in after)
    assert mean(heating, rpm) == pytest.approx(1200.0, abs=40.0)
    assert mean(after, rpm) == pytest.approx(895.0, abs=30.0)  # still cold, so still above 750
    light_off = next(s for s in cold_run if not s.command.catalyst_heating)
    assert 8.0 < light_off.time_s < 20.0
    assert units.kelvin_to_celsius(light_off.catalyst_temperature_k) == pytest.approx(450.0, abs=1)


def test_heating_ignites_late_and_runs_hotter(cold_run: list[SimulationState]) -> None:
    heating, after = cold_run[8000], cold_run[29_000]
    assert heating.command.ignition_deg < after.command.ignition_deg - 2.0
    assert heating.engine.exhaust_temperature_k > after.engine.exhaust_temperature_k + 100.0


def test_no_fuel_cut_disturbs_the_first_seconds(cold_run: list[SimulationState]) -> None:
    assert not any(s.command.fuel_cut for s in cold_run[:9000])


def test_the_engine_warms_up_faster_under_load(engine: EngineDefinition) -> None:
    def temperature_after_10_s(throttle: float) -> float:
        simulation = EngineSimulation(engine)
        simulation.restart(cold=True)
        load = 0.0
        for _ in range(10_000):
            state = simulation.step(throttle, load)
            load = max(0.0, 2.0 * (state.speed_rad_s - 300.0)) if throttle > 0.0 else 0.0
        return state.engine_temperature_k

    idling, driving = temperature_after_10_s(0.0), temperature_after_10_s(0.6)
    assert idling > AMBIENT_TEMPERATURE_K
    assert driving - AMBIENT_TEMPERATURE_K > 3.0 * (idling - AMBIENT_TEMPERATURE_K)


def test_a_warm_restart_catches_at_idle(engine: EngineDefinition) -> None:
    simulation = EngineSimulation(engine)
    simulation.restart(cold=False)
    states = [simulation.step(0.0, 0.0) for _ in range(5000)]
    assert min(rpm(s) for s in states) > 400.0
    assert rpm(states[-1]) == pytest.approx(765.0, abs=40.0)
