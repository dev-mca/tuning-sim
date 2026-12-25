"""The committed golden file must match what the model produces today."""

import csv
import io
from collections.abc import Callable

import pytest

from tuning_lab.golden import (
    BOOST_COLUMNS,
    BOOST_FILE_NAME,
    COLD_START_COLUMNS,
    COLD_START_FILE_NAME,
    COLUMNS,
    DRIVE_COLUMNS,
    DRIVE_FILE_NAME,
    I6_30_NA_SWEEP,
    LAUNCH_COLUMNS,
    LAUNCH_FILE_NAME,
    LONG_HEADER_SWEEP,
    OPEN_EXHAUST_SWEEP,
    OVERRUN_COLUMNS,
    OVERRUN_FILE_NAME,
    PRESET_SWEEPS,
    ROLLER_COLUMNS,
    ROLLER_FILE_NAME,
    SUPERCHARGER_COLUMNS,
    SUPERCHARGER_FILE_NAME,
    GoldenSweepSpec,
    render_boost_csv,
    render_cold_start_csv,
    render_drive_csv,
    render_golden_csv,
    render_launch_csv,
    render_overrun_csv,
    render_roller_csv,
    render_supercharger_csv,
)
from tuning_lab.paths import GOLDEN_DIR

RELATIVE_TOLERANCE = 1.0e-6  # last digits may differ between platforms (libm)


def parse(text: str) -> tuple[list[str], list[list[float]]]:
    lines = [line for line in text.splitlines() if not line.startswith("#")]
    reader = csv.reader(io.StringIO("\n".join(lines)))
    header = next(reader)
    return header, [[float(value) for value in row] for row in reader]


def test_golden_file_is_up_to_date() -> None:
    committed = (GOLDEN_DIR / I6_30_NA_SWEEP.file_name).read_text(encoding="utf-8")
    header, rows = parse(committed)
    fresh_header, fresh_rows = parse(render_golden_csv(I6_30_NA_SWEEP))
    assert header == list(COLUMNS) == fresh_header
    assert len(rows) == len(fresh_rows) == 61  # 1000..7000 in 100 1/min steps
    for row, fresh in zip(rows, fresh_rows, strict=True):
        assert row == pytest.approx(fresh, rel=RELATIVE_TOLERANCE, abs=1.0e-6), (
            "golden file outdated: run `python -m tuning_lab.golden`"
        )


def test_overrun_golden_file_is_up_to_date() -> None:
    committed = (GOLDEN_DIR / OVERRUN_FILE_NAME).read_text(encoding="utf-8")
    header, rows = parse(committed)
    fresh_header, fresh_rows = parse(render_overrun_csv())
    assert header == list(OVERRUN_COLUMNS) == fresh_header
    assert len(rows) == len(fresh_rows) == 120  # 6 s, one row every 50 ms
    for row, fresh in zip(rows, fresh_rows, strict=True):
        assert row == pytest.approx(fresh, rel=RELATIVE_TOLERANCE, abs=1.0e-6), (
            "overrun golden file outdated: run `python -m tuning_lab.golden`"
        )


def test_launch_golden_file_is_up_to_date() -> None:
    committed = (GOLDEN_DIR / LAUNCH_FILE_NAME).read_text(encoding="utf-8")
    header, rows = parse(committed)
    fresh_header, fresh_rows = parse(render_launch_csv())
    assert header == list(LAUNCH_COLUMNS) == fresh_header
    assert len(rows) == len(fresh_rows) == 100  # 5 s, one row every 50 ms
    for row, fresh in zip(rows, fresh_rows, strict=True):
        assert row == pytest.approx(fresh, rel=RELATIVE_TOLERANCE, abs=1.0e-6), (
            "launch golden file outdated: run `python -m tuning_lab.golden`"
        )


@pytest.mark.parametrize(
    ("file_name", "columns", "render", "row_count"),
    [
        (ROLLER_FILE_NAME, ROLLER_COLUMNS, render_roller_csv, 54),  # 1500..6800 per 100 1/min
        (DRIVE_FILE_NAME, DRIVE_COLUMNS, render_drive_csv, 200),  # 10 s, one row every 50 ms
        (BOOST_FILE_NAME, BOOST_COLUMNS, render_boost_csv, 250),  # 5 s, one row every 20 ms
        (SUPERCHARGER_FILE_NAME, SUPERCHARGER_COLUMNS, render_supercharger_csv, 200),
        (COLD_START_FILE_NAME, COLD_START_COLUMNS, render_cold_start_csv, 200),  # 20 s, 100 ms
    ],
)
def test_scenario_golden_files_are_up_to_date(
    file_name: str, columns: tuple[str, ...], render: Callable[[], str], row_count: int
) -> None:
    committed = (GOLDEN_DIR / file_name).read_text(encoding="utf-8")
    header, rows = parse(committed)
    fresh_header, fresh_rows = parse(render())
    assert header == list(columns) == fresh_header
    assert len(rows) == len(fresh_rows) == row_count
    for row, fresh in zip(rows, fresh_rows, strict=True):
        assert row == pytest.approx(fresh, rel=RELATIVE_TOLERANCE, abs=1.0e-6), (
            f"{file_name} outdated: run `python -m tuning_lab.golden`"
        )


@pytest.mark.parametrize(
    "spec", [*PRESET_SWEEPS, LONG_HEADER_SWEEP, OPEN_EXHAUST_SWEEP], ids=lambda spec: spec.file_name
)
def test_sweep_golden_files_are_up_to_date(spec: GoldenSweepSpec) -> None:
    header, rows = parse((GOLDEN_DIR / spec.file_name).read_text(encoding="utf-8"))
    fresh_header, fresh_rows = parse(render_golden_csv(spec))
    assert header == list(COLUMNS) == fresh_header
    assert len(rows) == len(fresh_rows)
    for row, fresh in zip(rows, fresh_rows, strict=True):
        assert row == pytest.approx(fresh, rel=RELATIVE_TOLERANCE, abs=1.0e-6), (
            f"{spec.file_name} outdated: run `python -m tuning_lab.golden`"
        )
