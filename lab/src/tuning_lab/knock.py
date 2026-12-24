"""Knock limit for the mean-value model (docs/research.md §4.3).

K = (theta_ign - theta_KL) / theta_scale; K > 0 means knock. The knock limit theta_KL is given
relative to MBT, falls with manifold pressure, intake temperature and lean mixtures, and rises
with the octane number.
"""

from bisect import bisect_right
from collections.abc import Sequence
from dataclasses import dataclass

from tuning_lab import units

REFERENCE_PRESSURE_PA = 1.0e5
REFERENCE_TEMPERATURE_K = 298.15
MAX_KNOCK_TORQUE_LOSS = 0.5
MAX_LEAN_LAMBDA = 1.1
"""Leaner than this burns cooler again and does not move the limit any further."""
KNOCK_LAG_S = 0.03
MAX_TRACKED_MARGIN_DEG = 5.0
"""Distance to the limit is tracked only this far, so knock is noticed quickly."""
NO_COMBUSTION_EXCESS_DEG = -90.0
"""Excess reported when nothing burns: certainly no knock."""


@dataclass(frozen=True)
class KnockParameters:
    limit_speed_rad_s: tuple[float, ...]
    limit_offset_deg: tuple[float, ...]
    """theta_KL - theta_MBT at 100 kPa, 25 degC, reference octane and reference lambda."""
    pressure_slope_deg_per_kpa: float
    temperature_slope_deg_per_k: float
    octane_slope_deg_per_ron: float
    lambda_slope_deg: float
    reference_octane_ron: float
    reference_lambda: float
    scale_deg: float
    torque_loss_per_index: float
    """Relative loss of indicated torque per unit of the knock index (heat to the walls)."""


def interpolate(x: float, xs: Sequence[float], ys: Sequence[float]) -> float:
    """Clamped linear interpolation; same arithmetic as Table1D in C++ (golden files)."""
    if x <= xs[0]:
        return ys[0]
    if x >= xs[-1]:
        return ys[-1]
    index = bisect_right(xs, x) - 1
    t = (x - xs[index]) / (xs[index + 1] - xs[index])
    return (1.0 - t) * ys[index] + t * ys[index + 1]


def knock_limit_deg(
    speed_rad_s: float,
    manifold_pressure_pa: float,
    intake_temperature_k: float,
    lambda_actual: float,
    ignition_mbt_deg: float,
    octane_ron: float,
    knock: KnockParameters,
) -> float:
    """theta_KL(N, p_m, T_m, lambda, ON) in deg BTDC (research.md §4.3)."""
    offset = interpolate(speed_rad_s, knock.limit_speed_rad_s, knock.limit_offset_deg)
    pressure_kpa = units.pa_to_kpa(manifold_pressure_pa - REFERENCE_PRESSURE_PA)
    temperature = intake_temperature_k - REFERENCE_TEMPERATURE_K
    return (
        ignition_mbt_deg
        + offset
        - knock.pressure_slope_deg_per_kpa * pressure_kpa
        - knock.temperature_slope_deg_per_k * temperature
        + knock.octane_slope_deg_per_ron * (octane_ron - knock.reference_octane_ron)
        - knock.lambda_slope_deg * (min(lambda_actual, MAX_LEAN_LAMBDA) - knock.reference_lambda)
    )


class KnockDetector:
    """Turns the excess over the knock limit into the knock index K >= 0 (research.md §4.3).

    Knock needs a whole cycle at bad conditions. While the throttle opens, ignition (looked up at
    the old manifold pressure) and cylinder charge do not match for a few milliseconds; the
    first-order lag keeps such single steps from counting as knock.
    """

    def __init__(self, knock: KnockParameters) -> None:
        self._knock = knock
        self._excess_deg = -MAX_TRACKED_MARGIN_DEG

    @property
    def index(self) -> float:
        return max(self._excess_deg / self._knock.scale_deg, 0.0)

    def update(self, excess_deg: float, dt: float) -> None:
        clamped = max(excess_deg, -MAX_TRACKED_MARGIN_DEG)
        self._excess_deg += dt * (clamped - self._excess_deg) / KNOCK_LAG_S


def knock_torque_factor(index: float, knock: KnockParameters) -> float:
    """Knocking combustion loses heat to the walls, so it also costs torque."""
    return 1.0 - min(knock.torque_loss_per_index * index, MAX_KNOCK_TORQUE_LOSS)
