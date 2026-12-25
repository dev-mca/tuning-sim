"""Idle control after a cold start (docs/research.md §3.6).

The engine does not run well cold: thick oil needs more air, and the catalyst does not convert
below its light-off temperature. The ECU therefore opens an idle air valve to hold a raised idle
speed and ignites late, because late combustion sends hot gas to the catalyst. A warm engine
never sees this controller: the valve stays closed and nothing is computed.
"""

from tuning_lab.constants import AMBIENT_TEMPERATURE_K, WARM_ENGINE_TEMPERATURE_K
from tuning_lab.engine_definition import ColdStartParameters

IDLE_AIR_KP_PER_RAD_S = 0.004
"""Valve opening per rad/s of speed error."""
IDLE_AIR_KI_PER_RAD = 0.012
"""Valve opening per rad/s of speed error and second."""
IDLE_AIR_START = 0.25
"""Valve opening when the starter engages: enough air to catch the cold engine."""


def coldness(engine_temperature_k: float) -> float:
    """1 at ambient temperature, 0 for a warm engine."""
    span = WARM_ENGINE_TEMPERATURE_K - AMBIENT_TEMPERATURE_K
    return min(max((WARM_ENGINE_TEMPERATURE_K - engine_temperature_k) / span, 0.0), 1.0)


class WarmUpControl:
    def __init__(self, parameters: ColdStartParameters, idle_speed_rad_s: float) -> None:
        self._p = parameters
        self._idle_speed_rad_s = idle_speed_rad_s
        self._integral = 0.0
        self.idle_air = 0.0
        """Opening of the idle air valve, 0..1."""
        self.catalyst_heating = False
        self.idle_target_rad_s = idle_speed_rad_s

    def restart(self, cold: bool) -> None:
        """The driver starts the engine; only a cold start heats the catalyst."""
        self.catalyst_heating = cold
        self._integral = IDLE_AIR_START if cold else 0.0
        self.idle_air = self._integral

    def update(
        self,
        speed_rad_s: float,
        throttle_closed: bool,
        engine_temperature_k: float,
        catalyst_temperature_k: float,
        dt: float,
    ) -> None:
        cold = coldness(engine_temperature_k)
        if catalyst_temperature_k >= self._p.catalyst_light_off_k:
            self.catalyst_heating = False
        self.idle_target_rad_s = self._idle_speed_rad_s + self._p.idle_raise_rad_s * cold
        if self.catalyst_heating:
            self.idle_target_rad_s = self.idle_target_rad_s + self._p.heating_raise_rad_s
        if cold <= 0.0 and not self.catalyst_heating and self.idle_air <= 0.0:
            return
        if not throttle_closed:
            return  # the driver sets the speed: hold the valve
        error = self.idle_target_rad_s - speed_rad_s
        self._integral = min(max(self._integral + IDLE_AIR_KI_PER_RAD * error * dt, 0.0), 1.0)
        self.idle_air = min(max(self._integral + IDLE_AIR_KP_PER_RAD_S * error, 0.0), 1.0)

    def ignition_retard_deg(self, throttle_closed: bool) -> float:
        return self._p.heating_retard_deg if self.catalyst_heating and throttle_closed else 0.0
