"""Data of the charging system (shared/engines/<id>.json, block "charging"), SI units."""

import math
from dataclasses import dataclass
from enum import Enum


class BlowOffType(Enum):
    """What happens with the charge air when the throttle shuts (research.md §5.4)."""

    ATMOSPHERIC = "atmospheric"
    RECIRCULATING = "recirculating"
    NONE = "none"


@dataclass(frozen=True)
class CompressorParameters:
    """Dimensionless radial compressor (ADR 0016); u = tip speed, c = mean inlet velocity."""

    wheel_diameter_m: float
    peak_flow_coefficient: float
    """c/u with the highest pressure; left of it the compressor surges."""
    choke_flow_coefficient: float
    """c/u where the pressure rise has dropped to zero."""
    head_coefficient: float
    """Isentropic head / u^2 at the peak."""
    shutoff_head_coefficient: float
    """Isentropic head / u^2 without flow."""
    work_coefficient: float
    work_slope: float
    """Euler work / u^2 = work_coefficient - work_slope * c/u (backswept blades)."""

    @property
    def inlet_area_m2(self) -> float:
        return math.pi / 4.0 * self.wheel_diameter_m * self.wheel_diameter_m


@dataclass(frozen=True)
class TurbineParameters:
    wheel_diameter_m: float
    flow_capacity: float
    """k_t in mdot sqrt(T3) = k_t sqrt(p3^2 - p4^2) (research.md §5.2), kg sqrt(K) / (s Pa)."""
    peak_efficiency: float
    optimal_blade_speed_ratio: float
    wastegate_capacity: float
    """Same as flow_capacity for the fully open wastegate."""
    afterburn_share: float
    """Share of the afterburn heat (§2.10a) released before the turbine: spools up on the 2-step."""


@dataclass(frozen=True)
class ChargingParameters:
    compressor: CompressorParameters
    turbine: TurbineParameters
    shaft_inertia_kg_m2: float
    shaft_friction_nm_s: float
    mechanical_efficiency: float
    initial_shaft_speed_rad_s: float
    charge_volume_m3: float
    duct_area_m2: float
    duct_length_m: float
    intercooler_effectiveness: float
    intercooler_loss_coefficient: float
    """Pressure loss = k * mdot^2, Pa s^2 / kg^2."""
    charge_temperature_lag_s: float
    wastegate_spring_pa: float
    """Gauge pressure on the actuator at which the wastegate starts to open."""
    wastegate_span_pa: float
    wastegate_lag_s: float
    blow_off_area_m2: float
    blow_off_discharge_coefficient: float
    blow_off_opening_pa: float
    """Pressure difference charge pipe - manifold that opens the valve."""
    blow_off_closing_gauge_pa: float
    blow_off_lag_s: float
