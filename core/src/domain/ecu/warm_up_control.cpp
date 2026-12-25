#include "domain/ecu/warm_up_control.hpp"

#include "domain/common/constants.hpp"

#include <algorithm>

namespace simcore {

double coldness(double engineTemperature_K) noexcept {
    constexpr double kSpan_K =
        constants::kWarmEngineTemperature_K - constants::kAmbientTemperature_K;
    return std::min(
        std::max((constants::kWarmEngineTemperature_K - engineTemperature_K) / kSpan_K, 0.0), 1.0);
}

void WarmUpControl::restart(bool cold) noexcept {
    catalystHeating_ = cold;
    integral_ = cold ? kIdleAirStart : 0.0;
    idleAir_ = integral_;
}

void WarmUpControl::update(double speed_rad_s, bool throttleClosed, double engineTemperature_K,
                           double catalystTemperature_K, double dt) noexcept {
    const double cold = coldness(engineTemperature_K);
    if (catalystTemperature_K >= parameters_.catalystLightOff_K) {
        catalystHeating_ = false;
    }
    idleTarget_rad_s_ = idleSpeed_rad_s_ + parameters_.idleRaise_rad_s * cold;
    if (catalystHeating_) {
        idleTarget_rad_s_ = idleTarget_rad_s_ + parameters_.heatingRaise_rad_s;
    }
    if (cold <= 0.0 && !catalystHeating_ && idleAir_ <= 0.0) {
        return;
    }
    if (!throttleClosed) {
        return; // the driver sets the speed: hold the valve
    }
    const double error = idleTarget_rad_s_ - speed_rad_s;
    integral_ = std::min(std::max(integral_ + kIdleAirKi_per_rad * error * dt, 0.0), 1.0);
    idleAir_ = std::min(std::max(integral_ + kIdleAirKp_per_rad_s * error, 0.0), 1.0);
}

} // namespace simcore
