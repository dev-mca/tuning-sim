"""Knock from the Livengood-Wu integral (docs/research.md §4.2), evaluated on a 0D cycle.

The end gas (the mixture the flame has not reached yet) follows the cylinder pressure but is not
heated by the flame. Its chemistry "saves up" progress dt / tau; once the sum reaches one, it
ignites by itself. If that happens before the flame has consumed it, the engine knocks.
"""

import math
from dataclasses import dataclass

import numpy as np

from tuning_lab.constants import GAS_CONSTANT_AIR_J_KG_K
from tuning_lab.units import FloatArray
from tuning_lab.zero_d import gas
from tuning_lab.zero_d.cylinder import CycleResult
from tuning_lab.zero_d.kinematics import RAD_PER_DEG

PA_PER_ATM = 101_325.0
MS_PER_S = 1000.0
KNOCK_THRESHOLD = 1.0
END_GAS_BURNED_FRACTION = 0.95
"""[assumption] The last few percent burn in the quench layer at cold walls and do not knock."""


def ignition_delay_s(pressure_pa: float, temperature_k: float, octane_ron: float) -> float:
    """tau = 17.68 ms (ON/100)^3.402 p^-1.7 exp(3800 / T), p in atm (Douaud & Eyzat, §4.2)."""
    return (
        17.68
        / MS_PER_S
        * (octane_ron / 100.0) ** 3.402
        * (pressure_pa / PA_PER_ATM) ** -1.7
        * math.exp(3800.0 / temperature_k)
    )


@dataclass(frozen=True)
class AutoignitionResult:
    integral: float
    """Livengood-Wu integral at the end of combustion; >= 1 means knock."""
    knock_angle_deg: float | None
    """deg ATDC where the integral reaches one, None without knock."""
    peak_end_gas_temperature_k: float

    @property
    def knocks(self) -> bool:
        return self.knock_angle_deg is not None


def end_gas_temperature_k(
    pressure_pa: FloatArray, start_temperature_k: float, start_pressure_pa: float
) -> FloatArray:
    """Isentropic compression with the cylinder pressure, dT/T = (gamma-1)/gamma dp/p.

    [assumption] No wall heat loss from the end gas: it sits at the hot exhaust valves, so this
    is the pessimistic side.
    """
    temperatures = np.empty_like(pressure_pa)
    temperature, previous = start_temperature_k, start_pressure_pa
    for i, pressure in enumerate(pressure_pa.tolist()):
        exponent = GAS_CONSTANT_AIR_J_KG_K / (
            gas.specific_heat_cv_j_kg_k(temperature) + GAS_CONSTANT_AIR_J_KG_K
        )
        temperature *= (pressure / previous) ** exponent
        previous = pressure
        temperatures[i] = temperature
    return temperatures


def livengood_wu(cycle: CycleResult, octane_ron: float) -> AutoignitionResult:
    """Integrates dt / tau from intake valve closing until the end gas is burned (§4.2)."""
    trace = cycle.trace
    in_end_gas = trace.burned_fraction < END_GAS_BURNED_FRACTION
    # The trace starts at IVC; the flame ends the end gas once, so this is one block.
    count = len(in_end_gas) if in_end_gas.all() else int(np.argmin(in_end_gas))
    if not cycle.point.fired:
        count = int(np.searchsorted(trace.crank_angle_deg, 0.0, side="right"))
    pressure = trace.pressure_pa[:count]
    angle = trace.crank_angle_deg[:count]
    temperature = end_gas_temperature_k(
        pressure, float(trace.temperature_k[0]), float(trace.pressure_pa[0])
    )
    rate_per_s = np.array(
        [
            1.0 / ignition_delay_s(p, t, octane_ron)
            for p, t in zip(pressure.tolist(), temperature.tolist(), strict=True)
        ]
    )
    dt_s = np.diff(angle) * RAD_PER_DEG / cycle.point.speed_rad_s
    progress = np.concatenate(([0.0], np.cumsum(0.5 * (rate_per_s[1:] + rate_per_s[:-1]) * dt_s)))
    integral = float(progress[-1])
    knock_angle = (
        float(np.interp(KNOCK_THRESHOLD, progress, angle)) if integral >= KNOCK_THRESHOLD else None
    )
    return AutoignitionResult(integral, knock_angle, float(temperature.max()))
