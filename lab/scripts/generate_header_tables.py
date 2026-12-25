"""Generates the headerGain tables from the 0D model with pipe waves (docs/research.md §7.6a).

Each cell says how much air the engine draws with a primary pipe of that length, relative to an
exhaust without pressure waves. The real-time engine model only uses the ratio of two lengths.

Run from lab/ after generate_presets.py:  .venv/bin/python scripts/generate_header_tables.py
"""

import json
import sys
from concurrent.futures import ProcessPoolExecutor
from functools import partial

from tuning_lab.paths import SHARED_DIR, engine_path
from tuning_lab.table import write_table_json
from tuning_lab.zero_d.header_tuning import HeaderTuning, header_gain

LENGTH_BINS_M = [0.25, 0.35, 0.45, 0.55, 0.65, 0.75, 0.85, 0.95, 1.05, 1.15, 1.25]
PERCENT = 100.0
WORKERS = 6


def engine_ids() -> list[str]:
    ids = []
    for path in sorted((SHARED_DIR / "engines").glob("*.json")):
        if "headerGain" in json.loads(path.read_text(encoding="utf-8"))["tables"]:
            ids.append(path.stem)
    return ids


def write_header_table(engine_id: str, pool: ProcessPoolExecutor) -> None:
    tuning = HeaderTuning.for_engine(engine_path(engine_id))
    ve_path = SHARED_DIR / "tables" / engine_id / "ve.json"
    rpm_bins = json.loads(ve_path.read_text(encoding="utf-8"))["xAxis"]["bins"]
    points = [(rpm, length) for length in LENGTH_BINS_M for rpm in rpm_bins]
    gains = list(pool.map(partial(header_gain, tuning), points, chunksize=4))
    columns = len(rpm_bins)
    rows = [
        [round(PERCENT * gain, 2) for gain in gains[start : start + columns]]
        for start in range(0, len(gains), columns)
    ]
    path = SHARED_DIR / "tables" / engine_id / "headerGain.json"
    write_table_json(
        path,
        {
            "id": "headerGain",
            "name": "Air mass gain from the primary pipe waves",
            "_generated": "lab/scripts/generate_header_tables.py (edit there)",
            "unit": "%",
            "xAxis": {"name": "rpm", "unit": "1/min", "bins": rpm_bins},
            "yAxis": {"name": "primaryLength", "unit": "m", "bins": LENGTH_BINS_M},
            "min": 0,
            "max": 150,
            "values": rows,
        },
    )
    print(f"wrote {path}")


def main() -> None:
    """All engines, or only those given on the command line."""
    selected = sys.argv[1:] or engine_ids()
    with ProcessPoolExecutor(WORKERS) as pool:
        for engine_id in selected:
            write_header_table(engine_id, pool)


if __name__ == "__main__":
    main()
