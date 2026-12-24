"""Belt-driven superchargers: Roots, twin-screw and centrifugal (docs/research.md §5.5, ADR 0017).

Air path:  ambient -> supercharger -> intercooler -> charge volume -> throttle -> manifold
                          ^------------ bypass valve ------------/

The crankshaft drives the rotors through a belt, so boost is there at once (no turbo lag), but
the drive power comes straight out of the engine torque. A positive-displacement charger (Roots,
screw) moves a fixed volume per revolution and pushes against whatever pressure is behind it; a
centrifugal charger is a turbo compressor whose speed is tied to the engine speed.
"""

import math
from dataclasses import dataclass

from tuning_lab.charging import (
    compressor_head_j_kg,
    compressor_pressure_ratio,
    compressor_work_j_kg,
)
from tuning_lab.charging_parameters import (
    CompressorParameters,
    DisplacementParameters,
    SuperchargerParameters,
)
from tuning_lab.constants import (
    AMBIENT_PRESSURE_PA,
    AMBIENT_TEMPERATURE_K,
    CP_AIR_J_KG_K,
    GAMMA_AIR,
    GAS_CONSTANT_AIR_J_KG_K,
)
from tuning_lab.intake import orifice_mass_flow_kg_s

MIN_DRIVE_SPEED_RAD_S = 10.0
"""Drive power is divided by at least this engine speed (finite torque near standstill)."""


@dataclass(frozen=True)
class SuperchargerState:
    """Snapshot of the supercharger (SI units)."""

    boost_pressure_pa: float
    """Absolute pressure in front of the throttle."""
    charge_temperature_k: float
    speed_rad_s: float
    """Rotor or wheel speed."""
    flow_kg_s: float
    pressure_ratio: float
    bypass_opening: float
    drive_torque_nm: float
    """Taken from the crankshaft."""


class Supercharger:
    """Dynamic state of a belt-driven charger; same step interface as Turbocharger."""

    turbine_pressure_rise_pa = 0.0
    """No turbine in the exhaust."""

    def __init__(self, parameters: SuperchargerParameters) -> None:
        self._parameters = parameters
        self.belt_ratio = parameters.belt_ratio
        self._boost_pressure_pa = AMBIENT_PRESSURE_PA
        self._charge_temperature_k = AMBIENT_TEMPERATURE_K
        self._engine_speed_rad_s = 0.0
        self._speed_rad_s = 0.0
        self._flow_kg_s = 0.0
        self._pressure_ratio = 1.0
        self._bypass_opening = 0.0
        self._drive_torque_nm = parameters.drag_torque_nm

    @property
    def boost_pressure_pa(self) -> float:
        return self._boost_pressure_pa

    @property
    def charge_temperature_k(self) -> float:
        return self._charge_temperature_k

    @property
    def drive_torque_nm(self) -> float:
        return self._drive_torque_nm

    def state(self) -> SuperchargerState:
        return SuperchargerState(
            boost_pressure_pa=self._boost_pressure_pa,
            charge_temperature_k=self._charge_temperature_k,
            speed_rad_s=self._speed_rad_s,
            flow_kg_s=self._flow_kg_s,
            pressure_ratio=self._pressure_ratio,
            bypass_opening=self._bypass_opening,
            drive_torque_nm=self._drive_torque_nm,
        )

    def update_valves(
        self, _wastegate_duty: float, manifold_pressure_pa: float, engine_speed_rad_s: float,
        dt: float,
    ) -> None:  # fmt: skip
        """Rotor speed from the belt and the bypass valve, once per time step.

        The bypass diaphragm sees the pressure drop across the throttle: closed at full load,
        open at part load, so the blower only stirs air in circles and costs little power.
        """
        p = self._parameters
        self._engine_speed_rad_s = engine_speed_rad_s
        self._speed_rad_s = engine_speed_rad_s * self.belt_ratio * p.internal_gear_ratio
        difference = self._boost_pressure_pa - manifold_pressure_pa
        target = min(max((difference - p.bypass_opening_pa) / p.bypass_span_pa, 0.0), 1.0)
        self._bypass_opening += dt * (target - self._bypass_opening) / p.bypass_lag_s

    def integrate_air_path(self, throttle_flow_kg_s: float, sub_dt: float) -> None:
        """One substep: charger flow, bypass and pressure of the charge volume."""
        p = self._parameters
        if p.displacement is not None:
            self._flow_kg_s = self._displacement_flow_kg_s(p.displacement)
        elif p.compressor is not None:
            self._flow_kg_s = self._centrifugal_flow_kg_s(p.compressor, sub_dt)
        bypass_flow = 0.0
        if self._boost_pressure_pa > AMBIENT_PRESSURE_PA:
            bypass_flow = orifice_mass_flow_kg_s(
                p.bypass_area_m2 * self._bypass_opening,
                p.bypass_discharge_coefficient,
                self._boost_pressure_pa,
                self._charge_temperature_k,
                AMBIENT_PRESSURE_PA,
            )
        # Filling and emptying of the charge volume, like the manifold (§2.5).
        net_flow = self._flow_kg_s - throttle_flow_kg_s - bypass_flow
        self._boost_pressure_pa += (
            sub_dt
            * GAS_CONSTANT_AIR_J_KG_K
            * self._charge_temperature_k
            / p.charge_volume_m3
            * net_flow
        )

    def _displacement_flow_kg_s(self, blower: DisplacementParameters) -> float:
        """mdot = eta_v rho_1 V_sc N_sc / 60 minus the leakage through the rotor gaps (§5.5)."""
        p = self._parameters
        density = AMBIENT_PRESSURE_PA / (GAS_CONSTANT_AIR_J_KG_K * AMBIENT_TEMPERATURE_K)
        swept = density * blower.volume_per_revolution_m3 * self._speed_rad_s / (2.0 * math.pi)
        # The rotors push against the pressure in front of the intercooler.
        previous = self._flow_kg_s
        outlet = self._boost_pressure_pa + p.intercooler_loss_coefficient * previous * previous
        self._pressure_ratio = outlet / AMBIENT_PRESSURE_PA
        slip = blower.leakage_kg_s_per_pa * (outlet - AMBIENT_PRESSURE_PA)
        return max(blower.volumetric_efficiency * swept - slip, 0.0)

    def _centrifugal_flow_kg_s(self, compressor: CompressorParameters, sub_dt: float) -> float:
        """Same wheel and duct model as the turbo compressor (§5.4a), speed from the belt."""
        p = self._parameters
        flow = self._flow_kg_s
        tip_speed, velocity = self._wheel_velocities_m_s(compressor)
        head = compressor_head_j_kg(tip_speed, velocity, compressor)
        self._pressure_ratio = compressor_pressure_ratio(head)
        driving_pressure = (
            AMBIENT_PRESSURE_PA * self._pressure_ratio
            - p.intercooler_loss_coefficient * flow * abs(flow)
            - self._boost_pressure_pa
        )
        return flow + sub_dt * p.duct_area_m2 / p.duct_length_m * driving_pressure

    def _wheel_velocities_m_s(self, compressor: CompressorParameters) -> tuple[float, float]:
        density = AMBIENT_PRESSURE_PA / (GAS_CONSTANT_AIR_J_KG_K * AMBIENT_TEMPERATURE_K)
        tip_speed = self._speed_rad_s * compressor.wheel_diameter_m / 2.0
        return tip_speed, self._flow_kg_s / (density * compressor.inlet_area_m2)

    def _specific_work_j_kg(self) -> float:
        """Work per kilogram of air; it becomes heat in the charge air and load on the belt."""
        p = self._parameters
        if p.displacement is not None:
            # P_sc = mdot cp T1 (Pi^((g-1)/g) - 1) / eta_sc (§5.5)
            ratio = max(self._pressure_ratio, 1.0)
            rise = ratio ** ((GAMMA_AIR - 1.0) / GAMMA_AIR) - 1.0
            return (
                CP_AIR_J_KG_K * AMBIENT_TEMPERATURE_K * rise / p.displacement.isentropic_efficiency
            )
        assert p.compressor is not None
        tip_speed, velocity = self._wheel_velocities_m_s(p.compressor)
        return compressor_work_j_kg(tip_speed, velocity, p.compressor)

    def update_shaft(
        self,
        _exhaust_flow_kg_s: float,
        _exhaust_temperature_k: float,
        _afterburn_rise_k: float,
        _outlet_pressure_pa: float,
        dt: float,
    ) -> None:
        """Crank torque for the drive and charge temperature behind the intercooler."""
        p = self._parameters
        work = self._specific_work_j_kg()
        power = abs(self._flow_kg_s) * work / p.drive_efficiency
        # T_aux = P_sc / omega (§5.5); the rotor inertia is part of the engine inertia.
        self._drive_torque_nm = p.drag_torque_nm + power / max(
            self._engine_speed_rad_s, MIN_DRIVE_SPEED_RAD_S
        )
        heating = work / CP_AIR_J_KG_K if self._flow_kg_s > 0.0 else 0.0
        target = AMBIENT_TEMPERATURE_K + (1.0 - p.intercooler_effectiveness) * heating
        self._charge_temperature_k += (
            dt * (target - self._charge_temperature_k) / p.charge_temperature_lag_s
        )
