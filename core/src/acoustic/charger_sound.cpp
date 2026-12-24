#include "acoustic/charger_sound.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace simcore::acoustic {

namespace {

constexpr std::uint32_t kSeedOffset = 0x7B0057EDU;
constexpr double kHighestPartialShare = 0.4; // of the sample rate, safely below Nyquist
constexpr float kSilence = 1.0e-5F;
constexpr float kWhistleNoiseLow_Hz = 2000.0F;
constexpr float kWhistleNoiseHigh_Hz = 7000.0F;
// A slightly mistuned second partial makes the tone breathe instead of beeping.
constexpr double kSecondPartialRatio = 1.503;
constexpr float kSecondPartialLevel = 0.35F;

} // namespace

void ChargerSound::NoiseBand::reset() noexcept {
    upper.reset();
    lower.reset();
}

float ChargerSound::NoiseBand::process(float noise) noexcept {
    const float limited = upper.process(noise);
    return limited - lower.process(limited);
}

ChargerSound::ChargerSound(float sampleRate, std::uint32_t seed)
    : sampleRate_(sampleRate), seed_(seed ^ kSeedOffset), random_(seed_),
      whistle_{coefficient(kWhistleSmoothing_s), coefficient(kWhistleSmoothing_s)},
      blowOff_{coefficient(kLevelAttack_s), coefficient(kBlowOffRelease_s)},
      surge_{coefficient(kLevelAttack_s), coefficient(kSurgeRelease_s)},
      whine_{coefficient(kWhistleSmoothing_s), coefficient(kWhistleSmoothing_s)} {
    whistleNoise_.upper.setCutoff(kWhistleNoiseHigh_Hz, sampleRate);
    whistleNoise_.lower.setCutoff(kWhistleNoiseLow_Hz, sampleRate);
    blowOffNoise_.upper.setCutoff(kBlowOffHigh_Hz, sampleRate);
    blowOffNoise_.lower.setCutoff(kBlowOffLow_Hz, sampleRate);
    surgeNoise_.upper.setCutoff(kSurgeHigh_Hz, sampleRate);
    surgeNoise_.lower.setCutoff(kSurgeLow_Hz, sampleRate);
}

float ChargerSound::coefficient(double time_s) const noexcept {
    return static_cast<float>(1.0 - std::exp(-1.0 / (time_s * static_cast<double>(sampleRate_))));
}

void ChargerSound::reset() noexcept {
    random_ = Random(seed_);
    whistle_.value = blowOff_.value = surge_.value = whine_.value = 0.0F;
    frequency_Hz_ = 0.0;
    phase_ = 0.0;
    whineFrequency_Hz_ = 0.0;
    whinePhase_ = 0.0;
    whistleNoise_.reset();
    blowOffNoise_.reset();
    surgeNoise_.reset();
}

float ChargerSound::whineTone(double frequency_Hz) noexcept {
    // Additive synthesis: only harmonics below the band limit, so nothing aliases (§6.6).
    const double sampleRate = static_cast<double>(sampleRate_);
    whinePhase_ += frequency_Hz / sampleRate;
    whinePhase_ -= std::floor(whinePhase_);
    double tone = 0.0;
    for (int harmonic = 1; harmonic <= kWhineHarmonics; ++harmonic) {
        if (harmonic * frequency_Hz > kHighestPartialShare * sampleRate) {
            break;
        }
        tone += std::sin(2.0 * std::numbers::pi * harmonic * whinePhase_) / (harmonic * harmonic);
    }
    return static_cast<float>(tone);
}

float ChargerSound::process(const ChargerTarget& target) noexcept {
    const float whistle = whistle_.process(target.whistleLevel);
    const float blowOff = blowOff_.process(target.blowOffLevel);
    const float surge = surge_.process(target.surgeLevel);
    frequency_Hz_ +=
        static_cast<double>(whistle_.attack) * (target.whistleFrequency_Hz - frequency_Hz_);
    const float whine = whine_.process(target.whineLevel);
    whineFrequency_Hz_ +=
        static_cast<double>(whine_.attack) * (target.whineFrequency_Hz - whineFrequency_Hz_);
    if (std::max({whistle, blowOff, surge, whine}) < kSilence) {
        return 0.0F; // no charger, or idling: costs nothing
    }
    // The phase runs over 1000 turns so that the inharmonic partial has no jump every turn.
    constexpr double kPhaseWrap = 1000.0;
    phase_ += frequency_Hz_ / static_cast<double>(sampleRate_);
    if (phase_ >= kPhaseWrap) {
        phase_ -= kPhaseWrap;
    }
    const double angle = 2.0 * std::numbers::pi * phase_;
    const float tone =
        static_cast<float>(std::sin(angle)) +
        kSecondPartialLevel * static_cast<float>(std::sin(kSecondPartialRatio * angle));
    const float noise = random_.uniform();
    return whistle * (kWhistleGain * tone + kWhistleNoiseGain * whistleNoise_.process(noise)) +
           kBlowOffGain * blowOff * blowOffNoise_.process(noise) +
           kSurgeGain * surge * surgeNoise_.process(noise) +
           (whine > kSilence ? kWhineGain * whine * whineTone(whineFrequency_Hz_) : 0.0F);
}

} // namespace simcore::acoustic
