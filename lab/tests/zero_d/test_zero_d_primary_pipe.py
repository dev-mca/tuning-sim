"""Pressure waves in the exhaust primary (docs/research.md §7.6a)."""

import math

import pytest

from tuning_lab import units
from tuning_lab.engine_definition import load_engine
from tuning_lab.mvm import EngineModel
from tuning_lab.paths import engine_path
from tuning_lab.zero_d.header_tuning import HeaderTuning, header_gain
from tuning_lab.zero_d.primary_pipe import (
    PrimaryPipe,
    PrimaryPipeState,
    collector_reflection,
    return_angle_deg,
    sound_speed_m_s,
)

MEAN_PRESSURE_PA = 1.0e5
SOUND_SPEED_M_S = 600.0
TIME_STEP_S = 1.0e-5
SMALL_PORT_M3 = 1.0e-7


@pytest.fixture(scope="module")
def tuning() -> HeaderTuning:
    return HeaderTuning.for_engine(engine_path("i6_30_na"))


def pressures(pipe: PrimaryPipe, pulse_steps: int, steps: int) -> list[float]:
    """Gauge pressure at the valve while a flow pulse enters the pipe."""
    state = PrimaryPipeState(pipe, TIME_STEP_S, MEAN_PRESSURE_PA)
    result = []
    for step in range(steps):
        flow = 0.05 if step < pulse_steps else 0.0
        state.advance(flow, MEAN_PRESSURE_PA, SOUND_SPEED_M_S)
        result.append(state.port_pressure_pa - MEAN_PRESSURE_PA)
    return result


def test_the_collector_reflects_inverted() -> None:
    assert collector_reflection(0.04, 3, 0.05) == pytest.approx(-0.5616, abs=1e-4)
    # A pipe that simply continues with the same diameter reflects nothing.
    assert collector_reflection(0.04, 1, 0.04) == pytest.approx(0.0)


def test_sound_speed_and_return_angle_have_the_right_size() -> None:
    assert 550.0 < sound_speed_m_s(1000.0) < 700.0
    # 2 * 0.6 m / 600 m/s = 2 ms, which are 72 deg at 6000 1/min.
    assert return_angle_deg(0.6, 600.0, units.rpm_to_rad_s(6000.0)) == pytest.approx(72.0)


def test_a_flow_pulse_gives_the_acoustic_pressure_and_returns_as_suction() -> None:
    pipe = PrimaryPipe(length_m=0.6, diameter_m=0.04, reflection=-0.5, port_volume_m3=SMALL_PORT_M3)
    gauge = pressures(pipe, pulse_steps=20, steps=260)
    outgoing = SOUND_SPEED_M_S / pipe.area_m2 * 0.05  # p = c mdot / A
    assert gauge[10] == pytest.approx(outgoing, rel=0.01)
    assert gauge[150] == pytest.approx(0.0, abs=1.0)  # quiet until the wave is back
    # At the closed valve the returning wave doubles: 2 r p.
    assert gauge[210] == pytest.approx(2.0 * -0.5 * outgoing, rel=0.02)


def test_waves_die_out() -> None:
    pipe = PrimaryPipe(length_m=0.6, diameter_m=0.04, reflection=-0.56)
    assert max(abs(p) for p in pressures(pipe, 20, 6000)[-200:]) < 1.0


def test_the_best_length_shrinks_with_engine_speed(tuning: HeaderTuning) -> None:
    def best_length_m(speed_rpm: float) -> float:
        lengths = (0.45, 0.65, 0.85, 1.05, 1.25)
        return max(lengths, key=lambda length: header_gain(tuning, (speed_rpm, length)))

    assert best_length_m(7000.0) < best_length_m(4500.0)


def test_the_generated_table_matches_the_model(tuning: HeaderTuning) -> None:
    table = tuning.engine.definition.tables.header_gain
    assert table is not None
    for speed_rpm, length_m in ((3000.0, 0.95), (6000.0, 0.85), (5000.0, 0.55)):
        stored = table.lookup(units.rpm_to_rad_s(speed_rpm), length_m)
        assert header_gain(tuning, (speed_rpm, length_m)) == pytest.approx(stored, abs=1e-4)


def test_stock_header_leaves_the_mean_value_model_unchanged() -> None:
    definition = load_engine(engine_path("i6_30_na"))
    model = EngineModel(definition)
    speed = units.rpm_to_rad_s(5500.0)
    ve = definition.tables.ve.lookup(speed, 1.0e5)
    point = (speed, 1.0e5, 298.15)
    density_and_volume = 1.0e5 / (287.05 * 298.15) * definition.displacement_m3
    assert model.air_mass_per_cycle_kg(*point) == pytest.approx(ve * density_and_volume, rel=1e-3)
    stock = model.air_mass_per_cycle_kg(*point)
    model.primary_length_m = 0.95
    longer = model.air_mass_per_cycle_kg(*point)
    assert 1.03 < longer / stock < 1.10
    # At part load the exhaust pulses are weaker, and so is the effect.
    model.primary_length_m = definition.primary_length_m
    part_stock = model.air_mass_per_cycle_kg(speed, 4.0e4, 298.15)
    model.primary_length_m = 0.95
    part = model.air_mass_per_cycle_kg(speed, 4.0e4, 298.15) / part_stock
    assert 1.0 < part < longer / stock


def test_turbo_engines_have_no_header_tuning() -> None:
    definition = load_engine(engine_path("i6_30_turbo"))
    assert definition.tables.header_gain is None
    model = EngineModel(definition)
    stock = model.air_mass_per_cycle_kg(500.0, 1.5e5, 310.0)
    model.primary_length_m = 1.0
    assert model.air_mass_per_cycle_kg(500.0, 1.5e5, 310.0) == stock
    assert math.isfinite(stock)
