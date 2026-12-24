"""Exhaust pulse shapes for the sound (docs/research.md §7.5)."""

import json

import numpy as np
import pytest

from tuning_lab.paths import SHARED_DIR
from tuning_lab.zero_d.exhaust_pulse import exhaust_event_duration_deg, exhaust_pulse_shape
from tuning_lab.zero_d.parameters import ZeroDEngine, load_zero_d_engine

POINTS = 49


@pytest.fixture(scope="module")
def engine() -> ZeroDEngine:
    return load_zero_d_engine()


def test_the_pulse_is_normalised_and_starts_and_ends_at_zero(engine: ZeroDEngine) -> None:
    shape = exhaust_pulse_shape(engine, 3000.0, 1.0, POINTS)
    assert exhaust_event_duration_deg(engine) == pytest.approx(240.0)
    assert shape.shape == (POINTS,)
    assert shape[0] == shape[-1] == 0.0
    assert shape.max() == pytest.approx(1.0)
    assert shape.min() >= 0.0


def test_full_load_blows_down_early_and_part_load_is_pushed_out(engine: ZeroDEngine) -> None:
    full = exhaust_pulse_shape(engine, 2000.0, 1.0, POINTS)
    part = exhaust_pulse_shape(engine, 2000.0, 0.3, POINTS)
    assert int(np.argmax(full)) < POINTS // 3
    assert int(np.argmax(part)) > POINTS // 2


def test_the_blow_down_takes_more_crank_angle_at_high_speed(engine: ZeroDEngine) -> None:
    slow = exhaust_pulse_shape(engine, 1000.0, 1.0, POINTS)
    fast = exhaust_pulse_shape(engine, 7000.0, 1.0, POINTS)
    assert int(np.argmax(fast)) > int(np.argmax(slow))


def test_the_stored_shapes_match_the_model(engine: ZeroDEngine) -> None:
    path = SHARED_DIR / "tables" / "i6_30_na" / "exhaustPulses.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    row = data["loadBins"].index(1.0) * len(data["rpmBins"]) + data["rpmBins"].index(4000)
    fresh = exhaust_pulse_shape(engine, 4000.0, 1.0, len(data["values"][row]))
    assert data["values"][row] == pytest.approx(fresh, abs=1.0e-3)
