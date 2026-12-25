"""Minimal speed-density ECU (docs/research.md §2.2, §2.4, §3).

Concepts as in Speeduino/rusEFI (no code taken from them, they are GPL):
load = MAP, read VE / lambda target / ignition from tables, compute the fuel mass.
Rev limiter: hard fuel cut with hysteresis.
Overrun (deceleration) fuel cut: throttle closed above a speed threshold (research.md §3.3).
With the cut switched off the ECU keeps fuelling in overrun, optionally with retarded ignition
and extra fuel: the "pops & bangs" map (research.md §3.3, §2.10a).
Launch control (2-step, research.md §3.4): with the launch switch held and the throttle open the
ECU retards the ignition and holds a lower speed limit by cutting the spark while it keeps
injecting, so the unburnt mixture can bang in the exhaust.
Boost control (research.md §3.3, §5.4): open-loop wastegate duty from a table plus a PID trim.
Knock control (research.md §3.3, §4.3): takes ignition back when the sensor hears knock.
"""

from dataclasses import dataclass

from tuning_lab import units
from tuning_lab.charging_parameters import BlowOffType
from tuning_lab.constants import (
    AFR_STOICH_GASOLINE,
    AMBIENT_PRESSURE_PA,
    WARM_ENGINE_TEMPERATURE_K,
)
from tuning_lab.engine_definition import EngineTables, OverrunCutParameters
from tuning_lab.mvm import DEFAULT_OCTANE_RON, air_density_kg_m3
from tuning_lab.table import Table2D
from tuning_lab.warm_up import WarmUpControl


@dataclass(frozen=True)
class OverrunSettings:
    """What the ECU does when the driver lifts off at speed (research.md §3.3)."""

    fuel_cut: bool = True
    """True: no fuel in overrun (stock). False: keep fuelling (needed for pops)."""
    retard_deg: float = 0.0
    """Ignition taken back from the map while fuelling in overrun, deg."""
    enrichment: float = 0.0
    """Extra fuel while fuelling in overrun, as a fraction (0.1 = +10 %)."""


DEFAULT_LAUNCH_RPM = 4000.0
"""Typical 2-step launch speed of a naturally aspirated engine (research.md §3.4)."""


@dataclass(frozen=True)
class LaunchSettings:
    """Launch control / 2-step while standing (research.md §3.4)."""

    enabled: bool = False
    """Stock ECUs have no launch control."""
    launch_speed_rad_s: float = units.rpm_to_rad_s(DEFAULT_LAUNCH_RPM)
    """Speed the ECU holds by cutting the spark while the launch switch is held."""
    retard_deg: float = 0.0
    """Ignition taken back from the map while launch control is active, deg."""
    flat_shift: bool = False
    """Flat shift: cut the spark during an upshift at open throttle (research.md §3.4)."""


@dataclass(frozen=True)
class BoostSettings:
    """Boost controller of the ECU and the blow-off valve fitted to the car (research.md §3.3)."""

    closed_loop: bool = True
    """False: only the open-loop duty table."""
    kp_per_pa: float = 0.4e-5
    """Duty per pascal of boost error (0.4e-5 = 0.4 % per kPa)."""
    ki_per_pa_s: float = 0.8e-5
    kd_s_per_pa: float = 0.02e-5
    overboost_cut_pa: float = 2.6e5
    """Absolute charge pressure at which the ECU cuts the fuel."""
    blow_off: BlowOffType = BlowOffType.ATMOSPHERIC


@dataclass(frozen=True)
class KnockSettings:
    control_enabled: bool = True
    octane_ron: float = DEFAULT_OCTANE_RON
    """Fuel in the tank. Not an ECU value, but chosen together with the tune."""


INTEGRATOR_WINDOW_PA = 3.0e4
"""The PID integrator only works this close to the target (no windup during turbo lag)."""
INTEGRATOR_LIMIT = 0.4
BOOST_ACTIVE_MARGIN_PA = 5.0e3
"""Targets less than this above ambient mean "no boost wanted": the wastegate stays open."""

KNOCK_RETARD_STEP_DEG = 2.0
KNOCK_EVENT_INTERVAL_S = 0.05
KNOCK_RECOVERY_DEG_PER_S = 1.0
KNOCK_MAX_RETARD_DEG = 12.0


@dataclass(frozen=True)
class Tune:
    """The tables and settings an ECU works with; this is what the user tunes."""

    ve: Table2D
    lambda_target: Table2D
    ignition: Table2D
    overrun: OverrunSettings = OverrunSettings()
    launch: LaunchSettings = LaunchSettings()
    boost_target: Table2D | None = None
    wastegate_duty: Table2D | None = None
    iat_correction: Table2D | None = None
    boost: BoostSettings = BoostSettings()
    knock: KnockSettings = KnockSettings()

    @classmethod
    def from_tables(cls, tables: EngineTables) -> "Tune":
        """The stock tune shipped with an engine definition.

        Variants: dataclasses.replace(tune, ignition=tune.ignition.with_offset(3.0)).
        """
        return cls(
            tables.ve,
            tables.lambda_target,
            tables.ignition,
            boost_target=tables.boost_target,
            wastegate_duty=tables.wastegate_duty,
            iat_correction=tables.iat_correction,
        )


@dataclass(frozen=True)
class EcuCommand:
    fuel_mass_per_cycle_kg: float
    ignition_deg: float
    lambda_target: float
    fuel_cut: bool
    overrun_fueling: bool = False
    """True while the ECU fuels in overrun (fuel cut switched off): pops are possible."""
    launch_active: bool = False
    """True while launch control works (enabled, switch held, throttle open)."""
    spark_cut: bool = False
    """True while launch control or flat shift cuts the spark but keeps injecting."""
    flat_shift_active: bool = False
    """True while flat shift cuts the spark during a shift."""
    boost_target_pa: float = AMBIENT_PRESSURE_PA
    wastegate_duty: float = 0.0
    knock_retard_deg: float = 0.0
    """Ignition currently taken back by the knock control."""
    idle_air: float = 0.0
    """Opening of the idle air valve 0..1; only after a cold start (research.md §3.6)."""
    idle_target_rad_s: float = 0.0
    catalyst_heating: bool = False


class Ecu:
    def __init__(
        self,
        tune: Tune,
        displacement_m3: float,
        rev_limit_rad_s: float,
        rev_limit_hysteresis_rad_s: float,
        overrun_cut: OverrunCutParameters,
        warm_up: WarmUpControl,
        time_step_s: float = 1.0e-3,
    ) -> None:
        self._tune = tune
        self._warm_up = warm_up
        self._engine_temperature_k = WARM_ENGINE_TEMPERATURE_K
        self._catalyst_temperature_k = WARM_ENGINE_TEMPERATURE_K
        self._displacement_m3 = displacement_m3
        self._rev_limit_rad_s = rev_limit_rad_s
        self._rev_resume_rad_s = rev_limit_rad_s - rev_limit_hysteresis_rad_s
        self._overrun = overrun_cut
        self._rev_limit_hysteresis_rad_s = rev_limit_hysteresis_rad_s
        self._limiter_cut = False
        self._in_overrun = False
        self._launch_switch = False
        self._launch_cut = False
        self._shift_cut_request = False
        self._time_step_s = time_step_s
        self._boost_integral = 0.0
        self._previous_boost_pa = AMBIENT_PRESSURE_PA
        self._knock_retard_deg = 0.0
        self._knock_pause_s = 0.0

    @property
    def tune(self) -> Tune:
        return self._tune

    def observe_knock(self, knock_index: float) -> None:
        """Knock sensor: steps the ignition back per event, then creeps forward again (§3.3)."""
        if not self._tune.knock.control_enabled:
            self._knock_retard_deg = 0.0
            return
        self._knock_pause_s = max(0.0, self._knock_pause_s - self._time_step_s)
        if knock_index > 0.0:
            if self._knock_pause_s <= 0.0:
                self._knock_retard_deg = min(
                    KNOCK_MAX_RETARD_DEG, self._knock_retard_deg + KNOCK_RETARD_STEP_DEG
                )
                self._knock_pause_s = KNOCK_EVENT_INTERVAL_S
        else:
            self._knock_retard_deg = max(
                0.0, self._knock_retard_deg - KNOCK_RECOVERY_DEG_PER_S * self._time_step_s
            )

    def observe_temperatures(self, engine_k: float, catalyst_k: float) -> None:
        """Coolant sensor and the catalyst temperature (modelled in a real ECU)."""
        self._engine_temperature_k = engine_k
        self._catalyst_temperature_k = catalyst_k

    def restart(self, cold: bool) -> None:
        self._warm_up.restart(cold)

    def set_shift_cut_request(self, requested: bool) -> None:
        """The gearbox interrupts the torque for a shift (iteration 10)."""
        self._shift_cut_request = requested

    def set_launch_switch(self, held: bool) -> None:
        """The driver's launch button (later: clutch pedal while standing, iteration 10)."""
        self._launch_switch = held

    def update(
        self,
        speed_rad_s: float,
        manifold_pressure_pa: float,
        intake_temperature_k: float,
        throttle: float,
        boost_pressure_pa: float = AMBIENT_PRESSURE_PA,
    ) -> EcuCommand:
        self._update_rev_limiter(speed_rad_s)
        self._update_overrun(speed_rad_s, throttle)
        throttle_closed = throttle <= self._overrun.closed_throttle
        warm_up = self._warm_up
        warm_up.update(
            speed_rad_s,
            throttle_closed,
            self._engine_temperature_k,
            self._catalyst_temperature_k,
            self._time_step_s,
        )
        launch_active = self._update_launch(speed_rad_s, throttle)
        # Flat shift: keep the throttle open during an upshift, the spark cut keeps the engine
        # from flaring up while the clutch is open (research.md §3.4).
        flat_shift_active = (
            self._tune.launch.flat_shift
            and self._shift_cut_request
            and throttle > self._overrun.closed_throttle
        )
        overrun = self._tune.overrun
        lambda_target = self._tune.lambda_target.lookup(speed_rad_s, manifold_pressure_pa)
        ignition_deg = self._tune.ignition.lookup(speed_rad_s, manifold_pressure_pa)
        boost_target, duty = self._update_boost(speed_rad_s, throttle, boost_pressure_pa)
        if self._tune.iat_correction is not None:
            ignition_deg = ignition_deg + self._tune.iat_correction.lookup(
                intake_temperature_k, manifold_pressure_pa
            )
        ignition_deg = ignition_deg - self._knock_retard_deg
        overboost = boost_pressure_pa > self._tune.boost.overboost_cut_pa
        if self._limiter_cut or overboost or (self._in_overrun and overrun.fuel_cut):
            return EcuCommand(
                0.0,
                ignition_deg,
                lambda_target,
                fuel_cut=True,
                boost_target_pa=boost_target,
                wastegate_duty=duty,
                knock_retard_deg=self._knock_retard_deg,
                idle_air=warm_up.idle_air,
                idle_target_rad_s=warm_up.idle_target_rad_s,
                catalyst_heating=warm_up.catalyst_heating,
            )
        ignition_deg = ignition_deg - warm_up.ignition_retard_deg(throttle_closed)
        if self._in_overrun:
            ignition_deg = ignition_deg - overrun.retard_deg
        if launch_active:
            ignition_deg = ignition_deg - self._tune.launch.retard_deg

        # §2.2 + §2.4: the ECU's belief of the air mass, then fuel for the target lambda.
        believed_ve = self._tune.ve.lookup(speed_rad_s, manifold_pressure_pa)
        believed_air_per_cycle = (
            believed_ve
            * air_density_kg_m3(manifold_pressure_pa, intake_temperature_k)
            * self._displacement_m3
        )
        fuel_per_cycle = believed_air_per_cycle / (lambda_target * AFR_STOICH_GASOLINE)
        if self._in_overrun:
            fuel_per_cycle = fuel_per_cycle * (1.0 + overrun.enrichment)
        return EcuCommand(
            fuel_per_cycle,
            ignition_deg,
            lambda_target,
            fuel_cut=False,
            overrun_fueling=self._in_overrun,
            launch_active=launch_active,
            spark_cut=(launch_active and self._launch_cut) or flat_shift_active,
            flat_shift_active=flat_shift_active,
            boost_target_pa=boost_target,
            wastegate_duty=duty,
            knock_retard_deg=self._knock_retard_deg,
            idle_air=warm_up.idle_air,
            idle_target_rad_s=warm_up.idle_target_rad_s,
            catalyst_heating=warm_up.catalyst_heating,
        )

    def _update_boost(
        self, speed_rad_s: float, throttle: float, boost_pressure_pa: float
    ) -> tuple[float, float]:
        """Boost target and wastegate duty: open-loop table plus PID trim (research.md §3.3)."""
        targets, duties = self._tune.boost_target, self._tune.wastegate_duty
        if targets is None or duties is None:
            return AMBIENT_PRESSURE_PA, 0.0
        settings = self._tune.boost
        target = targets.lookup(speed_rad_s, throttle)
        rate = (boost_pressure_pa - self._previous_boost_pa) / self._time_step_s
        self._previous_boost_pa = boost_pressure_pa
        if target < AMBIENT_PRESSURE_PA + BOOST_ACTIVE_MARGIN_PA:
            self._boost_integral = 0.0
            return target, 0.0
        duty = duties.lookup(speed_rad_s, target)
        if settings.closed_loop:
            error = target - boost_pressure_pa
            if abs(error) < INTEGRATOR_WINDOW_PA:
                integral = self._boost_integral + settings.ki_per_pa_s * error * self._time_step_s
                self._boost_integral = min(max(integral, -INTEGRATOR_LIMIT), INTEGRATOR_LIMIT)
            else:
                self._boost_integral = 0.0
            # Derivative on the measurement: a jump of the target must not kick (§9).
            duty = (
                duty
                + settings.kp_per_pa * error
                + self._boost_integral
                - settings.kd_s_per_pa * rate
            )
        return target, min(max(duty, 0.0), 1.0)

    def _update_launch(self, speed_rad_s: float, throttle: float) -> bool:
        """Launch limiter: spark cut with the same hysteresis as the rev limiter."""
        launch = self._tune.launch
        active = launch.enabled and self._launch_switch and throttle > self._overrun.closed_throttle
        if not active or speed_rad_s < launch.launch_speed_rad_s - self._rev_limit_hysteresis_rad_s:
            self._launch_cut = False
        elif speed_rad_s > launch.launch_speed_rad_s:
            self._launch_cut = True
        return active

    def _update_rev_limiter(self, speed_rad_s: float) -> None:
        # Hysteresis: cut above the limit, resume only after dropping below limit - hysteresis.
        if speed_rad_s > self._rev_limit_rad_s:
            self._limiter_cut = True
        elif speed_rad_s < self._rev_resume_rad_s:
            self._limiter_cut = False

    def _update_overrun(self, speed_rad_s: float, throttle: float) -> None:
        # Overrun = coasting with closed throttle above enter speed; it ends below the exit
        # speed (before idle, so the engine catches itself) or when the throttle opens.
        closed = throttle <= self._overrun.closed_throttle
        if not closed or speed_rad_s < self._overrun.exit_rad_s:
            self._in_overrun = False
        elif speed_rad_s > self._overrun.enter_rad_s and not self._warm_up.catalyst_heating:
            # Cold air would cool the catalyst down again, and the raised idle is close to the
            # threshold: no overrun mode while the catalyst is heated (§3.6).
            self._in_overrun = True
