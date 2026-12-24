"""Generates the exhaust pulse shapes of every engine for the sound (docs/research.md §7.5).

Run from lab/ after generate_presets.py:  .venv/bin/python scripts/generate_exhaust_pulses.py
"""

import json

from tuning_lab.paths import SHARED_DIR, engine_path
from tuning_lab.zero_d.exhaust_pulse import exhaust_event_duration_deg, exhaust_pulse_shape
from tuning_lab.zero_d.parameters import load_zero_d_engine

RPM_BINS = [800, 1500, 2500, 4000, 5500, 7000]
LOAD_BINS = [0.3, 0.45, 0.6, 0.8, 1.0]
"""Manifold pressure / ambient pressure. Under boost the shape barely changes any more."""
POINTS = 49
DECIMALS = 3


def write_pulses(engine_id: str) -> None:
    engine = load_zero_d_engine(engine_path(engine_id))
    lines = []
    for load in LOAD_BINS:
        for rpm in RPM_BINS:
            shape = exhaust_pulse_shape(engine, rpm, load, POINTS)
            lines.append("    " + json.dumps([round(float(v), DECIMALS) for v in shape]))
    header = {
        "id": "exhaustPulses",
        "_generated": "lab/scripts/generate_exhaust_pulses.py (edit there)",
        "_values": "Exhaust valve mass flow from EVO to EVC, peak 1; one row per load and speed "
        "(all speeds of the first load, then the next load).",
        "duration_deg": exhaust_event_duration_deg(engine),
        "rpmBins": RPM_BINS,
        "loadBins": LOAD_BINS,
    }
    text = json.dumps(header, indent=2, ensure_ascii=False).removesuffix("\n}")
    path = SHARED_DIR / "tables" / engine_id / "exhaustPulses.json"
    path.write_text(text + ',\n  "values": [\n' + ",\n".join(lines) + "\n  ]\n}\n", "utf-8")
    print(f"wrote {path}")


def main() -> None:
    for path in sorted((SHARED_DIR / "engines").glob("*.json")):
        write_pulses(path.stem)


if __name__ == "__main__":
    main()
