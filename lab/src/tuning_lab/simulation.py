"""Fixed-step engine simulation: ECU + engine model + manifold + crank dynamics.

docs/plan.md §2.3 and research.md §9: fixed time step (1 ms), deterministic.
- Manifold pressure: explicit Euler with substeps (stiff near wide-open throttle).
- Crank speed: semi-implicit Euler, J d(omega)/dt = T_e - T_load (research.md §2.11).
"""

from dataclasses import dataclass

from tuning_lab import units
from tuning_lab.charging import ChargingState, Turbocharger
from tuning_lab.constants import (
    AMBIENT_PRESSURE_PA,
    AMBIENT_TEMPERATURE_K,
    LOWER_HEATING_VALUE_GASOLINE_J_KG,
    WARM_ENGINE_TEMPERATURE_K,
)
from tuning_lab.ecu import Ecu, EcuCommand, Tune
from tuning_lab.engine_definition import EngineDefinition
from tuning_lab.exhaust_system import ExhaustSystem
from tuning_lab.intake import (
    manifold_pressure_derivative_pa_s,
    orifice_mass_flow_kg_s,
    throttle_area_m2,
)
from tuning_lab.knock import KnockDetector
from tuning_lab.mvm import EngineModel, EngineOutputs, OperatingPoint
from tuning_lab.supercharger import Supercharger, SuperchargerState
from tuning_lab.table import Table2D
from tuning_lab.warm_up import WarmUpControl

DEFAULT_TIME_STEP_S = 1.0e-3
MANIFOLD_SUBSTEPS = 10
"""Manifold substeps per time step. Near wide-open throttle the manifold time constant drops
below 1 ms (steep throttle flow function); 10 substeps of 0.1 ms keep explicit Euler stable."""

STARTER_SPEED_RAD_S = units.rpm_to_rad_s(450.0)
"""Speed at which the starter lets go; above the stall speed of the drivetrain."""

MIN_MANIFOLD_PRESSURE_PA = 1.0e3
"""Lower bound so that the model never sees a vacuum (protects divisions)."""


@dataclass(frozen=True)
class SimulationState:
    """Snapshot after a time step (SI units)."""

    time_s: float
    speed_rad_s: float
    manifold_pressure_pa: float
    throttle: float
    load_torque_nm: float
    command: EcuCommand
    engine: EngineOutputs
    catalyst_temperature_k: float
    manifold_temperature_k: float = AMBIENT_TEMPERATURE_K
    knock_index: float = 0.0
    engine_temperature_k: float = WARM_ENGINE_TEMPERATURE_K
    """Coolant (research.md §2.10b)."""
    charging: ChargingState | None = None
    """The turbocharger; None for other engines."""
    supercharger: SuperchargerState | None = None
    """The belt-driven charger; None for other engines."""


class EngineSimulation:
    def __init__(
        self,
        definition: EngineDefinition,
        tune: Tune | None = None,
        true_ve: Table2D | None = None,
        initial_speed_rad_s: float | None = None,
        time_step_s: float = DEFAULT_TIME_STEP_S,
    ) -> None:
        tables = definition.tables
        self._definition = definition
        self._model = EngineModel(definition, true_ve)
        self._ecu = Ecu(
            tune if tune is not None else Tune.from_tables(tables),
            definition.displacement_m3,
            definition.rev_limit_rad_s,
            definition.rev_limit_hysteresis_rad_s,
            definition.overrun_cut,
            WarmUpControl(definition.cold_start, definition.idle_speed_rad_s),
            time_step_s,
        )
        self._charger: Turbocharger | Supercharger | None = None
        if definition.charging is not None:
            self._charger = Turbocharger(definition.charging, self._ecu.tune.boost.blow_off)
        elif definition.supercharger is not None:
            self._charger = Supercharger(definition.supercharger)
        self._knock = KnockDetector(definition.knock)
        self._time_step_s = time_step_s
        self._time_s = 0.0
        self._speed_rad_s = (
            initial_speed_rad_s if initial_speed_rad_s is not None else definition.idle_speed_rad_s
        )
        self._manifold_pressure_pa = AMBIENT_PRESSURE_PA
        self._manifold_temperature_k = AMBIENT_TEMPERATURE_K
        self._catalyst_temperature_k = definition.afterburn.catalyst_initial_k
        self._engine_temperature_k = WARM_ENGINE_TEMPERATURE_K
        self._pending: tuple[float, EcuCommand, EngineOutputs] | None = None

    @property
    def time_step_s(self) -> float:
        return self._time_step_s

    @property
    def speed_rad_s(self) -> float:
        return self._speed_rad_s

    @property
    def definition(self) -> EngineDefinition:
        return self._definition

    def set_belt_ratio(self, belt_ratio: float) -> None:
        """Fits another supercharger pulley (more ratio = more boost)."""
        if isinstance(self._charger, Supercharger):
            self._charger.belt_ratio = belt_ratio

    def set_primary_length_m(self, length_m: float) -> None:
        """Fits another exhaust manifold with this mean primary length (research.md §7.6a)."""
        self._model.primary_length_m = length_m

    def set_exhaust_system(self, system: ExhaustSystem) -> None:
        """Fits other catalysts and silencers (research.md §2.8a)."""
        self._model.exhaust_restriction = system.restriction()

    def set_launch_switch(self, held: bool) -> None:
        """Launch button held (2-step, research.md §3.4)."""
        self._ecu.set_launch_switch(held)

    def step(self, throttle: float, load_torque_nm: float) -> SimulationState:
        """Advances the simulation by one time step."""
        self.prepare(throttle)
        return self.finish(load_torque_nm)

    def prepare(self, throttle: float) -> EngineOutputs:
        """First half of a step: ECU, manifold and engine torque at the current speed.

        The drivetrain needs the engine torque before it can tell the load torque (clutch),
        so a step can be split: prepare(throttle), then finish(load_torque_nm).
        """
        dt = self._time_step_s
        charger = self._charger
        upstream_pressure = AMBIENT_PRESSURE_PA
        if charger is not None:
            upstream_pressure = charger.boost_pressure_pa
            self._manifold_temperature_k = charger.charge_temperature_k
        self._ecu.observe_temperatures(self._engine_temperature_k, self._catalyst_temperature_k)
        command = self._ecu.update(
            self._speed_rad_s,
            self._manifold_pressure_pa,
            self._manifold_temperature_k,
            throttle,
            upstream_pressure,
        )
        if charger is not None:
            charger.update_valves(
                command.wastegate_duty, self._manifold_pressure_pa, self._speed_rad_s, dt
            )
        self._integrate_manifold(throttle, command.idle_air, dt)
        turbine_rise = charger.turbine_pressure_rise_pa if charger is not None else 0.0
        outputs = self._model.evaluate(
            OperatingPoint(
                speed_rad_s=self._speed_rad_s,
                manifold_pressure_pa=self._manifold_pressure_pa,
                manifold_temperature_k=self._manifold_temperature_k,
                fuel_mass_per_cycle_kg=command.fuel_mass_per_cycle_kg,
                ignition_deg=command.ignition_deg,
                spark_cut=command.spark_cut,
                turbine_pressure_rise_pa=turbine_rise,
                charger_torque_nm=charger.drive_torque_nm if charger is not None else 0.0,
                octane_ron=self._ecu.tune.knock.octane_ron,
                knock_index=self._knock.index,
                engine_temperature_k=self._engine_temperature_k,
            )
        )
        self._knock.update(outputs.knock_excess_deg, dt)
        self._ecu.observe_knock(self._knock.index)
        if charger is not None:
            charger.update_shaft(
                outputs.air_mass_flow_kg_s + outputs.fuel_mass_flow_kg_s,
                outputs.exhaust_temperature_k,
                outputs.afterburn_temperature_rise_k,
                outputs.exhaust_pressure_pa - turbine_rise,
                dt,
            )
        self._pending = (throttle, command, outputs)
        return outputs

    def finish(self, load_torque_nm: float) -> SimulationState:
        """Second half of a step: crank speed and catalyst with the given load torque."""
        if self._pending is None:
            raise RuntimeError("call prepare() before finish()")
        throttle, command, outputs = self._pending
        self._pending = None
        dt = self._time_step_s
        # Semi-implicit Euler for the crank: new speed from the current torque balance.
        acceleration = (outputs.brake_torque_nm - load_torque_nm) / self._definition.inertia_kg_m2
        self._speed_rad_s = max(0.0, self._speed_rad_s + dt * acceleration)
        self._update_catalyst(outputs, dt)
        self._update_engine_temperature(outputs, dt)
        self._time_s += dt
        charger = self._charger
        return SimulationState(
            time_s=self._time_s,
            speed_rad_s=self._speed_rad_s,
            manifold_pressure_pa=self._manifold_pressure_pa,
            throttle=throttle,
            load_torque_nm=load_torque_nm,
            command=command,
            engine=outputs,
            catalyst_temperature_k=self._catalyst_temperature_k,
            manifold_temperature_k=self._manifold_temperature_k,
            knock_index=self._knock.index,
            engine_temperature_k=self._engine_temperature_k,
            charging=charger.state() if isinstance(charger, Turbocharger) else None,
            supercharger=charger.state() if isinstance(charger, Supercharger) else None,
        )

    def set_speed_rad_s(self, speed_rad_s: float) -> None:
        """Sets the crank speed, e.g. when the clutch locks or the starter restarts the engine."""
        self._speed_rad_s = max(0.0, speed_rad_s)

    def restart(self, cold: bool) -> None:
        """The starter turns the engine: cold (everything at ambient) or at running temperature."""
        initial = self._definition.afterburn.catalyst_initial_k
        self._engine_temperature_k = AMBIENT_TEMPERATURE_K if cold else WARM_ENGINE_TEMPERATURE_K
        self._catalyst_temperature_k = AMBIENT_TEMPERATURE_K if cold else initial
        self._manifold_pressure_pa = AMBIENT_PRESSURE_PA
        self._speed_rad_s = STARTER_SPEED_RAD_S
        self._ecu.restart(cold)

    def set_shift_cut_request(self, requested: bool) -> None:
        """The gearbox is shifting (torque interruption): flat shift may cut the spark."""
        self._ecu.set_shift_cut_request(requested)

    def _update_catalyst(self, outputs: EngineOutputs, dt: float) -> None:
        """First-order lag towards exhaust temperature plus afterburn (research.md §2.10a)."""
        target = outputs.exhaust_temperature_k + outputs.afterburn_temperature_rise_k
        time_constant = self._definition.afterburn.catalyst_time_constant_s
        # Little gas carries little heat: the catalyst follows slowly at idle (§2.10a).
        flow = outputs.air_mass_flow_kg_s + outputs.fuel_mass_flow_kg_s
        flow_factor = flow / (flow + self._definition.thermal.catalyst_flow_scale_kg_s)
        self._catalyst_temperature_k = (
            self._catalyst_temperature_k
            + dt * (target - self._catalyst_temperature_k) / time_constant * flow_factor
        )

    def _update_engine_temperature(self, outputs: EngineOutputs, dt: float) -> None:
        """The wall heat of the combustion warms the engine; the thermostat holds the end."""
        heat_w = (
            self._definition.combustion.cooling_fraction
            * outputs.fuel_mass_flow_kg_s
            * LOWER_HEATING_VALUE_GASOLINE_J_KG
        )
        self._engine_temperature_k = min(
            WARM_ENGINE_TEMPERATURE_K,
            self._engine_temperature_k
            + dt * heat_w / self._definition.thermal.heat_capacity_j_per_k,
        )

    def _integrate_manifold(self, throttle: float, idle_air: float, dt: float) -> None:
        intake = self._definition.intake
        idle_valve = self._definition.cold_start.idle_air_factor * intake.throttle_leak_area_m2
        area = throttle_area_m2(throttle, intake) + idle_air * idle_valve
        sub_dt = dt / MANIFOLD_SUBSTEPS
        pressure = self._manifold_pressure_pa
        charger = self._charger
        upstream_pressure, upstream_temperature = AMBIENT_PRESSURE_PA, AMBIENT_TEMPERATURE_K
        for _ in range(MANIFOLD_SUBSTEPS):
            if charger is not None:
                upstream_pressure = charger.boost_pressure_pa
                upstream_temperature = charger.charge_temperature_k
            throttle_flow = orifice_mass_flow_kg_s(
                area,
                intake.throttle_discharge_coefficient,
                upstream_pressure,
                upstream_temperature,
                pressure,
            )
            cylinder_flow = self._model.air_mass_flow_kg_s(
                self._speed_rad_s, pressure, self._manifold_temperature_k
            )
            derivative = manifold_pressure_derivative_pa_s(
                throttle_flow,
                cylinder_flow,
                self._manifold_temperature_k,
                intake.manifold_volume_m3,
            )
            pressure = max(MIN_MANIFOLD_PRESSURE_PA, pressure + sub_dt * derivative)
            if charger is not None:
                charger.integrate_air_path(throttle_flow, sub_dt)
        self._manifold_pressure_pa = pressure
