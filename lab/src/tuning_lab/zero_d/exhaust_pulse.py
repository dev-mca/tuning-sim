"""Exhaust pulse shapes for the sound, from the valve mass flow (docs/research.md §7.5).

An exhaust stroke has two parts: the blow-down (the cylinder pressure escapes at once when the
valve opens) and the push-out by the piston. How they mix depends on speed and load. The sound
model plays these shapes instead of a synthetic pulse; loudness stays its own business, so every
shape has the peak 1.
"""

import numpy as np

from tuning_lab import units
from tuning_lab.constants import AMBIENT_PRESSURE_PA
from tuning_lab.units import FloatArray
from tuning_lab.zero_d.cylinder import ZeroDOperatingPoint, simulate_cycle
from tuning_lab.zero_d.parameters import ZeroDEngine
from tuning_lab.zero_d.valves import DEG_PER_CYCLE


def exhaust_event_duration_deg(engine: ZeroDEngine) -> float:
    timing = engine.valve_timing
    return (timing.exhaust_close_deg - timing.exhaust_open_deg) % DEG_PER_CYCLE


def exhaust_pulse_shape(
    engine: ZeroDEngine, speed_rpm: float, load: float, points: int
) -> FloatArray:
    """Mass flow from EVO to EVC at `points` equally spaced angles (both ends included), peak 1.

    load = manifold pressure / ambient pressure. Backflow at the end of the event counts as 0.
    """
    speed = units.rpm_to_rad_s(speed_rpm)
    pressure = load * AMBIENT_PRESSURE_PA
    tables = engine.definition.tables
    trace = simulate_cycle(
        engine,
        ZeroDOperatingPoint(
            speed_rad_s=speed,
            intake_pressure_pa=pressure,
            ignition_deg=tables.ignition.lookup(speed, pressure),
            lambda_value=tables.lambda_target.lookup(speed, pressure),
        ),
    ).trace
    since_open = np.linspace(0.0, exhaust_event_duration_deg(engine), points)
    since_open_trace = (
        trace.crank_angle_deg[:-1] - engine.valve_timing.exhaust_open_deg
    ) % DEG_PER_CYCLE
    order = np.argsort(since_open_trace)
    flow = np.interp(since_open, since_open_trace[order], trace.exhaust_mass_flow_kg_s[:-1][order])
    flow = np.maximum(flow, 0.0)
    flow[0] = flow[-1] = 0.0
    shape: FloatArray = flow / flow.max()
    return shape
