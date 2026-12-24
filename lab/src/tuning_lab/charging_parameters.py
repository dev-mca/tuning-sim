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


class SuperchargerType(Enum):
    ROOTS = "roots"
    SCREW = "screw"
    CENTRIFUGAL = "centrifugal"


@dataclass(frozen=True)
class DisplacementParameters:
    """Roots or twin-screw blower."""

    volume_per_revolution_m3: float
    volumetric_efficiency: float
    """Share of the swept volume that is filled at zero pressure rise."""
    leakage_kg_s_per_pa: float
    """Flow that slips back through the rotor gaps, per pascal of pressure rise."""
    isentropic_efficiency: float
    """eta_sc: 0.5-0.6 Roots (no internal compression), 0.65-0.75 screw (research.md §5.5)."""


@dataclass(frozen=True)
class SuperchargerParameters:
    type: SuperchargerType
    displacement: DisplacementParameters | None
    """Set for ROOTS and SCREW."""
    compressor: CompressorParameters | None
    """Set for CENTRIFUGAL."""
    belt_ratio: float
    """Stock pulley ratio: input shaft speed / crank speed."""
    internal_gear_ratio: float
    """Rotor speed / input shaft speed (step-up gear of a centrifugal charger, otherwise 1)."""
    drive_efficiency: float
    """Belt, gears and bearings."""
    drag_torque_nm: float
    """Crank torque that belt and bearings always cost."""
    charge_volume_m3: float
    duct_area_m2: float
    duct_length_m: float
    intercooler_effectiveness: float
    intercooler_loss_coefficient: float
    charge_temperature_lag_s: float
    bypass_area_m2: float
    bypass_discharge_coefficient: float
    bypass_opening_pa: float
    """Pressure drop across the throttle at which the bypass valve starts to open."""
    bypass_span_pa: float
    bypass_lag_s: float
