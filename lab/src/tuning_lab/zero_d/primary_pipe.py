"""Pressure waves in one exhaust primary pipe (docs/research.md §7.6a).

Linear (acoustic) 1D gas dynamics solved with the method of characteristics: the pressure is the
sum of a wave running away from the valve (f) and one running back to it (b),

  p = p_exh + f + b,   rho c u = f - b   ->   mdot = A / c * (f - b)

Without losses along the way the waves keep their shape, so a delay line replaces a grid. At the
collector the pipe suddenly widens: the wave comes back inverted and weaker. An exhaust pulse
therefore returns as suction, and helps if it arrives during valve overlap.

[assumption] Behind the collector nothing returns, and pulses of the neighbouring cylinders are
ignored. That keeps one simulated cylinder representative for all.
"""

import math
from collections import deque
from dataclasses import dataclass

from tuning_lab.constants import GAS_CONSTANT_AIR_J_KG_K
from tuning_lab.zero_d import gas


@dataclass(frozen=True)
class PrimaryPipe:
    """Geometry of one primary pipe and the reflection at its collector."""

    length_m: float
    diameter_m: float
    reflection: float
    """Pressure reflection factor at the collector, negative = inverted."""
    port_volume_m3: float = 1.0e-4
    """[assumption] Exhaust port plus the first bend, where the valve jet becomes a pipe wave."""

    @property
    def area_m2(self) -> float:
        return math.pi / 4.0 * self.diameter_m**2


def collector_reflection(
    primary_diameter_m: float, primaries: int, collector_diameter_m: float
) -> float:
    """r = (A_in - A_others) / (A_in + A_others) at a junction (research.md §6.3)."""
    primary = primary_diameter_m**2
    others = (primaries - 1) * primary + collector_diameter_m**2
    return (primary - others) / (primary + others)


def sound_speed_m_s(temperature_k: float) -> float:
    """c = sqrt(gamma R T) (research.md §6.3)."""
    return math.sqrt(gas.gamma(temperature_k) * GAS_CONSTANT_AIR_J_KG_K * temperature_k)


def return_angle_deg(length_m: float, sound_speed: float, speed_rad_s: float) -> float:
    """Crank angle during which a wave runs to the collector and back: 2 L / c * omega."""
    return math.degrees(2.0 * length_m / sound_speed * speed_rad_s)


class PrimaryPipeState:
    """Port pressure and the waves on their way, advanced once per fixed time step."""

    def __init__(self, pipe: PrimaryPipe, time_step_s: float, mean_pressure_pa: float) -> None:
        self._pipe = pipe
        self._dt = time_step_s
        self._port_pressure_pa = mean_pressure_pa
        self._outgoing: deque[float] = deque(maxlen=1)

    @property
    def port_pressure_pa(self) -> float:
        return self._port_pressure_pa

    def advance(self, valve_flow_kg_s: float, mean_pressure_pa: float, sound_speed: float) -> None:
        pipe = self._pipe
        delay_steps = 2.0 * pipe.length_m / sound_speed / self._dt
        returning = pipe.reflection * self._delayed(delay_steps)
        # Port volume between valve and pipe: V / c^2 dp/dt = mdot_valve - mdot_pipe, with
        # mdot_pipe = A / c (p - p_exh - 2 b). Implicit in p, so it is stable for any step.
        capacity = pipe.port_volume_m3 / (sound_speed * sound_speed * self._dt)
        admittance = pipe.area_m2 / sound_speed
        self._port_pressure_pa = (
            capacity * self._port_pressure_pa
            + valve_flow_kg_s
            + admittance * (mean_pressure_pa + 2.0 * returning)
        ) / (capacity + admittance)
        self._store(self._port_pressure_pa - mean_pressure_pa - returning, delay_steps)

    def _store(self, outgoing_pa: float, delay_steps: float) -> None:
        needed = math.ceil(delay_steps) + 2
        if self._outgoing.maxlen != needed:
            self._outgoing = deque(self._outgoing, maxlen=needed)
        self._outgoing.append(outgoing_pa)

    def _delayed(self, delay_steps: float) -> float:
        """Outgoing wave `delay_steps` ago, linear between two steps; 0 before the start."""
        whole = int(delay_steps)
        fraction = delay_steps - whole
        history = self._outgoing
        if len(history) < whole + 1:
            return 0.0
        newer = history[-whole] if whole > 0 else history[-1]
        older = history[-whole - 1]
        return newer + fraction * (older - newer)
