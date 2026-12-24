"""Generates the engine presets besides the reference engine: definition and tables.

Every preset starts from shared/engines/i6_30_na.json and overrides what is different, so shared
assumptions (fuel cut, afterburn, clutch times) stay in one place. All numbers are plausible
estimates for learning (research.md §10), not data of production engines.

Run from lab/:  .venv/bin/python scripts/generate_presets.py
"""

import copy
import json
from collections.abc import Callable
from dataclasses import dataclass, field
from typing import Any

import numpy as np
from generate_i6_30_na_tables import (
    IDLE_IGNITION_DEG,
    IGNITION_STEP_DEG,
    MBT_EXTRA_AT_ZERO_LOAD_DEG,
    idle_region_weight,
    round_to,
)

from tuning_lab import units
from tuning_lab.engine_definition import _knock_from_dict
from tuning_lab.knock import knock_limit_deg
from tuning_lab.paths import SHARED_DIR, engine_path
from tuning_lab.table import write_table_json

RPM_BINS = [800, 1100, 1400, 1800, 2200, 2600, 3000, 3500, 4000, 4500, 5000, 5500, 6000,
            6500, 7000, 7500]  # fmt: skip
NA_MAP_BINS_KPA = [20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 90, 100, 105]  # fmt: skip
CHARGED_MAP_BINS_KPA = [20, 30, 40, 50, 60, 70, 85, 100, 115, 130, 145, 160, 180, 200, 225,
                        250]  # fmt: skip
PEDAL_BINS_PCT = [0, 20, 30, 40, 50, 60, 70, 80, 90, 100]
BOOST_BINS_KPA = [100, 120, 135, 150, 165, 180, 200, 220]
IAT_BINS_C = [-10, 10, 25, 40, 55, 70, 90, 110]
IAT_MAP_BINS_KPA = [40, 70, 100, 130, 160, 200, 250]

ATMOSPHERE_KPA = 101.325
VE_ZERO_MAP_FACTOR = 0.50
KNOCK_SAFETY_DEG = 2.0
IAT_RETARD_DEG_PER_K = 0.15
IAT_CORRECTION_START_C = 40.0


@dataclass(frozen=True)
class Preset:
    id: str
    overrides: dict[str, Any]
    ve_curve: tuple[list[float], list[float]]
    """Full-load VE (fraction) over engine speed."""
    mbt_curve: tuple[list[float], list[float]]
    full_load_lambda: float = 0.88
    boost_target_kpa: tuple[list[float], list[float]] | None = None
    """Full-pedal charge pressure (absolute) over engine speed."""
    charged: bool = False
    rpm_bins: list[int] = field(default_factory=lambda: RPM_BINS)


def merge(base: dict[str, Any], overrides: dict[str, Any]) -> dict[str, Any]:
    result = copy.deepcopy(base)
    for key, value in overrides.items():
        if isinstance(value, dict) and isinstance(result.get(key), dict):
            result[key] = merge(result[key], value)
        elif value is None:
            result.pop(key, None)
        else:
            result[key] = value
    return result


class TableFactory:
    def __init__(self, preset: Preset, definition: dict[str, Any]) -> None:
        self._preset = preset
        self._definition = definition
        self._knock = _knock_from_dict(definition["knock"])

    def ve(self, rpm: float, map_kpa: float) -> float:
        full = float(np.interp(rpm, *self._preset.ve_curve))
        load = min(map_kpa / 100.0, 1.0)
        # Above ambient the fresh charge pushes out residual gas: slightly more VE.
        scavenging = 0.03 * max(map_kpa - 100.0, 0.0) / 100.0
        return full * (VE_ZERO_MAP_FACTOR + (1.0 - VE_ZERO_MAP_FACTOR) * load + scavenging)

    def lambda_target(self, _rpm: float, map_kpa: float) -> float:
        full = self._preset.full_load_lambda
        points = ([70.0, 95.0], [1.0, 0.88])
        if self._preset.charged:
            points = ([85.0, 115.0, 180.0], [1.0, 0.88, full])
        return float(np.interp(map_kpa, *points))

    def mbt(self, rpm: float, map_kpa: float) -> float:
        full = float(np.interp(rpm, *self._preset.mbt_curve))
        unload = 1.0 - min(map_kpa, 100.0) / 100.0
        # Denser charge burns faster: MBT moves a little later under boost.
        boost_shift = 0.03 * max(map_kpa - 100.0, 0.0)
        return full + MBT_EXTRA_AT_ZERO_LOAD_DEG * unload - boost_shift

    def expected_iat_c(self, map_kpa: float) -> float:
        """Charge temperature behind the intercooler the base map is made for."""
        return 25.0 + 0.2 * max(map_kpa - 100.0, 0.0) if self._preset.charged else 25.0

    def ignition(self, rpm: float, map_kpa: float) -> float:
        mbt = self.mbt(rpm, map_kpa)
        limit = knock_limit_deg(
            units.rpm_to_rad_s(rpm),
            units.kpa_to_pa(map_kpa),
            units.celsius_to_kelvin(self.expected_iat_c(map_kpa)),
            self.lambda_target(rpm, map_kpa),
            mbt,
            self._knock.reference_octane_ron,
            self._knock,
        )
        safe = min(mbt, limit - KNOCK_SAFETY_DEG)
        weight = idle_region_weight(rpm, map_kpa)
        return safe + weight * (IDLE_IGNITION_DEG - safe)

    def boost_target(self, rpm: float, pedal_pct: float) -> float:
        assert self._preset.boost_target_kpa is not None
        full = float(np.interp(rpm, *self._preset.boost_target_kpa))
        share = float(np.interp(pedal_pct, [30.0, 80.0], [0.0, 1.0]))
        return 100.0 + share * (full - 100.0)

    def wastegate_duty(self, rpm: float, target_kpa: float) -> float:
        """Steady state of the actuator (research.md §5.4) solved for the duty."""
        wastegate = self._definition["charging"]["wastegate"]
        gauge = target_kpa - ATMOSPHERE_KPA
        opening = float(np.interp(rpm, [2000.0, 7000.0], [0.05, 0.7]))
        needed = wastegate["spring_kPa"] + opening * wastegate["span_kPa"]
        return 100.0 * min(max(1.0 - needed / gauge, 0.0), 0.95) if gauge > 0.0 else 0.0


def table(
    table_id: str,
    name: str,
    unit: str,
    x_axis: tuple[str, str, list[Any]],
    y_axis: tuple[str, str, list[Any]],
    limits: tuple[float, float],
    cell: Callable[[float, float], float],
) -> dict[str, Any]:
    return {
        "id": table_id,
        "name": name,
        "unit": unit,
        "xAxis": dict(zip(("name", "unit", "bins"), x_axis, strict=True)),
        "yAxis": dict(zip(("name", "unit", "bins"), y_axis, strict=True)),
        "min": limits[0],
        "max": limits[1],
        "values": [[cell(x, y) for x in x_axis[2]] for y in y_axis[2]],
    }


def iat_correction(iat_c: float, map_kpa: float) -> float:
    """Takes ignition back when the charge air is hotter than the base map expects."""
    load = float(np.interp(map_kpa, [70.0, 130.0], [0.0, 1.0]))
    return -IAT_RETARD_DEG_PER_K * max(iat_c - IAT_CORRECTION_START_C, 0.0) * load


def build_tables(preset: Preset, definition: dict[str, Any]) -> list[dict[str, Any]]:
    make = TableFactory(preset, definition)
    rpm = ("rpm", "1/min", preset.rpm_bins)
    pressure = ("map", "kPa", CHARGED_MAP_BINS_KPA if preset.charged else NA_MAP_BINS_KPA)
    ve_max = 150
    tables = [
        table("ve", "Volumetric Efficiency", "%", rpm, pressure, (0, ve_max),
              lambda n, p: round(100.0 * make.ve(n, p), 1)),
        table("lambdaTarget", "Lambda Target", "lambda", rpm, pressure, (0.6, 1.5),
              lambda n, p: round(make.lambda_target(n, p), 3)),
        table("ignition", "Ignition Advance", "deg BTDC", rpm, pressure, (-10, 50),
              lambda n, p: round_to(make.ignition(n, p), IGNITION_STEP_DEG)),
        table("ignitionMbt", "Ignition Advance for Best Torque (engine model, not ECU)",
              "deg BTDC", rpm, pressure, (-10, 60), lambda n, p: round(make.mbt(n, p), 1)),
    ]  # fmt: skip
    if preset.charged:
        tables.append(
            table("iatIgnitionCorrection", "Ignition Correction over Intake Temperature", "deg",
                  ("iat", "degC", IAT_BINS_C), ("map", "kPa", IAT_MAP_BINS_KPA), (-20, 5),
                  lambda t, p: round_to(iat_correction(t, p), IGNITION_STEP_DEG))
        )  # fmt: skip
    if preset.boost_target_kpa is not None:
        tables += [
            table("boostTarget", "Boost Target (absolute)", "kPa", rpm,
                  ("pedal", "%", PEDAL_BINS_PCT), (100, 260),
                  lambda n, pedal: round(make.boost_target(n, pedal), 1)),
            table("wastegateDuty", "Wastegate Duty (open loop)", "%", rpm,
                  ("boostTarget", "kPa", BOOST_BINS_KPA), (0, 100),
                  lambda n, target: round(make.wastegate_duty(n, target), 1)),
        ]  # fmt: skip
    return tables


CHARGED_KNOCK = {
    "_assumption": "Like i6_30_na, but lower compression, charge motion and direct injection cool "
    "the end gas, so the limit starts higher (research.md §4.3) [prüfen].",
    "limitOffset_deg": [2.0, 0.0, 0.0, 1.0, 2.0, 2.5, 3.0, 3.0],
}

I6_TURBO = Preset(
    id="i6_30_turbo",
    charged=True,
    full_load_lambda=0.80,
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.80, 0.88, 0.95, 0.98, 1.00, 0.98, 0.94, 0.84]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
               [12.0, 18.0, 24.0, 28.0, 31.0, 33.0, 34.0, 35.0]),
    boost_target_kpa=([800, 2000, 5000, 6000, 7000], [160, 175, 175, 170, 160]),
    overrides={
        "name": "3.0 l inline six, single turbo",
        "_assumption": "Reference engine with lower compression, a single turbo and intercooler. "
        "Turbo sized for about 250 kW (research.md §5, §10); estimates, not a production engine.",
        "compressionRatio": 9.5,
        "knock": CHARGED_KNOCK,
        "charging": {
            "_assumption": "Analytic compressor and turbine (ADR 0016). Wheel and flow sizes "
            "typical for one 54 mm turbo on 3.0 l [prüfen].",
            "type": "turbo",
            "compressor": {
                "wheelDiameter_m": 0.054,
                "peakFlowCoefficient": 0.09,
                "chokeFlowCoefficient": 0.36,
                "headCoefficient": 0.58,
                "shutoffHeadCoefficient": 0.38,
                "workCoefficient": 0.80,
                "workSlope": 0.35,
            },
            "turbine": {
                "wheelDiameter_m": 0.050,
                "flowCapacity_kg_sqrtK_per_sPa": 3.2e-5,
                "peakEfficiency": 0.72,
                "optimalBladeSpeedRatio": 0.65,
                "afterburnShare": 0.5,
            },
            "shaft": {
                "inertia_kg_m2": 5.0e-5,
                "friction_Nms": 2.0e-6,
                "mechanicalEfficiency": 0.95,
                "initialSpeed_rpm": 15000.0,
            },
            "airPath": {
                "volume_m3": 0.006,
                "ductArea_m2": 0.0015,
                "ductLength_m": 1.5,
                "intercoolerEffectiveness": 0.72,
                "intercoolerLoss_Pa_s2_per_kg2": 100000.0,
                "temperatureLag_s": 0.4,
            },
            "wastegate": {
                "flowCapacity_kg_sqrtK_per_sPa": 5.0e-5,
                "spring_kPa": 40.0,
                "span_kPa": 25.0,
                "lag_s": 0.06,
            },
            "blowOff": {
                "area_m2": 6.0e-4,
                "dischargeCoefficient": 0.7,
                "openingDifference_kPa": 35.0,
                "closingGauge_kPa": 5.0,
                "lag_s": 0.015,
            },
        },
        "exhaust": {"backpressureCoefficient_Pa_s2_per_kg2": 250000.0},
        "drivetrain": {"clutchMaxTorque_Nm": 850.0},
    },
)  # fmt: skip

I4_TURBO = Preset(
    id="i4_20_turbo",
    charged=True,
    full_load_lambda=0.80,
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.82, 0.90, 0.97, 0.99, 0.98, 0.95, 0.89, 0.78]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
               [12.0, 18.0, 24.0, 28.0, 30.0, 32.0, 33.0, 34.0]),
    boost_target_kpa=([800, 2000, 4500, 5500, 6800], [170, 195, 195, 185, 170]),
    overrides=merge(I6_TURBO.overrides, {
        "name": "2.0 l inline four, turbo",
        "_assumption": "Typical hot-hatch engine: 2.0 l, one small turbo, about 165 kW "
        "(research.md §10); estimates, not a production engine.",
        "cylinders": 4,
        "bore_m": 0.0825,
        "stroke_m": 0.0928,
        "conrodLength_m": 0.144,
        "_assumption_conrodLength": "Rod/stroke ratio 1.55, typical for a 2.0 l four.",
        "firingOrder": [1, 3, 4, 2],
        "firingAngles_deg": [0, 540, 180, 360],
        "idle_rpm": 800,
        "revLimit_rpm": 6800,
        "inertia_kg_m2": 0.16,
        "accessoryTorque_Nm": 5.0,
        "intake": {"manifoldVolume_m3": 0.0025, "throttleDiameter_m": 0.060,
                   "throttleLeakArea_m2": 1.35e-5},
        "charging": {
            "_assumption": "Analytic compressor and turbine (ADR 0016), 46 mm wheels [prüfen].",
            "compressor": {"wheelDiameter_m": 0.046},
            "turbine": {"wheelDiameter_m": 0.044, "flowCapacity_kg_sqrtK_per_sPa": 2.2e-5},
            "shaft": {"inertia_kg_m2": 2.5e-5, "friction_Nms": 1.2e-6},
            "airPath": {"volume_m3": 0.0045, "ductArea_m2": 0.0011,
                        "intercoolerLoss_Pa_s2_per_kg2": 180000.0},
            "wastegate": {"flowCapacity_kg_sqrtK_per_sPa": 3.6e-5, "spring_kPa": 50.0},
        },
        "exhaust": {
            "backpressureCoefficient_Pa_s2_per_kg2": 420000.0,
            "manifold": "4-into-1",
            "primaryLength_m": [0.36, 0.32, 0.32, 0.36],
            "primaryDiameter_m": 0.036,
            "collectorGroups": [[1, 2, 3, 4]],
            "collectorLength_m": 0.5,
            "collectorDiameter_m": 0.055,
            "tailpipeLength_m": 2.2,
            "tailpipeDiameter_m": 0.060,
        },
        "drivetrain": {
            "_assumption": "Compact car: lighter, shorter final drive (research.md §8).",
            "gearRatios": [3.77, 2.09, 1.47, 1.15, 0.95, 0.79],
            "finalDriveRatio": 3.68,
            "vehicleMass_kg": 1350.0,
            "wheelInertia_kg_m2": 4.0,
            "clutchMaxTorque_Nm": 650.0,
        },
    }),
)  # fmt: skip

PRESETS = [I6_TURBO, I4_TURBO]


def write_preset(preset: Preset, base: dict[str, Any]) -> None:
    table_ids = ["ve", "lambdaTarget", "ignition", "ignitionMbt"]
    if preset.charged:
        table_ids.append("iatIgnitionCorrection")
    if preset.boost_target_kpa is not None:
        table_ids += ["boostTarget", "wastegateDuty"]
    definition = merge(base, preset.overrides)
    definition["id"] = preset.id
    definition["tables"] = {key: f"tables/{preset.id}/{key}.json" for key in table_ids}
    definition["_generated"] = "lab/scripts/generate_presets.py (edit there)"
    path = engine_path(preset.id)
    path.write_text(json.dumps(definition, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"wrote {path}")
    for data in build_tables(preset, definition):
        write_table_json(SHARED_DIR / "tables" / preset.id / f"{data['id']}.json", data)


def main() -> None:
    base = json.loads(engine_path("i6_30_na").read_text(encoding="utf-8"))
    for note in ("_displacement", "_firingAngles", "_tables"):
        base.pop(note, None)
    for preset in PRESETS:
        write_preset(preset, base)


if __name__ == "__main__":
    main()
