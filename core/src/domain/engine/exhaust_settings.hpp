#pragma once

// The exhaust hardware the user can change (docs/research.md §7.6a, ADR 0018).

#include <optional>
#include <string>
#include <string_view>

namespace simcore {

/// Where the shape of the exhaust pulses in the sound comes from.
enum class PulseModel {
    Classic,     // synthetic blow-down pulse (research.md §6.2)
    GasDynamics, // valve mass flow computed by the 0D cylinder model (research.md §7.5)
};

enum class CatalystType { Stock, Sport, None };

enum class RearMufflerType {
    Chamber,    // expansion chambers: quiet, more back pressure
    Absorption, // perforated pipe wrapped in wool: the reference
    Straight,   // no silencer, just pipe
};

/// The parts behind the header (research.md §2.8a, §6.4a). The defaults are the reference the
/// engine JSONs and the sound are calibrated to.
struct ExhaustSystem {
    CatalystType catalyst = CatalystType::Stock;
    bool frontSilencer = false;
    RearMufflerType rearMuffler = RearMufflerType::Absorption;

    /// Back pressure relative to the reference system. Pressure drops in series add up.
    [[nodiscard]] double restriction() const noexcept;
};

inline constexpr ExhaustSystem kOpenExhaust{CatalystType::None, false, RearMufflerType::Straight};

struct ExhaustSettings {
    double primaryLength_m = 0.0; // mean over the cylinders
    PulseModel pulseModel = PulseModel::Classic;
    ExhaustSystem system{};
};

/// Same range as the generated headerGain tables.
inline constexpr double kMinPrimaryLength_m = 0.25;
inline constexpr double kMaxPrimaryLength_m = 1.25;

/// Names used by the protocol and the command line; nullopt for an unknown name.
[[nodiscard]] std::string_view catalystName(CatalystType catalyst) noexcept;
[[nodiscard]] std::string_view rearMufflerName(RearMufflerType muffler) noexcept;
[[nodiscard]] std::optional<CatalystType> catalystFromName(std::string_view name) noexcept;
[[nodiscard]] std::optional<RearMufflerType> rearMufflerFromName(std::string_view name) noexcept;

/// Error text, empty if the settings are valid.
[[nodiscard]] std::string validateExhaustSettings(const ExhaustSettings& settings);

} // namespace simcore
