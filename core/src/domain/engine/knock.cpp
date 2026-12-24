#include "domain/engine/knock.hpp"

#include "domain/common/units.hpp"

#include <algorithm>

namespace simcore {

namespace knock {

double limit_deg(const Conditions& conditions, const KnockParameters& parameters) noexcept {
    const double offset = parameters.limitOffset_deg.lookup(conditions.speed_rad_s);
    const double pressure_kPa =
        units::paToKpa(conditions.manifoldPressure_Pa - kReferencePressure_Pa);
    const double temperature = conditions.intakeTemperature_K - kReferenceTemperature_K;
    return conditions.ignitionMbt_deg + offset -
           parameters.pressureSlope_deg_per_kPa * pressure_kPa -
           parameters.temperatureSlope_deg_per_K * temperature +
           parameters.octaneSlope_deg_per_RON *
               (conditions.octane_RON - parameters.referenceOctane_RON) -
           parameters.lambdaSlope_deg *
               (std::min(conditions.lambda, kMaxLeanLambda) - parameters.referenceLambda);
}

double torqueFactor(double index, const KnockParameters& parameters) noexcept {
    return 1.0 - std::min(parameters.torqueLossPerIndex * index, kMaxTorqueLoss);
}

} // namespace knock

double KnockDetector::index() const noexcept {
    return std::max(excess_deg_ / scale_deg_, 0.0);
}

void KnockDetector::update(double excess_deg, double dt) noexcept {
    const double clamped = std::max(excess_deg, -knock::kMaxTrackedMargin_deg);
    excess_deg_ += dt * (clamped - excess_deg_) / knock::kLag_s;
}

} // namespace simcore
