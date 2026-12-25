"""Generates the engine presets besides the reference engine: definition and tables.

Every preset starts from shared/engines/i6_30_na.json and overrides what is different, so shared
assumptions (fuel cut, afterburn, clutch times) stay in one place. All numbers are plausible
estimates for learning (research.md §10), not data of production engines.

Run from lab/:  .venv/bin/python scripts/generate_presets.py
"""

import copy
import json
import math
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

CENTRIFUGAL_CHARGER = {
    "_assumption": "Aftermarket-style centrifugal charger with step-up gear (research.md §5.5), "
    "wheel model like the turbo compressor (ADR 0016, 0017) [prüfen].",
    "type": "centrifugal",
    "drive": {
        "beltRatio": 2.2,
        "internalGearRatio": 3.6,
        "efficiency": 0.94,
        "dragTorque_Nm": 1.5,
    },
    "compressor": merge(I6_TURBO.overrides["charging"]["compressor"], {"wheelDiameter_m": 0.095}),
    "airPath": {
        "volume_m3": 0.007,
        "ductArea_m2": 0.0028,
        "ductLength_m": 1.2,
        "intercoolerEffectiveness": 0.70,
        "intercoolerLoss_Pa_s2_per_kg2": 80000.0,
        "temperatureLag_s": 0.4,
    },
    "bypass": {
        "area_m2": 1.2e-3,
        "dischargeCoefficient": 0.7,
        "openingDifference_kPa": 12.0,
        "span_kPa": 15.0,
        "lag_s": 0.01,
    },
}

ROOTS_CHARGER = {
    "_assumption": "Roots blower with modern four-lobe rotors and water-cooled intercooler "
    "(research.md §5.5, ADR 0017) [prüfen].",
    "type": "roots",
    "drive": {
        "beltRatio": 1.9,
        "internalGearRatio": 1.0,
        "efficiency": 0.95,
        "dragTorque_Nm": 1.5,
    },
    "rotors": {
        "volumePerRevolution_m3": 1.2e-3,
        "volumetricEfficiency": 0.97,
        "leakage_kg_s_per_Pa": 2.0e-7,
        "isentropicEfficiency": 0.58,
        "lobesPerRotor": 4,
    },
    "airPath": {
        "volume_m3": 0.004,
        "ductArea_m2": 0.0040,
        "ductLength_m": 0.4,
        "intercoolerEffectiveness": 0.70,
        "intercoolerLoss_Pa_s2_per_kg2": 60000.0,
        "temperatureLag_s": 0.4,
    },
    "bypass": {
        "area_m2": 2.0e-3,
        "dischargeCoefficient": 0.7,
        "openingDifference_kPa": 12.0,
        "span_kPa": 15.0,
        "lag_s": 0.01,
    },
}


def supercharged_i6(preset_id: str, name: str, charger: dict[str, Any]) -> Preset:
    """Same block as i6_30_turbo, so the dyno compares the chargers and nothing else."""
    overrides = merge(I6_TURBO.overrides, {
        "name": name,
        "_assumption": "i6_30_turbo with a belt-driven charger instead of the turbo, for a fair "
        "comparison on the dyno (research.md §5.5).",
        "charging": None,
        "exhaust": {"backpressureCoefficient_Pa_s2_per_kg2": 300000.0},
    })  # fmt: skip
    return Preset(
        id=preset_id,
        charged=True,
        full_load_lambda=0.80,
        ve_curve=I6_TURBO.ve_curve,
        mbt_curve=I6_TURBO.mbt_curve,
        overrides=overrides | {"charging": charger},
    )


I6_ROOTS = supercharged_i6("i6_30_roots", "3.0 l inline six, Roots supercharger", ROOTS_CHARGER)
I6_CENTRIFUGAL = supercharged_i6(
    "i6_30_centrifugal", "3.0 l inline six, centrifugal supercharger", CENTRIFUGAL_CHARGER
)

V8_CROSSPLANE = {
    "cylinders": 8,
    "layout": "V",
    "bankAngle_deg": 90,
    "bore_m": 0.10325,
    "stroke_m": 0.0920,
    "conrodLength_m": 0.155,
    "_assumption_conrodLength": "Rod/stroke ratio 1.68, typical for a large pushrod V8.",
    "firingOrder": [1, 8, 7, 2, 6, 5, 4, 3],
    "firingAngles_deg": [0, 270, 630, 540, 450, 360, 180, 90],
    "_firingAngles": "Odd cylinders sit in the left bank, even ones in the right. Crossplane: "
    "each bank fires at uneven 90/180/270 deg intervals, which is the V8 burble (§1.3).",
    "valves": {
        "_assumption": "Pushrod head with two large valves per cylinder (research.md §7.4).",
        "intake": {"count": 1, "diameter_m": 0.054, "maxLift_m": 0.014},
        "exhaust": {"count": 1, "diameter_m": 0.040, "maxLift_m": 0.014},
    },
    "idle_rpm": 700,
    "revLimit_rpm": 6500,
    "inertia_kg_m2": 0.32,
    "accessoryTorque_Nm": 12.0,
    "intake": {
        "manifoldVolume_m3": 0.0065,
        "throttleDiameter_m": 0.090,
        "throttleLeakArea_m2": 3.6e-5,
    },
    "exhaust": {
        "backpressureCoefficient_Pa_s2_per_kg2": 90000.0,
        "manifold": "4-into-1 x2, separate pipes per bank",
        "primaryLength_m": [0.62, 0.60, 0.55, 0.57, 0.50, 0.52, 0.58, 0.60],
        "primaryDiameter_m": 0.044,
        "collectorGroups": [[1, 3, 5, 7], [2, 4, 6, 8]],
        "collectorLength_m": 2.6,
        "collectorDiameter_m": 0.065,
        "mergeGroups": False,
    },
    "drivetrain": {
        "_assumption": "Heavy rear-wheel-drive coupe with a long final drive (research.md §8).",
        "gearRatios": [2.97, 2.07, 1.43, 1.00, 0.71, 0.57],
        "finalDriveRatio": 3.42,
        "vehicleMass_kg": 1850.0,
        "wheelInertia_kg_m2": 6.5,
        "clutchMaxTorque_Nm": 1400.0,
    },
}

V8_SUPERCHARGED = Preset(
    id="v8_62_supercharged",
    charged=True,
    full_load_lambda=0.80,
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.78, 0.86, 0.92, 0.96, 0.97, 0.94, 0.88, 0.76]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
               [12.0, 18.0, 23.0, 26.0, 28.0, 30.0, 31.0, 32.0]),
    overrides=merge(V8_CROSSPLANE, {
        "name": "6.2 l crossplane V8, twin-screw supercharger",
        "_assumption": "Large pushrod V8 with a twin-screw blower in the V, about 430 kW "
        "(research.md §10); estimates, not a production engine.",
        "compressionRatio": 9.1,
        "knock": CHARGED_KNOCK,
        "charging": merge(ROOTS_CHARGER, {
            "_assumption": "Twin-screw blower: internal compression, so more efficient than a "
            "Roots blower (research.md §5.5, ADR 0017) [prüfen].",
            "type": "screw",
            "drive": {"beltRatio": 2.2, "dragTorque_Nm": 3.0},
            "rotors": {"volumePerRevolution_m3": 2.0e-3, "leakage_kg_s_per_Pa": 2.5e-7,
                       "isentropicEfficiency": 0.70},
            "airPath": {"volume_m3": 0.006, "ductArea_m2": 0.0060,
                        "intercoolerLoss_Pa_s2_per_kg2": 18000.0},
            "bypass": {"area_m2": 4.0e-3},
        }),
    }),
)  # fmt: skip

I4_NA = Preset(
    id="i4_20_na",
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.76, 0.84, 0.91, 0.95, 0.99, 0.98, 0.93, 0.83]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
               [13.0, 19.0, 25.0, 28.0, 30.0, 32.0, 33.0, 34.0]),
    overrides={
        "name": "2.0 l inline four, naturally aspirated",
        "_assumption": "Ordinary 2.0 l four with square bore and stroke, about 115 kW "
        "(research.md §10); estimates, not a production engine.",
        "cylinders": 4,
        "bore_m": 0.086,
        "stroke_m": 0.086,
        "conrodLength_m": 0.139,
        "_assumption_conrodLength": "Rod/stroke ratio 1.6, typical for a 2.0 l four.",
        "compressionRatio": 10.5,
        "firingOrder": [1, 3, 4, 2],
        "firingAngles_deg": [0, 540, 180, 360],
        "idle_rpm": 800,
        "inertia_kg_m2": 0.14,
        "accessoryTorque_Nm": 5.0,
        "intake": {"manifoldVolume_m3": 0.0025, "throttleDiameter_m": 0.058,
                   "throttleLeakArea_m2": 1.3e-5},
        "exhaust": {
            "backpressureCoefficient_Pa_s2_per_kg2": 800000.0,
            "manifold": "4-into-1",
            "primaryLength_m": [0.52, 0.47, 0.47, 0.52],
            "primaryDiameter_m": 0.038,
            "collectorGroups": [[1, 2, 3, 4]],
            "collectorLength_m": 0.7,
            "collectorDiameter_m": 0.050,
            "tailpipeLength_m": 2.2,
            "tailpipeDiameter_m": 0.055,
        },
        "drivetrain": {
            "_assumption": "Light compact car, short final drive (research.md §8).",
            "gearRatios": [3.63, 2.05, 1.46, 1.13, 0.92, 0.77],
            "finalDriveRatio": 4.10,
            "vehicleMass_kg": 1200.0,
            "wheelInertia_kg_m2": 3.5,
            "clutchMaxTorque_Nm": 350.0,
        },
    },
)  # fmt: skip

V8_50 = {
    "bore_m": 0.0922,
    "stroke_m": 0.0927,
    "conrodLength_m": 0.151,
    "_assumption_conrodLength": "Rod/stroke ratio 1.63, typical for a modern 5.0 l V8.",
    "compressionRatio": 11.0,
    "intake": {
        "manifoldVolume_m3": 0.0060,
        "throttleDiameter_m": 0.080,
        "throttleLeakArea_m2": 3.0e-5,
    },
}
V8_50_VALVES = {
    "_assumption": "Four-valve head: intake 38 %, exhaust 33 % of the bore (research.md §7.4).",
    "intake": {"count": 2, "diameter_m": 0.036, "maxLift_m": 0.0110, "dischargeCoefficient": 0.65},
    "exhaust": {"count": 2, "diameter_m": 0.031, "maxLift_m": 0.0105, "dischargeCoefficient": 0.65},
}

V8_CROSSPLANE_NA = Preset(
    id="v8_50_crossplane_na",
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.76, 0.84, 0.92, 0.97, 1.01, 1.00, 0.95, 0.84]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
               [12.0, 18.0, 23.0, 26.0, 28.0, 30.0, 31.0, 32.0]),
    overrides=merge(V8_CROSSPLANE, V8_50 | {
        "name": "5.0 l crossplane V8, naturally aspirated",
        "_assumption": "Modern four-valve muscle car V8, about 300 kW (research.md §10); "
        "estimates, not a production engine.",
        "revLimit_rpm": 7000,
    }) | {"valves": V8_50_VALVES},
)  # fmt: skip

HIGH_REV_RPM_BINS = [800, 1200, 1600, 2000, 2500, 3000, 3500, 4000, 4500, 5000, 5500, 6000,
                     6500, 7000, 7750, 8500]  # fmt: skip

V8_FLATPLANE_NA = Preset(
    id="v8_50_flatplane_na",
    rpm_bins=HIGH_REV_RPM_BINS,
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500, 8500],
              [0.70, 0.79, 0.88, 0.94, 0.99, 1.03, 1.05, 1.03, 0.94]),
    mbt_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500, 8500],
               [12.0, 18.0, 23.0, 26.0, 28.0, 30.0, 31.0, 32.0, 33.0]),
    overrides=merge(V8_CROSSPLANE, V8_50 | {
        "name": "5.0 l flatplane V8, naturally aspirated",
        "_assumption": "High-revving sports car V8 with a flat crank, about 360 kW "
        "(research.md §10); estimates, not a production engine.",
        "bore_m": 0.0940,
        "stroke_m": 0.0897,
        "firingOrder": [1, 8, 5, 4, 7, 2, 3, 6],
        "firingAngles_deg": [0, 450, 540, 270, 180, 630, 360, 90],
        "_firingAngles": "Flat crank: the banks alternate, so each bank fires evenly every "
        "180 deg like an inline four. That is the scream instead of the burble (§1.3).",
        "revLimit_rpm": 8200,
        "inertia_kg_m2": 0.20,
        "exhaust": {
            "backpressureCoefficient_Pa_s2_per_kg2": 60000.0,
            "primaryLength_m": [0.50, 0.50, 0.47, 0.47, 0.47, 0.47, 0.50, 0.50],
            "primaryDiameter_m": 0.045,
            "collectorLength_m": 2.2,
        },
        "drivetrain": {
            "_assumption": "Light mid-engine sports car, short ratios for high revs.",
            "gearRatios": [3.08, 2.19, 1.63, 1.29, 1.03, 0.84],
            "finalDriveRatio": 4.44,
            "vehicleMass_kg": 1500.0,
            "clutchMaxTorque_Nm": 1000.0,
        },
    }) | {"valves": V8_50_VALVES},
)  # fmt: skip

BOXER4_TURBO = Preset(
    id="boxer4_20_turbo",
    charged=True,
    full_load_lambda=0.80,
    ve_curve=([800, 1500, 2500, 3500, 4500, 5500, 6500, 7500],
              [0.80, 0.87, 0.94, 0.98, 0.98, 0.96, 0.91, 0.80]),
    mbt_curve=I4_TURBO.mbt_curve,
    boost_target_kpa=([800, 2000, 4500, 5500, 7000], [160, 190, 190, 185, 170]),
    overrides=merge(I4_TURBO.overrides, {
        "name": "2.0 l flat four, turbo, unequal headers",
        "_assumption": "Rally-style boxer: short stroke, one turbo and headers of very different "
        "length (research.md §1.3, §10); estimates, not a production engine.",
        "layout": "boxer",
        "bankAngle_deg": 180,
        "bore_m": 0.092,
        "stroke_m": 0.075,
        "conrodLength_m": 0.1305,
        "_assumption_conrodLength": "Rod/stroke ratio 1.74, typical for a short-stroke boxer.",
        "compressionRatio": 9.0,
        "firingOrder": [1, 3, 2, 4],
        "firingAngles_deg": [0, 360, 180, 540],
        "_firingAngles": "Fires evenly every 180 deg like an inline four. The rumble comes only "
        "from the unequal header lengths (§1.3).",
        "revLimit_rpm": 7000,
        "exhaust": {
            "manifold": "4-into-1, unequal length",
            "primaryLength_m": [0.35, 0.95, 0.45, 1.05],
            "_assumption_pipes": "The pipes of cylinders 2 and 4 cross under the engine to the "
            "turbo on the other side, so their pulses arrive later.",
        },
        "drivetrain": {
            "_assumption": "All-wheel-drive saloon: heavier, a bit more loss (research.md §8).",
            "gearRatios": [3.64, 2.24, 1.52, 1.14, 0.97, 0.76],
            "finalDriveRatio": 3.90,
            "efficiency": 0.87,
            "vehicleMass_kg": 1480.0,
        },
    }),
)  # fmt: skip

PRESETS = [I6_TURBO, I4_TURBO, I6_ROOTS, I6_CENTRIFUGAL, V8_SUPERCHARGED, I4_NA,
           V8_CROSSPLANE_NA, V8_FLATPLANE_NA, BOXER4_TURBO]  # fmt: skip


def swept_volume_m3(definition: dict[str, Any]) -> float:
    bore, stroke = float(definition["bore_m"]), float(definition["stroke_m"])
    return float(definition["cylinders"]) * math.pi / 4.0 * bore**2 * stroke


def scale_thermal(definition: dict[str, Any], base: dict[str, Any]) -> None:
    """Heat losses, heat capacity and exhaust flow grow with the size of the engine."""
    size = swept_volume_m3(definition) / swept_volume_m3(base)
    for key in ("exhaustHeatLoss_W_per_K", "catalystFlowScale_kg_s", "heatCapacity_J_per_K"):
        definition["thermal"][key] = float(f"{base['thermal'][key] * size:.3g}")


NEUTRAL_HEADER_GAIN = table(
    "headerGain", "Placeholder, run generate_header_tables.py", "%", ("rpm", "1/min", [800, 7500]),
    ("primaryLength", "m", [0.25, 1.25]), (0, 150), lambda _rpm, _length: 100.0,
)  # fmt: skip
"""Lets a new engine load before its real table is computed (which needs the loaded engine)."""


def write_preset(preset: Preset, base: dict[str, Any]) -> None:
    table_ids = ["ve", "lambdaTarget", "ignition", "ignitionMbt"]
    if preset.charged:
        table_ids.append("iatIgnitionCorrection")
    if preset.boost_target_kpa is not None:
        table_ids += ["boostTarget", "wastegateDuty"]
    else:
        # Written by generate_header_tables.py. Not for turbos: the turbine sits where the
        # primary pipes end and damps their waves.
        table_ids.append("headerGain")
    definition = merge(base, preset.overrides)
    definition["id"] = preset.id
    definition["tables"] = {key: f"tables/{preset.id}/{key}.json" for key in table_ids}
    definition["exhaust"]["pulses"] = f"tables/{preset.id}/exhaustPulses.json"
    scale_thermal(definition, base)
    definition["_generated"] = "lab/scripts/generate_presets.py (edit there)"
    path = engine_path(preset.id)
    path.write_text(json.dumps(definition, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"wrote {path}")
    for data in build_tables(preset, definition):
        write_table_json(SHARED_DIR / "tables" / preset.id / f"{data['id']}.json", data)
    header_path = SHARED_DIR / "tables" / preset.id / "headerGain.json"
    if "headerGain" in table_ids and not header_path.exists():
        write_table_json(header_path, NEUTRAL_HEADER_GAIN)


def main() -> None:
    base = json.loads(engine_path("i6_30_na").read_text(encoding="utf-8"))
    for note in ("_displacement", "_firingAngles", "_tables"):
        base.pop(note, None)
    for preset in PRESETS:
        write_preset(preset, base)


if __name__ == "__main__":
    main()
