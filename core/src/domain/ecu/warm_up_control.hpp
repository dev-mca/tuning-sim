#pragma once

// Idle control after a cold start (docs/research.md §3.6); port of lab warm_up.py.
// Until the catalyst converts, the ECU opens an idle air valve to hold a raised idle speed and
// ignites late, because late combustion sends hot gas to the catalyst. A warm engine never sees
// this controller: the valve stays closed.

#include "domain/engine/engine_definition.hpp"

namespace simcore {

inline constexpr double kIdleAirKp_per_rad_s = 0.004; // valve opening per rad/s of speed error
inline constexpr double kIdleAirKi_per_rad = 0.012;
/// Valve opening when the starter engages: enough air to catch the cold engine.
inline constexpr double kIdleAirStart = 0.25;

/// 1 at ambient temperature, 0 for a warm engine.
[[nodiscard]] double coldness(double engineTemperature_K) noexcept;

class WarmUpControl {
public:
    WarmUpControl(const ColdStartParameters& parameters, double idleSpeed_rad_s) noexcept
        : parameters_(parameters), idleSpeed_rad_s_(idleSpeed_rad_s),
          idleTarget_rad_s_(idleSpeed_rad_s) {}

    /// The driver starts the engine; only a cold start heats the catalyst.
    void restart(bool cold) noexcept;
    void update(double speed_rad_s, bool throttleClosed, double engineTemperature_K,
                double catalystTemperature_K, double dt) noexcept;

    [[nodiscard]] double ignitionRetard_deg(bool throttleClosed) const noexcept {
        return catalystHeating_ && throttleClosed ? parameters_.heatingRetard_deg : 0.0;
    }
    [[nodiscard]] double idleAir() const noexcept { return idleAir_; } // valve opening 0..1
    [[nodiscard]] double idleTarget_rad_s() const noexcept { return idleTarget_rad_s_; }
    [[nodiscard]] bool catalystHeating() const noexcept { return catalystHeating_; }

private:
    ColdStartParameters parameters_;
    double idleSpeed_rad_s_;
    double idleTarget_rad_s_;
    double integral_ = 0.0;
    double idleAir_ = 0.0;
    bool catalystHeating_ = false;
};

} // namespace simcore
