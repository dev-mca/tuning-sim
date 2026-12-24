#pragma once

// Sounds of the charging system (research.md §6.6): turbo whistle, blow-off valve,
// compressor surge and supercharger whine. All levels and frequencies come from the simulated
// charger, so a longer spool-up whistles longer and surge flutters at the rate the air path really
// oscillates.
//
// Real-time safe: no allocation, deterministic random.

#include "dsp/filters.hpp"
#include "dsp/random.hpp"

#include <cstdint>

namespace simcore::acoustic {

/// What the charger should sound like right now; levels 0..1.
struct ChargerTarget {
    double whistleFrequency_Hz = 0.0;
    float whistleLevel = 0.0F;
    float blowOffLevel = 0.0F;
    float surgeLevel = 0.0F;
    double whineFrequency_Hz = 0.0; // Roots or screw blower
    float whineLevel = 0.0F;
};

class ChargerSound {
public:
    ChargerSound(float sampleRate, std::uint32_t seed);

    void reset() noexcept;
    /// Next mono sample.
    float process(const ChargerTarget& target) noexcept;

    static constexpr double kLevelAttack_s = 0.004;
    /// Whistle and rushing air swell with the air mass behind them, not instantly.
    static constexpr double kWhistleSmoothing_s = 0.03;
    /// The noise in pipe and air box rings on after the valve has closed.
    static constexpr double kBlowOffRelease_s = 0.12;
    static constexpr double kSurgeRelease_s = 0.015;
    /// Blow-off noise band (research.md §6.6: about 1-5 kHz).
    static constexpr float kBlowOffLow_Hz = 1000.0F;
    static constexpr float kBlowOffHigh_Hz = 5000.0F;
    /// Surge is a duller flutter: the air column slams back into the intake.
    static constexpr float kSurgeLow_Hz = 250.0F;
    static constexpr float kSurgeHigh_Hz = 1800.0F;
    static constexpr float kWhistleGain = 0.0035F;
    /// Clearly audible, but below the exhaust: the engine must stay recognisable.
    static constexpr float kWhineGain = 0.009F;
    /// Overtones of the whine; amplitude 1/n^2, helical rotors deliver softly.
    static constexpr int kWhineHarmonics = 5;
    static constexpr float kWhistleNoiseGain = 0.007F;
    static constexpr float kBlowOffGain = 0.05F;
    static constexpr float kSurgeGain = 0.12F;

private:
    /// Level that rises fast and falls slowly.
    struct Envelope {
        float attack;
        float release;
        float value = 0.0F;
        float process(float target) noexcept {
            value += (target > value ? attack : release) * (target - value);
            return value;
        }
    };
    /// Noise between two cutoff frequencies (low-pass minus its slower twin).
    struct NoiseBand {
        BiquadLowpass upper;
        OnePoleLowpass lower;
        void reset() noexcept;
        float process(float noise) noexcept;
    };

    [[nodiscard]] float whineTone(double frequency_Hz) noexcept;
    [[nodiscard]] float coefficient(double time_s) const noexcept;

    float sampleRate_;
    std::uint32_t seed_;
    Random random_;
    Envelope whistle_;
    Envelope blowOff_;
    Envelope surge_;
    Envelope whine_;
    double whineFrequency_Hz_ = 0.0;
    double whinePhase_ = 0.0; // delivery pulses, 0..1
    double frequency_Hz_ = 0.0;
    double phase_ = 0.0; // revolutions of the whistle tone, 0..1
    NoiseBand whistleNoise_;
    NoiseBand blowOffNoise_;
    NoiseBand surgeNoise_;
};

} // namespace simcore::acoustic
