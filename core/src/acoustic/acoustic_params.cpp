#include "acoustic/acoustic_params.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace simcore::acoustic {

namespace {

constexpr double kSecondsPerMinute = 60.0;

double radSToRpm(double speed_rad_s) {
    return speed_rad_s * kSecondsPerMinute / (2.0 * std::numbers::pi);
}

float level(double value, double full) {
    return static_cast<float>(std::clamp(value / full, 0.0, 1.0));
}

/// research.md §6.6: whistle grows with pressure and flow, blow-off and surge with their flows.
ChargerTarget chargerTargetFor(const AcousticParams& params) {
    ChargerTarget target;
    target.whineFrequency_Hz = params.blowerPulse_Hz;
    target.whineLevel = level(params.blowerPressureRatio - 1.0, kFullWhinePressureRise);
    // The same wheel whistles in a turbo and in a centrifugal supercharger.
    if (params.compressorSpeed_rad_s <= 0.0) {
        return target;
    }
    target.whistleFrequency_Hz =
        kWhistleTonesPerRevolution * params.compressorSpeed_rad_s / (2.0 * std::numbers::pi);
    target.whistleLevel =
        std::sqrt(level(params.compressorPressureRatio - 1.0, kFullWhistlePressureRise) *
                  level(params.compressorFlow_kg_s, kFullWhistleFlow_kg_s));
    const float jet = level(params.blowOffFlow_kg_s, kFullBlowOffFlow_kg_s);
    target.blowOffLevel =
        jet * jet *
        (params.blowOffToAtmosphere ? 1.0F : static_cast<float>(kRecirculatedBlowOffLevel));
    target.surgeLevel = level(-params.compressorFlow_kg_s, kFullSurgeFlow_kg_s);
    return target;
}

} // namespace

SoundTarget soundTargetFor(const AcousticParams& params) noexcept {
    SoundTarget target;
    target.speed_rpm = std::max(0.0, radSToRpm(params.speed_rad_s));
    target.afterburnRate = static_cast<float>(std::clamp(params.afterburnRate, 0.0, 1.0));
    target.afterburnStrength = static_cast<float>(std::clamp(params.afterburnStrength, 0.0, 1.0));
    target.charger = chargerTargetFor(params);
    target.primaryScale = params.primaryScale;
    target.gasDynamicPulses = params.gasDynamicPulses;
    target.silencers = params.silencers;
    target.exhaustLevel = static_cast<float>(params.exhaustLevel);
    target.exhaustTone = static_cast<float>(params.exhaustTone);
    target.exhaustPresence = static_cast<float>(params.exhaustPresence);
    // Without combustion there is no blow-down, only the piston pushes gas out: that is what
    // the shapes look like at the lowest load.
    target.pulseLoad = params.fuelCut ? 0.0F : static_cast<float>(params.manifoldPressureRatio);
    const float tone = params.turbo ? kTurbineBrightness : 1.0F;
    if (params.fuelCut || !std::isfinite(params.lambda)) {
        target.load = 0.0F; // PulseSource keeps a minimum amplitude for the pumping pulses
        target.brightness = kFuelCutBrightness * tone;
        return target;
    }
    const double retard = std::max(0.0, params.ignitionRetard_deg);
    const bool charged = params.turbo || params.supercharged;
    const double amplitude = params.turbo          ? kTurbineAmplitude
                             : params.supercharged ? kSuperchargedAmplitude
                                                   : 1.0;
    const double charge =
        amplitude * std::clamp(params.chargeRatio, 0.0, charged ? kMaxChargeRatio : 1.0);
    // research.md §2.7/§6.2: later combustion -> more pressure left at EVO, slower burn.
    target.load = static_cast<float>(charge * (1.0 + kRetardAmplitudeGain_per_deg * retard));
    const double dullingRetard = charged ? kTurboRetardShare * retard : retard;
    target.brightness = static_cast<float>(std::exp(-dullingRetard / kRetardDullness_deg)) * tone;
    const double leanness = std::max(0.0, params.lambda - kLeanRoughnessThreshold);
    target.cycleVariation = std::min(PulseSource::kDefaultAmplitudeVariation +
                                         static_cast<float>(kLeanRoughnessGain * leanness),
                                     kMaxCycleVariation);
    return target;
}

} // namespace simcore::acoustic
