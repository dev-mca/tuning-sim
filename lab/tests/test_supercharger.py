"""Belt-driven superchargers (docs/research.md §5.5, plan.md iteration 9)."""

from dataclasses import replace
from functools import cache

import pytest

from tuning_lab import units
from tuning_lab.constants import AMBIENT_PRESSURE_PA
from tuning_lab.dyno import SpeedController
from tuning_lab.engine_definition import EngineDefinition, load_engine
from tuning_lab.paths import engine_path
from tuning_lab.simulation import EngineSimulation, SimulationState
from tuning_lab.supercharger import Supercharger

ROOTS = "i6_30_roots"
CENTRIFUGAL = "i6_30_centrifugal"
V8 = "v8_62_supercharged"
ALL = (ROOTS, CENTRIFUGAL, V8)
CLOSED_THROTTLE = 0.05


@cache
def engine(engine_id: str) -> EngineDefinition:
    return load_engine(engine_path(engine_id))


def hold(
    definition: EngineDefinition,
    rpm: float,
    throttle_steps: tuple[tuple[float, float], ...],
    belt_ratio: float | None = None,
) -> list[SimulationState]:
    """Held at one speed; throttle_steps are (duration s, throttle) one after the other."""
    setpoint = units.rpm_to_rad_s(rpm)
    simulation = EngineSimulation(definition, initial_speed_rad_s=setpoint)
    if belt_ratio is not None:
        simulation.set_belt_ratio(belt_ratio)
    controller = SpeedController(definition.inertia_kg_m2)
    load = 0.0
    states = []
    for duration, throttle in throttle_steps:
        for _ in range(round(duration / simulation.time_step_s)):
            state = simulation.step(throttle, load)
            load = controller.update(state.speed_rad_s, setpoint, simulation.time_step_s)
            states.append(state)
    return states


def full_load(engine_id: str, rpm: float, belt_ratio: float | None = None) -> SimulationState:
    return hold(engine(engine_id), rpm, ((3.0, 1.0),), belt_ratio)[-1]


def time_to_95_percent_s(engine_id: str, rpm: float) -> float:
    """From opening the throttle to 95 % of the final manifold pressure."""
    states = hold(engine(engine_id), rpm, ((1.0, 0.12), (4.0, 1.0)))
    target = 0.95 * states[-1].manifold_pressure_pa
    opened = states[999].time_s
    return next(s.time_s for s in states[1000:] if s.manifold_pressure_pa >= target) - opened


def test_boost_is_there_without_turbo_lag() -> None:
    supercharged = time_to_95_percent_s(ROOTS, 2000.0)
    assert supercharged < 0.45
    assert supercharged < 0.3 * time_to_95_percent_s("i6_30_turbo", 2000.0)


def test_roots_boost_is_flat_and_centrifugal_boost_grows_with_speed() -> None:
    def gauge_kpa(engine_id: str, rpm: float) -> float:
        return units.pa_to_kpa(full_load(engine_id, rpm).manifold_pressure_pa - AMBIENT_PRESSURE_PA)

    assert gauge_kpa(ROOTS, 2000.0) == pytest.approx(gauge_kpa(ROOTS, 5000.0), rel=0.15)
    # Pressure rise goes with the tip speed squared: 2.5x speed gives about 6x boost.
    assert gauge_kpa(CENTRIFUGAL, 6000.0) > 4.0 * gauge_kpa(CENTRIFUGAL, 2500.0)


@pytest.mark.parametrize("engine_id", ALL)
def test_drive_power_comes_from_the_crankshaft(engine_id: str) -> None:
    state = full_load(engine_id, 5500.0)
    charger = state.supercharger
    assert charger is not None
    definition = engine(engine_id)
    losses = state.engine.indicated_torque_nm - state.engine.brake_torque_nm
    without_charger = (
        state.engine.friction_torque_nm
        + state.engine.pumping_torque_nm
        + definition.accessory_torque_nm
    )
    assert losses - without_charger == pytest.approx(charger.drive_torque_nm, rel=0.01)
    power_kw = units.w_to_kw(charger.drive_torque_nm * state.speed_rad_s)
    assert 5.0 < power_kw < 45.0


def test_screw_needs_less_drive_power_than_roots_for_the_same_air() -> None:
    definition = engine(ROOTS)
    assert definition.supercharger is not None
    assert definition.supercharger.displacement is not None
    screw = replace(
        definition,
        supercharger=replace(
            definition.supercharger,
            displacement=replace(definition.supercharger.displacement, isentropic_efficiency=0.72),
        ),
    )
    roots_state = hold(definition, 4000.0, ((3.0, 1.0),))[-1]
    screw_state = hold(screw, 4000.0, ((3.0, 1.0),))[-1]
    assert roots_state.supercharger is not None
    assert screw_state.supercharger is not None
    assert screw_state.supercharger.drive_torque_nm < 0.9 * roots_state.supercharger.drive_torque_nm
    assert screw_state.manifold_temperature_k < roots_state.manifold_temperature_k


@pytest.mark.parametrize("engine_id", ALL)
def test_smaller_pulley_gives_more_boost_and_costs_more_torque(engine_id: str) -> None:
    parameters = engine(engine_id).supercharger
    assert parameters is not None
    stock = full_load(engine_id, 4500.0)
    faster = full_load(engine_id, 4500.0, belt_ratio=1.15 * parameters.belt_ratio)
    assert stock.supercharger is not None
    assert faster.supercharger is not None
    assert faster.manifold_pressure_pa > stock.manifold_pressure_pa + 5.0e3
    assert faster.supercharger.drive_torque_nm > stock.supercharger.drive_torque_nm
    assert faster.supercharger.speed_rad_s > 1.1 * stock.supercharger.speed_rad_s


@pytest.mark.parametrize("engine_id", ALL)
def test_bypass_unloads_the_charger_at_part_load(engine_id: str) -> None:
    states = hold(engine(engine_id), 3000.0, ((1.5, 1.0), (1.0, CLOSED_THROTTLE)))
    loaded = states[1499].supercharger
    unloaded = states[-1].supercharger
    assert loaded is not None
    assert unloaded is not None
    assert loaded.bypass_opening < 0.05
    assert unloaded.bypass_opening > 0.9
    assert unloaded.boost_pressure_pa < AMBIENT_PRESSURE_PA + 1.5e4
    if engine(engine_id).supercharger.displacement is not None:  # type: ignore[union-attr]
        # A centrifugal wheel saves nothing: through the open bypass it even moves more air.
        assert unloaded.drive_torque_nm < 0.4 * loaded.drive_torque_nm


@pytest.mark.parametrize("engine_id", ALL)
def test_lift_off_does_not_spike_the_charge_pressure(engine_id: str) -> None:
    states = hold(engine(engine_id), 6000.0, ((1.5, 1.0), (0.5, CLOSED_THROTTLE)))
    steady = states[1499].supercharger
    assert steady is not None
    peak = max(s.supercharger.boost_pressure_pa for s in states[1500:] if s.supercharger)
    assert peak < steady.boost_pressure_pa + 3.5e4


@pytest.mark.parametrize("engine_id", ALL)
def test_engine_idles_with_the_charger_turning(engine_id: str) -> None:
    definition = engine(engine_id)
    simulation = EngineSimulation(definition)
    speeds = [units.rad_s_to_rpm(simulation.step(0.0, 0.0).speed_rad_s) for _ in range(8000)]
    idle = units.rad_s_to_rpm(definition.idle_speed_rad_s)
    assert speeds[-1] == pytest.approx(idle, abs=80.0)
    assert max(speeds[-2000:]) - min(speeds[-2000:]) < 20.0


def test_stock_tunes_do_not_knock_and_reach_plausible_power() -> None:
    v8 = full_load(V8, 6000.0)
    power_kw = units.w_to_kw(v8.engine.brake_torque_nm * v8.speed_rad_s)
    assert 400.0 < power_kw < 520.0
    for engine_id in ALL:
        assert full_load(engine_id, 5000.0).knock_index == 0.0


def test_belt_ratio_is_ignored_without_a_supercharger() -> None:
    simulation = EngineSimulation(engine("i6_30_na"))
    simulation.set_belt_ratio(3.0)
    assert simulation.step(1.0, 0.0).supercharger is None


def test_standing_engine_has_finite_drive_torque() -> None:
    parameters = engine(ROOTS).supercharger
    assert parameters is not None
    charger = Supercharger(parameters)
    charger.update_valves(0.0, AMBIENT_PRESSURE_PA, 0.0, 1e-3)
    charger.integrate_air_path(0.0, 1e-4)
    charger.update_shaft(0.0, 300.0, 0.0, AMBIENT_PRESSURE_PA, 1e-3)
    assert charger.drive_torque_nm == pytest.approx(parameters.drag_torque_nm)
    assert charger.boost_pressure_pa == pytest.approx(AMBIENT_PRESSURE_PA)
