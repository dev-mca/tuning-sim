"""Exhaust system behind the header (research.md §2.8a)."""

import pytest

from tuning_lab.dyno import SweepResult, run_sweep
from tuning_lab.engine_definition import load_engine
from tuning_lab.exhaust_system import OPEN_EXHAUST, Catalyst, ExhaustSystem, RearMuffler
from tuning_lab.paths import engine_path

QUIET = ExhaustSystem(front_silencer=True, rear_muffler=RearMuffler.CHAMBER)


def sweep(engine_id: str, system: ExhaustSystem | None) -> SweepResult:
    definition = load_engine(engine_path(engine_id))
    return run_sweep(definition, 2000.0, 6800.0, rate_rpm_s=1200.0, exhaust_system=system)


def test_the_default_system_is_the_reference() -> None:
    assert ExhaustSystem().restriction() == 1.0  # exactly: the golden files must not change


def test_every_part_adds_flow_resistance() -> None:
    assert ExhaustSystem(catalyst=Catalyst.SPORT).restriction() < 1.0
    assert ExhaustSystem(front_silencer=True).restriction() > 1.0
    assert 0.0 < OPEN_EXHAUST.restriction() < 0.5 < 1.0 < QUIET.restriction()


def test_an_open_exhaust_gives_a_naturally_aspirated_engine_only_a_few_kilowatts() -> None:
    stock = sweep("i6_30_na", None).power_w.max()
    opened = sweep("i6_30_na", OPEN_EXHAUST).power_w.max()
    quiet = sweep("i6_30_na", QUIET).power_w.max()
    assert quiet < stock < opened
    assert opened - stock == pytest.approx(2.5e3, abs=2.0e3)


def test_less_pressure_behind_the_turbine_spools_the_turbo_earlier() -> None:
    stock = sweep("i6_30_turbo", None)
    opened = sweep("i6_30_turbo", OPEN_EXHAUST)
    # While the turbo spools up (wastegate shut) the open system has more boost ...
    assert (opened.manifold_pressure_pa[:5] > stock.manifold_pressure_pa[:5] + 4.0e3).all()
    # ... in the middle the controller holds the same target, at the top pumping losses count.
    assert opened.power_w.max() > stock.power_w.max() + 1.0e3
