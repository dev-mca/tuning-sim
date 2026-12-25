"""Flow resistance of the exhaust system behind the header (research.md §2.8a, ADR 0021)."""

from dataclasses import dataclass
from enum import Enum


class Catalyst(Enum):
    STOCK = "stock"
    SPORT = "sport"
    NONE = "none"


class RearMuffler(Enum):
    CHAMBER = "chamber"
    ABSORPTION = "absorption"
    STRAIGHT = "straight"


PIPE_SHARE = 0.25
"""Share of the stock back pressure caused by the bare pipes; assumption, like all below."""

CATALYST_SHARE = {Catalyst.STOCK: 0.5, Catalyst.SPORT: 0.25, Catalyst.NONE: 0.0}
FRONT_SILENCER_SHARE = 0.125
REAR_MUFFLER_SHARE = {
    RearMuffler.CHAMBER: 0.5,
    RearMuffler.ABSORPTION: 0.25,
    RearMuffler.STRAIGHT: 0.0,
}


@dataclass(frozen=True)
class ExhaustSystem:
    """The fitted parts; the defaults are the reference the engine JSONs are calibrated to."""

    catalyst: Catalyst = Catalyst.STOCK
    front_silencer: bool = False
    rear_muffler: RearMuffler = RearMuffler.ABSORPTION

    def restriction(self) -> float:
        """Back pressure relative to the reference system. Pressure drops in series add up."""
        return (
            PIPE_SHARE
            + CATALYST_SHARE[self.catalyst]
            + (FRONT_SILENCER_SHARE if self.front_silencer else 0.0)
            + REAR_MUFFLER_SHARE[self.rear_muffler]
        )


OPEN_EXHAUST = ExhaustSystem(Catalyst.NONE, front_silencer=False, rear_muffler=RearMuffler.STRAIGHT)
