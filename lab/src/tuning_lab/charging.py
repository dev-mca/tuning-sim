"""Turbocharger, intercooler, wastegate and blow-off valve (docs/research.md §5, ADR 0016).

Air path:  ambient -> compressor -> intercooler -> charge volume -> throttle -> manifold
Gas path:  cylinders -> exhaust manifold (p3) -> turbine | wastegate -> exhaust system (p4)

The compressor duct has inertia (Greitzer model): the flow is a state, driven by the difference
between the pressure the compressor can build and the pressure in the charge volume. If the
throttle shuts without a blow-off valve, the flow collapses, reverses and recovers again and
again: compressor surge comes out of the equations, it is not scripted.
"""

import math
from dataclasses import dataclass

from tuning_lab.charging_parameters import (
    BlowOffType,
    ChargingParameters,
    CompressorParameters,
    TurbineParameters,
)
from tuning_lab.constants import (
    AMBIENT_PRESSURE_PA,
    AMBIENT_TEMPERATURE_K,
    CP_AIR_J_KG_K,
    CP_EXHAUST_J_KG_K,
    GAMMA_AIR,
    GAMMA_EXHAUST,
    GAS_CONSTANT_AIR_J_KG_K,
)
from tuning_lab.intake import orifice_mass_flow_kg_s

MIN_ISENTROPIC_FACTOR = 0.5
"""Lower bound of 1 + head / (cp T1): a stalled wheel cannot create a vacuum."""

MIN_TURBINE_SPEED_RAD_S = 1000.0
"""Shaft power is divided by at least this speed (torque stays finite near standstill, §5.3)."""

TURBINE_PRESSURE_LAG_S = 0.02
"""Filling of the exhaust manifold; also breaks the algebraic loop between p3 and the torque."""


STALL_START_M_S = 80.0
STALL_SPAN_M_S = 120.0
"""Tip speed range over which the stalled branch of the speed lines develops."""

SURGE_MIN_GAUGE_PA = 1.0e4
"""Reversed flow below this gauge pressure (idling turbo) is inaudible and harmless."""

BLOW_OFF_HYSTERESIS = 2.0
"""The valve needs this many times its closing gauge pressure to open (no chatter)."""


@dataclass(frozen=True)
class ChargingState:
    """Snapshot of the charging system (SI units)."""

    boost_pressure_pa: float
    """Absolute pressure in front of the throttle."""
    charge_temperature_k: float
    shaft_speed_rad_s: float
    compressor_flow_kg_s: float
    compressor_pressure_ratio: float
    blow_off_flow_kg_s: float
    wastegate_opening: float
    turbine_pressure_rise_pa: float
    turbine_flow_share: float
    surging: bool


def compressor_head_j_kg(
    tip_speed_m_s: float, velocity_m_s: float, compressor: CompressorParameters
) -> float:
    """Isentropic head over the flow velocity at one tip speed (one speed line of the map).

    Right of the peak: parabola down to choke. Left of it the head drops towards the shut-off
    value (stalled blades), which makes this branch unstable = surge. Reversed flow meets a
    quadratic resistance. Written with velocities instead of coefficients, it stays valid for a
    standing wheel, where it is a plain flow resistance.
    """
    tip_squared = tip_speed_m_s * tip_speed_m_s
    peak_velocity = compressor.peak_flow_coefficient * tip_speed_m_s
    span = compressor.choke_flow_coefficient - compressor.peak_flow_coefficient
    if velocity_m_s >= peak_velocity:
        excess = (velocity_m_s - peak_velocity) / span
        return compressor.head_coefficient * (tip_squared - excess * excess)
    # The stall drop fades in with the wheel speed: a slowly turning wheel does not surge.
    stall = min(max((tip_speed_m_s - STALL_START_M_S) / STALL_SPAN_M_S, 0.0), 1.0)
    shutoff = compressor.head_coefficient - stall * (
        compressor.head_coefficient - compressor.shutoff_head_coefficient
    )
    if velocity_m_s >= 0.0:
        x = velocity_m_s / peak_velocity
        blend = x * x * (3.0 - 2.0 * x)
        return tip_squared * (shutoff + (compressor.head_coefficient - shutoff) * blend)
    backflow = velocity_m_s / span
    return shutoff * tip_squared + compressor.head_coefficient * backflow * backflow


def compressor_pressure_ratio(head_j_kg: float) -> float:
    """Pi_c = (1 + head / (cp T1))^(gamma/(gamma-1)), the isentropic relation of §5.1."""
    factor = max(1.0 + head_j_kg / (CP_AIR_J_KG_K * AMBIENT_TEMPERATURE_K), MIN_ISENTROPIC_FACTOR)
    return factor ** (GAMMA_AIR / (GAMMA_AIR - 1.0))


def compressor_work_j_kg(
    tip_speed_m_s: float, velocity_m_s: float, compressor: CompressorParameters
) -> float:
    """Specific work the wheel puts into the air (Euler turbine equation), never negative.

    The efficiency of §5.1 is not a separate map: eta_c = isentropic head / this work.
    """
    slope_term = compressor.work_slope * abs(velocity_m_s) * tip_speed_m_s
    return max(compressor.work_coefficient * tip_speed_m_s * tip_speed_m_s - slope_term, 0.0)


def turbine_inlet_pressure_pa(
    exhaust_flow_kg_s: float, inlet_temperature_k: float, outlet_pressure_pa: float, capacity: float
) -> float:
    """Stodola's ellipse law (§5.2) solved for p3: p3^2 = p4^2 + mdot^2 T3 / k^2."""
    reduced_flow = exhaust_flow_kg_s * math.sqrt(inlet_temperature_k) / capacity
    return math.sqrt(outlet_pressure_pa * outlet_pressure_pa + reduced_flow * reduced_flow)


def turbine_efficiency(blade_speed_ratio: float, turbine: TurbineParameters) -> float:
    """Parabola over u/c_s with its maximum at the optimal blade speed ratio (§5.2)."""
    x = blade_speed_ratio / turbine.optimal_blade_speed_ratio
    return max(turbine.peak_efficiency * x * (2.0 - x), 0.0)


class Turbocharger:
    """Dynamic state of the charging system; stepped by EngineSimulation."""

    drive_torque_nm = 0.0
    """The exhaust gas drives the shaft, not the crank."""

    def __init__(
        self, parameters: ChargingParameters, blow_off: BlowOffType = BlowOffType.ATMOSPHERIC
    ) -> None:
        self._parameters = parameters
        self.blow_off = blow_off
        self._boost_pressure_pa = AMBIENT_PRESSURE_PA
        self._charge_temperature_k = AMBIENT_TEMPERATURE_K
        self._shaft_speed_rad_s = parameters.initial_shaft_speed_rad_s
        self._compressor_flow_kg_s = 0.0
        self._pressure_ratio = 1.0
        self._blow_off_requested = False
        self._blow_off_opening = 0.0
        self._blow_off_flow_kg_s = 0.0
        self._wastegate_opening = 0.0
        self._turbine_pressure_rise_pa = 0.0
        self._turbine_share = 1.0
        self._surging = False

    @property
    def boost_pressure_pa(self) -> float:
        return self._boost_pressure_pa

    @property
    def charge_temperature_k(self) -> float:
        return self._charge_temperature_k

    @property
    def turbine_pressure_rise_pa(self) -> float:
        return self._turbine_pressure_rise_pa

    def state(self) -> ChargingState:
        return ChargingState(
            boost_pressure_pa=self._boost_pressure_pa,
            charge_temperature_k=self._charge_temperature_k,
            shaft_speed_rad_s=self._shaft_speed_rad_s,
            compressor_flow_kg_s=self._compressor_flow_kg_s,
            compressor_pressure_ratio=self._pressure_ratio,
            blow_off_flow_kg_s=self._blow_off_flow_kg_s,
            wastegate_opening=self._wastegate_opening,
            turbine_pressure_rise_pa=self._turbine_pressure_rise_pa,
            turbine_flow_share=self._turbine_share,
            surging=self._surging,
        )

    def update_valves(
        self,
        wastegate_duty: float,
        manifold_pressure_pa: float,
        _engine_speed_rad_s: float,
        dt: float,
    ) -> None:
        """Wastegate actuator and blow-off valve (research.md §5.4), once per time step."""
        p = self._parameters
        # The solenoid bleeds boost off the actuator: more duty = less pressure on the diaphragm
        # = wastegate opens later = more boost. Duty 0 gives spring pressure only.
        gauge = self._boost_pressure_pa - AMBIENT_PRESSURE_PA
        actuator = gauge * (1.0 - wastegate_duty)
        opening = min(max((actuator - p.wastegate_spring_pa) / p.wastegate_span_pa, 0.0), 1.0)
        self._wastegate_opening += dt * (opening - self._wastegate_opening) / p.wastegate_lag_s

        difference = self._boost_pressure_pa - manifold_pressure_pa
        if self.blow_off is BlowOffType.NONE or gauge < p.blow_off_closing_gauge_pa:
            self._blow_off_requested = False
        elif (
            difference > p.blow_off_opening_pa
            and gauge > BLOW_OFF_HYSTERESIS * p.blow_off_closing_gauge_pa
        ):
            self._blow_off_requested = True
        target = 1.0 if self._blow_off_requested else 0.0
        self._blow_off_opening += dt * (target - self._blow_off_opening) / p.blow_off_lag_s

    def integrate_air_path(self, throttle_flow_kg_s: float, sub_dt: float) -> None:
        """One substep: compressor duct flow and pressure of the charge volume."""
        p = self._parameters
        compressor = p.compressor
        tip_speed = self._shaft_speed_rad_s * compressor.wheel_diameter_m / 2.0
        density = AMBIENT_PRESSURE_PA / (GAS_CONSTANT_AIR_J_KG_K * AMBIENT_TEMPERATURE_K)
        velocity = self._compressor_flow_kg_s / (density * compressor.inlet_area_m2)
        head = compressor_head_j_kg(tip_speed, velocity, compressor)
        self._pressure_ratio = compressor_pressure_ratio(head)
        gauge = self._boost_pressure_pa - AMBIENT_PRESSURE_PA
        self._surging = velocity < 0.0 and gauge > SURGE_MIN_GAUGE_PA

        flow = self._compressor_flow_kg_s
        intercooler_loss = p.intercooler_loss_coefficient * flow * abs(flow)
        driving_pressure = (
            AMBIENT_PRESSURE_PA * self._pressure_ratio - intercooler_loss - self._boost_pressure_pa
        )
        # Greitzer: momentum balance of the air column in the duct, dmdot/dt = A/L * dp.
        self._compressor_flow_kg_s = (
            flow + sub_dt * p.duct_area_m2 / p.duct_length_m * driving_pressure
        )
        self._blow_off_flow_kg_s = 0.0
        if self._boost_pressure_pa > AMBIENT_PRESSURE_PA:
            self._blow_off_flow_kg_s = orifice_mass_flow_kg_s(
                p.blow_off_area_m2 * self._blow_off_opening,
                p.blow_off_discharge_coefficient,
                self._boost_pressure_pa,
                self._charge_temperature_k,
                AMBIENT_PRESSURE_PA,
            )
        # Filling and emptying of the charge volume, like the manifold (§2.5).
        net_flow = self._compressor_flow_kg_s - throttle_flow_kg_s - self._blow_off_flow_kg_s
        self._boost_pressure_pa += (
            sub_dt
            * GAS_CONSTANT_AIR_J_KG_K
            * self._charge_temperature_k
            / p.charge_volume_m3
            * net_flow
        )

    def update_shaft(
        self,
        exhaust_flow_kg_s: float,
        exhaust_temperature_k: float,
        afterburn_rise_k: float,
        outlet_pressure_pa: float,
        dt: float,
    ) -> None:
        """Turbine, shaft speed (§5.2, §5.3) and charge temperature after the intercooler."""
        p = self._parameters
        turbine = p.turbine
        inlet_temperature = exhaust_temperature_k + turbine.afterburn_share * afterburn_rise_k
        bypass = turbine.wastegate_capacity * self._wastegate_opening
        capacity = turbine.flow_capacity + bypass
        inlet_pressure = turbine_inlet_pressure_pa(
            exhaust_flow_kg_s, inlet_temperature, outlet_pressure_pa, capacity
        )
        # Turbine and wastegate see the same pressures, so the flow splits by capacity.
        self._turbine_share = turbine.flow_capacity / capacity
        exponent = (GAMMA_EXHAUST - 1.0) / GAMMA_EXHAUST
        expansion = 1.0 - (inlet_pressure / outlet_pressure_pa) ** (-exponent)
        ideal_work = CP_EXHAUST_J_KG_K * inlet_temperature * expansion
        turbine_power = 0.0
        if ideal_work > 0.0:
            blade_speed = self._shaft_speed_rad_s * turbine.wheel_diameter_m / 2.0
            ratio = blade_speed / math.sqrt(2.0 * ideal_work)
            turbine_power = (
                exhaust_flow_kg_s
                * self._turbine_share
                * ideal_work
                * turbine_efficiency(ratio, turbine)
            )
        rise = inlet_pressure - outlet_pressure_pa
        self._turbine_pressure_rise_pa += (
            dt * (rise - self._turbine_pressure_rise_pa) / TURBINE_PRESSURE_LAG_S
        )

        compressor = p.compressor
        density = AMBIENT_PRESSURE_PA / (GAS_CONSTANT_AIR_J_KG_K * AMBIENT_TEMPERATURE_K)
        tip_speed = self._shaft_speed_rad_s * compressor.wheel_diameter_m / 2.0
        velocity = self._compressor_flow_kg_s / (density * compressor.inlet_area_m2)
        work = compressor_work_j_kg(tip_speed, velocity, compressor)
        compressor_power = abs(self._compressor_flow_kg_s) * work
        # J dw/dt = (eta_m P_t - P_c) / w - friction (research.md §5.3)
        torque = (p.mechanical_efficiency * turbine_power - compressor_power) / max(
            self._shaft_speed_rad_s, MIN_TURBINE_SPEED_RAD_S
        ) - p.shaft_friction_nm_s * self._shaft_speed_rad_s
        self._shaft_speed_rad_s = max(
            0.0, self._shaft_speed_rad_s + dt * torque / p.shaft_inertia_kg_m2
        )

        # §5.1 outlet temperature, then the intercooler (§5.4): T = T2 - eps (T2 - T_amb).
        heating = work / CP_AIR_J_KG_K if self._compressor_flow_kg_s > 0.0 else 0.0
        target = AMBIENT_TEMPERATURE_K + (1.0 - p.intercooler_effectiveness) * heating
        self._charge_temperature_k += (
            dt * (target - self._charge_temperature_k) / p.charge_temperature_lag_s
        )
