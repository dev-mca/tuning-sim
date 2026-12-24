"""Knock integral after Livengood-Wu (docs/research.md §4.2)."""

import numpy as np
import pytest

from tuning_lab import units
from tuning_lab.paths import engine_path
from tuning_lab.zero_d.autoignition import (
    AutoignitionResult,
    end_gas_temperature_k,
    ignition_delay_s,
    livengood_wu,
)
from tuning_lab.zero_d.cylinder import ZeroDOperatingPoint, simulate_cycle
from tuning_lab.zero_d.parameters import load_zero_d_engine

WARM_CHARGE_K = 318.0


def turbo_knock(
    ignition_offset_deg: float = 0.0,
    octane_ron: float = 95.0,
    map_kpa: float = 175.0,
    charge_k: float = WARM_CHARGE_K,
) -> AutoignitionResult:
    """i6_30_turbo at 4000 1/min, stock ignition at 175 kPa plus the offset."""
    engine = load_zero_d_engine(engine_path("i6_30_turbo"))
    tables = engine.definition.tables
    speed = units.rpm_to_rad_s(4000.0)
    stock_map_pa = units.kpa_to_pa(175.0)
    cycle = simulate_cycle(
        engine,
        ZeroDOperatingPoint(
            speed_rad_s=speed,
            intake_pressure_pa=units.kpa_to_pa(map_kpa),
            ignition_deg=tables.ignition.lookup(speed, stock_map_pa) + ignition_offset_deg,
            lambda_value=tables.lambda_target.lookup(speed, stock_map_pa),
            intake_temperature_k=charge_k,
        ),
    )
    return livengood_wu(cycle, octane_ron)


def test_ignition_delay_matches_the_formula_by_hand() -> None:
    # ON 100, 1 atm, T = 3800 K: tau = 17.68 ms * e
    assert ignition_delay_s(101_325.0, 3800.0, 100.0) == pytest.approx(17.68e-3 * np.e)


def test_ignition_delay_falls_with_pressure_and_heat_and_rises_with_octane() -> None:
    base = ignition_delay_s(40e5, 850.0, 95.0)
    assert ignition_delay_s(60e5, 850.0, 95.0) < base
    assert ignition_delay_s(40e5, 900.0, 95.0) < base
    assert ignition_delay_s(40e5, 850.0, 98.0) > base


def test_end_gas_temperature_is_isentropic() -> None:
    # 20:1 with gamma ~ 1.3 from 350 K: about 350 * 20^0.23 = 700 K
    temperature = end_gas_temperature_k(np.linspace(1e5, 20e5, 2000), 350.0, 1e5)
    assert temperature[0] == pytest.approx(350.0)
    assert 640.0 < temperature[-1] < 740.0


def test_stock_turbo_ignition_sits_at_the_knock_limit_like_in_the_mean_value_model() -> None:
    # Independent check of the simplified limit in tuning_lab.knock (§4.3).
    assert turbo_knock(-6.0).integral < 0.8
    assert turbo_knock().integral == pytest.approx(1.0, abs=0.15)
    advanced = turbo_knock(+3.0)
    assert advanced.knocks
    assert advanced.knock_angle_deg is not None
    assert 0.0 < advanced.knock_angle_deg < 45.0


def test_octane_boost_and_charge_temperature_move_the_knock_limit() -> None:
    base = turbo_knock(+3.0).integral
    assert turbo_knock(+3.0, octane_ron=102.0).integral < base
    assert turbo_knock(+3.0, map_kpa=200.0).integral > base
    assert turbo_knock(+3.0, charge_k=348.0).integral > base
