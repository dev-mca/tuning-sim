"""Turbo, wastegate, blow-off valve and knock (docs/plan.md iteration 8, research.md §4, §5)."""

from dataclasses import replace
from itertools import pairwise

import pytest

from tuning_lab import units
from tuning_lab.charging import (
    compressor_head_j_kg,
    compressor_pressure_ratio,
    compressor_work_j_kg,
    turbine_efficiency,
    turbine_inlet_pressure_pa,
)
from tuning_lab.charging_parameters import BlowOffType, ChargingParameters, CompressorParameters
from tuning_lab.constants import AMBIENT_PRESSURE_PA
from tuning_lab.dyno import SpeedController, run_hold
from tuning_lab.ecu import KnockSettings, LaunchSettings, Tune
from tuning_lab.engine_definition import EngineDefinition, load_engine
from tuning_lab.knock import KnockDetector, knock_limit_deg
from tuning_lab.mvm import torque_to_bmep_pa
from tuning_lab.paths import engine_path
from tuning_lab.simulation import EngineSimulation, SimulationState

CLOSED_THROTTLE = 0.05
TIP_IN_S = 0.5


@pytest.fixture(scope="module")
def turbo() -> EngineDefinition:
    return load_engine(engine_path("i6_30_turbo"))


@pytest.fixture(scope="module")
def charging(turbo: EngineDefinition) -> ChargingParameters:
    assert turbo.charging is not None
    return turbo.charging


@pytest.fixture(scope="module")
def compressor(charging: ChargingParameters) -> CompressorParameters:
    return charging.compressor


def tip_in(
    definition: EngineDefinition,
    rpm: float,
    duration_s: float,
    tune: Tune | None = None,
    lift_off_s: float = 1.0e9,
) -> list[SimulationState]:
    """Holds the speed; the throttle opens at 0.5 s and closes at lift_off_s."""
    setpoint = units.rpm_to_rad_s(rpm)
    simulation = EngineSimulation(definition, tune, initial_speed_rad_s=setpoint)
    controller = SpeedController(definition.inertia_kg_m2)
    load = 0.0
    states = []
    for step in range(round(duration_s / simulation.time_step_s)):
        time_s = step * simulation.time_step_s
        state = simulation.step(1.0 if TIP_IN_S <= time_s < lift_off_s else CLOSED_THROTTLE, load)
        load = controller.update(state.speed_rad_s, setpoint, simulation.time_step_s)
        states.append(state)
    return states


def boost_kpa(state: SimulationState) -> float:
    assert state.charging is not None
    return units.pa_to_kpa(state.charging.boost_pressure_pa)


def surge_cycles_in(states: list[SimulationState]) -> int:
    """Audible surge cycles (reversed compressor flow under boost)."""
    surging = [s.charging.surging for s in states if s.charging is not None]
    return sum(1 for a, b in pairwise(surging) if b and not a)


# --- building blocks -----------------------------------------------------------------------


def test_compressor_pressure_falls_from_peak_to_choke(compressor: CompressorParameters) -> None:
    u = 350.0
    peak = compressor.peak_flow_coefficient * u
    choke = compressor.choke_flow_coefficient * u
    assert compressor_head_j_kg(u, peak, compressor) == pytest.approx(
        compressor.head_coefficient * u * u
    )
    assert compressor_head_j_kg(u, choke, compressor) == pytest.approx(0.0, abs=1.0e-6)
    assert compressor_head_j_kg(u, 0.5 * peak, compressor) < compressor_head_j_kg(
        u, peak, compressor
    )


def test_compressor_head_is_continuous_at_peak_and_zero_flow(
    compressor: CompressorParameters,
) -> None:
    u, step = 350.0, 1.0e-6
    for velocity in (0.0, compressor.peak_flow_coefficient * u):
        below = compressor_head_j_kg(u, velocity - step, compressor)
        above = compressor_head_j_kg(u, velocity + step, compressor)
        assert below == pytest.approx(above, rel=1.0e-5)


def test_standing_compressor_is_only_a_flow_resistance(compressor: CompressorParameters) -> None:
    assert compressor_head_j_kg(0.0, 40.0, compressor) < 0.0
    assert compressor_pressure_ratio(0.0) == 1.0


def test_compressor_efficiency_is_realistic(compressor: CompressorParameters) -> None:
    u = 350.0
    efficiencies = [
        compressor_head_j_kg(u, phi * u, compressor) / compressor_work_j_kg(u, phi * u, compressor)
        for phi in (0.10, 0.15, 0.20, 0.25, 0.30)
    ]
    assert 0.70 <= max(efficiencies) <= 0.82
    assert efficiencies[-1] < max(efficiencies)  # drops towards choke


def test_turbine_builds_back_pressure_with_flow() -> None:
    low = turbine_inlet_pressure_pa(0.05, 1100.0, 1.05e5, 3.2e-5)
    high = turbine_inlet_pressure_pa(0.15, 1100.0, 1.05e5, 3.2e-5)
    assert 1.05e5 < low < high
    assert turbine_inlet_pressure_pa(0.0, 1100.0, 1.05e5, 3.2e-5) == pytest.approx(1.05e5)


def test_turbine_efficiency_peaks_at_the_optimal_ratio(charging: ChargingParameters) -> None:
    turbine = charging.turbine
    best = turbine.optimal_blade_speed_ratio
    assert turbine_efficiency(best, turbine) == pytest.approx(turbine.peak_efficiency)
    assert turbine_efficiency(0.5 * best, turbine) < turbine.peak_efficiency
    assert turbine_efficiency(3.0 * best, turbine) == 0.0


# --- plausibility of the presets --------------------------------------------------------------


@pytest.mark.parametrize("engine_id", ["i6_30_turbo", "i4_20_turbo"])
def test_full_boost_operating_point_is_plausible(engine_id: str) -> None:
    definition = load_engine(engine_path(engine_id))
    state = run_hold(definition, 4000.0, 1.0, 3.0)
    assert state.charging is not None
    bmep = units.pa_to_bar(
        torque_to_bmep_pa(state.engine.brake_torque_nm, definition.displacement_m3)
    )
    assert 18.0 <= bmep <= 25.0  # research.md §10, production turbo
    assert 100_000 <= units.rad_s_to_rpm(state.charging.shaft_speed_rad_s) <= 250_000
    assert boost_kpa(state) == pytest.approx(units.pa_to_kpa(state.command.boost_target_pa), abs=2)
    assert 30.0 <= units.kelvin_to_celsius(state.charging.charge_temperature_k) <= 70.0
    assert 700.0 <= units.kelvin_to_celsius(state.engine.exhaust_temperature_k) <= 1000.0
    assert state.knock_index == 0.0  # the stock tune does not knock


# --- acceptance criteria of iteration 8 --------------------------------------------------------


def test_turbo_lag_is_visible_and_longer_at_low_speed(turbo: EngineDefinition) -> None:
    def time_to_90_percent(rpm: float) -> float:
        states = tip_in(turbo, rpm, 3.5)
        final = states[-1].engine.brake_torque_nm
        reached = next(
            s for s in states if s.time_s > TIP_IN_S and s.engine.brake_torque_nm > 0.9 * final
        )
        return reached.time_s - TIP_IN_S

    slow, fast = time_to_90_percent(2000.0), time_to_90_percent(4500.0)
    assert slow > 1.0
    assert 0.2 < fast < 0.8


def test_badly_tuned_pid_oscillates(turbo: EngineDefinition) -> None:
    def swing_kpa(tune: Tune | None) -> float:
        settled = [boost_kpa(s) for s in tip_in(turbo, 3500.0, 3.5, tune)[2000:]]
        return max(settled) - min(settled)

    stock = Tune.from_tables(turbo.tables)
    aggressive = replace(stock, boost=replace(stock.boost, kp_per_pa=1.0e-5, ki_per_pa_s=3.0e-4))
    assert swing_kpa(None) < 2.0
    assert swing_kpa(aggressive) > 15.0


def test_too_much_advance_under_boost_knocks_and_costs_power(turbo: EngineDefinition) -> None:
    stock = Tune.from_tables(turbo.tables)

    def run(offset_deg: float, control: bool) -> SimulationState:
        tune = replace(
            stock,
            ignition=stock.ignition.with_offset(offset_deg),
            knock=KnockSettings(control_enabled=control),
        )
        return tip_in(turbo, 3500.0, 3.0, tune)[-1]

    base = run(0.0, control=False)
    assert run(3.0, control=False).knock_index > 0.0  # research.md §4.3: +3 deg knocks
    knocking = run(10.0, control=False)
    assert knocking.knock_index > 2.0
    assert knocking.engine.brake_torque_nm < 0.95 * base.engine.brake_torque_nm
    protected = run(10.0, control=True)
    assert protected.command.knock_retard_deg > 4.0
    assert protected.engine.brake_torque_nm > knocking.engine.brake_torque_nm


def test_higher_octane_allows_more_advance(turbo: EngineDefinition) -> None:
    stock = Tune.from_tables(turbo.tables)
    advanced = replace(
        stock, ignition=stock.ignition.with_offset(6.0), knock=KnockSettings(False, 102.0)
    )
    assert tip_in(turbo, 3500.0, 3.0, advanced)[-1].knock_index == 0.0


# --- blow-off valve and surge ----------------------------------------------------------------


def test_compressor_surges_only_without_a_blow_off_valve(turbo: EngineDefinition) -> None:
    stock = Tune.from_tables(turbo.tables)
    without = replace(stock, boost=replace(stock.boost, blow_off=BlowOffType.NONE))
    lift_off_s = 2.0

    def reversals_after_lift_off(tune: Tune) -> int:
        states = tip_in(turbo, 3000.0, 3.0, tune, lift_off_s)
        return surge_cycles_in([s for s in states if s.time_s > lift_off_s])

    # The throttle shuts within one time step, faster than the valve can open: one hiccup.
    assert reversals_after_lift_off(stock) <= 1
    surge_cycles = reversals_after_lift_off(without)
    assert 5 <= surge_cycles <= 25  # flutter with 5-25 Hz (research.md §6.6)


def test_wastegate_without_duty_limits_boost_to_the_spring(turbo: EngineDefinition) -> None:
    stock = Tune.from_tables(turbo.tables)
    assert stock.wastegate_duty is not None
    spring_only = replace(
        stock,
        wastegate_duty=stock.wastegate_duty.filled(0.0),
        boost=replace(stock.boost, closed_loop=False),
    )
    boost = boost_kpa(tip_in(turbo, 4000.0, 3.0, spring_only)[-1])
    assert 140.0 < boost < 170.0  # 101 kPa + 40 kPa spring + part of the 25 kPa span


def test_two_step_builds_boost_while_standing(turbo: EngineDefinition) -> None:
    def boost_after(launch: LaunchSettings) -> float:
        simulation = EngineSimulation(turbo, replace(Tune.from_tables(turbo.tables), launch=launch))
        simulation.set_launch_switch(True)
        for _ in range(3000):
            state = simulation.step(1.0, 0.0)
        return boost_kpa(state)

    launch = LaunchSettings(
        enabled=True, launch_speed_rad_s=units.rpm_to_rad_s(4000.0), retard_deg=15.0
    )
    assert boost_after(launch) > units.pa_to_kpa(AMBIENT_PRESSURE_PA) + 30.0


def test_turbo_barely_turns_at_idle_and_does_not_surge(turbo: EngineDefinition) -> None:
    simulation = EngineSimulation(turbo)
    states = [simulation.step(0.0, 0.0) for _ in range(6000)]
    assert 650.0 < units.rad_s_to_rpm(states[-1].speed_rad_s) < 950.0
    assert surge_cycles_in(states[3000:]) == 0


# --- knock model -------------------------------------------------------------------------------


def test_knock_limit_follows_the_drivers(i6: EngineDefinition) -> None:
    speed = units.rpm_to_rad_s(4000.0)

    def limit(
        pressure_pa: float = 1.0e5,
        temperature_k: float = 298.15,
        lambda_value: float = 0.88,
        octane: float = 95.0,
    ) -> float:
        return knock_limit_deg(
            speed, pressure_pa, temperature_k, lambda_value, 30.0, octane, i6.knock
        )

    assert limit(pressure_pa=1.5e5) < limit()
    assert limit(temperature_k=330.0) < limit()
    assert limit(lambda_value=1.0) < limit()
    assert limit(octane=102.0) > limit()


def test_single_bad_time_steps_are_not_knock(i6: EngineDefinition) -> None:
    detector = KnockDetector(i6.knock)
    for _ in range(3):
        detector.update(4.0, 1.0e-3)
    assert detector.index == 0.0
    for _ in range(200):
        detector.update(4.0, 1.0e-3)
    assert detector.index > 1.0
