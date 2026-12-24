"""Effect of the primary pipe length on the air mass (docs/research.md §7.6a).

The 0D cylinder with a pipe is far too slow for the 1 ms loop of the simulator, so it runs here
once per speed and length and the result becomes a table (scripts/generate_header_tables.py).
"""

import json
from dataclasses import dataclass, replace
from pathlib import Path

from tuning_lab import units
from tuning_lab.constants import AMBIENT_PRESSURE_PA
from tuning_lab.zero_d.cylinder import (
    CycleResult,
    SolverSettings,
    ZeroDOperatingPoint,
    simulate_cycle,
)
from tuning_lab.zero_d.parameters import ZeroDEngine, load_zero_d_engine
from tuning_lab.zero_d.primary_pipe import PrimaryPipe, collector_reflection

SOLVER = SolverSettings(max_step_deg=0.5, max_time_step_s=1.25e-5, relative_tolerance=1.0e-5)
"""Half the usual step: the port pressure follows the valve flow one step later."""


@dataclass(frozen=True)
class HeaderTuning:
    engine: ZeroDEngine
    pipe: PrimaryPipe
    """The stock primary pipe (mean length)."""

    @classmethod
    def for_engine(cls, path: Path) -> "HeaderTuning":
        exhaust = json.loads(path.read_text(encoding="utf-8"))["exhaust"]
        diameter = float(exhaust["primaryDiameter_m"])
        reflection = collector_reflection(
            diameter, len(exhaust["collectorGroups"][0]), float(exhaust["collectorDiameter_m"])
        )
        engine = load_zero_d_engine(path)
        return cls(engine, PrimaryPipe(engine.definition.primary_length_m, diameter, reflection))

    def full_load_cycle(self, speed_rpm: float, length_m: float | None) -> CycleResult:
        """One full-throttle point; length None = exhaust without waves."""
        speed = units.rpm_to_rad_s(speed_rpm)
        tables = self.engine.definition.tables
        point = ZeroDOperatingPoint(
            speed_rad_s=speed,
            intake_pressure_pa=AMBIENT_PRESSURE_PA,
            ignition_deg=tables.ignition.lookup(speed, AMBIENT_PRESSURE_PA),
            lambda_value=tables.lambda_target.lookup(speed, AMBIENT_PRESSURE_PA),
            primary_pipe=None if length_m is None else replace(self.pipe, length_m=length_m),
        )
        return simulate_cycle(self.engine, point, SOLVER)


def header_gain(tuning: HeaderTuning, speed_and_length: tuple[float, float]) -> float:
    """Air drawn with a pipe of this length / air drawn without pressure waves."""
    speed_rpm, length_m = speed_and_length
    with_waves = tuning.full_load_cycle(speed_rpm, length_m).trapped_air_kg
    return with_waves / tuning.full_load_cycle(speed_rpm, None).trapped_air_kg
