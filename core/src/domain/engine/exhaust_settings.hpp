#pragma once

// The exhaust hardware the user can change (docs/research.md §7.6a, ADR 0018).

#include <string>

namespace simcore {

/// Where the shape of the exhaust pulses in the sound comes from.
enum class PulseModel {
    Classic,     // synthetic blow-down pulse (research.md §6.2)
    GasDynamics, // valve mass flow computed by the 0D cylinder model (research.md §7.5)
};

struct ExhaustSettings {
    double primaryLength_m = 0.0; // mean over the cylinders
    PulseModel pulseModel = PulseModel::Classic;
};

/// Same range as the generated headerGain tables.
inline constexpr double kMinPrimaryLength_m = 0.25;
inline constexpr double kMaxPrimaryLength_m = 1.25;

/// Error text, empty if the settings are valid.
[[nodiscard]] std::string validateExhaustSettings(const ExhaustSettings& settings);

} // namespace simcore
