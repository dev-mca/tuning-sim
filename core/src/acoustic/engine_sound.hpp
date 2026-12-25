#pragma once

#include "acoustic/afterburn.hpp"
#include "acoustic/charger_sound.hpp"
#include "acoustic/exhaust_network.hpp"
#include "acoustic/layout.hpp"
#include "acoustic/pulse_source.hpp"
#include "dsp/filters.hpp"
#include "dsp/fir_filter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace simcore::acoustic {

/// What the sound should do right now. EngineSound moves towards it smoothly.
struct SoundTarget {
    double speed_rpm = 0.0;
    /// Pulse amplitude: 1 = full load at best ignition, 0 = only pumping (no combustion).
    float load = 0.0F;
    /// Factor on the tone cutoff: 1 = normal, smaller = duller (e.g. retarded ignition).
    float brightness = 1.0F;
    /// Cycle-to-cycle amplitude variation (standard deviation), see PulseSource.
    float cycleVariation = PulseSource::kDefaultAmplitudeVariation;
    /// Probability (0..1) that an exhaust valve opening is followed by an afterburn bang.
    float afterburnRate = 0.0F;
    float afterburnStrength = 0.0F; // 0 = mostly crackles, 1 = only big bangs
    ChargerTarget charger{};        // silent without a charger
    /// Length of the exhaust primaries relative to the layout.
    double primaryScale = 1.0;
    /// Pulse shapes from the 0D cylinder model instead of the synthetic pulse.
    bool gasDynamicPulses = false;
    /// Manifold / ambient pressure: selects the gas-dynamic pulse shape.
    float pulseLoad = 1.0F;
    SilencerAreas silencers{};
    /// Openness of the exhaust system relative to the reference: level and tone cutoff.
    float exhaustLevel = 1.0F;
    float exhaustTone = 1.0F;
    /// Extra gain above kPresenceCutoffHz: wool and honeycomb swallow mainly these
    /// frequencies, so they come back when the parts are missing. 0 = reference.
    float exhaustPresence = 0.0F;
};

/// Complete exhaust sound of one engine layout (research.md §6.2-6.4, §6.8).
///
/// pulses -> waveguide exhaust -> muffler (FIR convolution with a short synthetic impulse
/// response) -> load-dependent low-pass -> DC blocker -> gain -> soft clipper.
/// Engine speed and load are smoothed per sample, so parameter changes never click.
class EngineSound {
public:
    EngineSound(const LayoutSpec& layout, float sampleRate, std::uint32_t seed);

    /// Clears all filter and pipe state and sets the smoothed parameters directly.
    void reset(double speed_rpm, float load) noexcept;

    /// Renders interleaved stereo frames (L, R, L, R, ...) towards the target.
    void render(std::span<float> interleavedStereo, const SoundTarget& target) noexcept;

    /// Shortcut with normal brightness and variation (used by the sound spike).
    void render(std::span<float> interleavedStereo, double targetSpeed_rpm,
                float targetLoad) noexcept {
        render(interleavedStereo, SoundTarget{targetSpeed_rpm, targetLoad});
    }

    [[nodiscard]] double currentSpeedRpm() const noexcept { return speed_.value(); }
    [[nodiscard]] float currentLoad() const noexcept { return static_cast<float>(load_.value()); }
    [[nodiscard]] std::size_t cylinderCount() const noexcept { return sources_.size(); }

    static constexpr double kMaxSpeedChange_rpm_s = 6000.0; // crank inertia (free revving)
    static constexpr double kSpeedSmoothing_s = 0.02;
    // Short: each pulse latches its amplitude at EVO, so load jumps cannot click, and the
    // few firings between limiter cuts must reach full strength (the "brap").
    static constexpr double kLoadSmoothing_s = 0.002;
    static constexpr double kBrightnessSmoothing_s = 0.05;
    /// Slow enough that the changing pipe length only bends the resonance for a moment.
    static constexpr double kPrimaryScaleSmoothing_s = 0.1;
    static constexpr float kPresenceCutoffHz = 500.0F;
    static constexpr double kSystemSmoothing_s = 0.1; // fitting other silencers
    /// Upper load limit: retarded ignition can raise the exhaust pulse above full load.
    static constexpr float kMaxLoad = 1.3F;
    /// The tone filter never goes below this, even when very dull.
    static constexpr float kMinToneCutoffHz = 400.0F;
    /// Level of afterburn bangs relative to the exhaust pulses (before kOutputGain): a big
    /// bang lands near full scale, small crackles clearly above the coasting engine.
    static constexpr float kBangGain = 0.03F;
    // Calibrated: full load at high speed gives about -16 dBFS RMS, peaks below 0.8.
    static constexpr float kOutputGain = 12.0F;

private:
    struct Channel {
        Channel(const std::vector<float>& mufflerResponse, float sampleRate);
        FirFilter muffler;
        OnePoleLowpass belowPresence;
        BiquadLowpass tone;
        DcBlocker dcBlocker;
    };

    void updateTone() noexcept;
    void jumpToHardware(const SoundTarget& target) noexcept;

    float sampleRate_;
    PulseSource pulses_;
    AfterburnSource afterburn_;
    ChargerSound charger_;
    ExhaustNetwork exhaust_;
    std::vector<float> sources_; // one value per cylinder, reused every sample
    SlewSmoother speed_;
    SlewSmoother load_;
    SlewSmoother brightness_;
    SlewSmoother primaryScale_;
    SlewSmoother frontSilencer_;
    SlewSmoother rearMuffler_;
    SlewSmoother exhaustLevel_;
    SlewSmoother exhaustTone_;
    SlewSmoother exhaustPresence_;
    bool jumpToHardware_ = true; // the first exhaust hardware after a reset applies at once
    std::array<Channel, 2> channels_;
    std::size_t samplesUntilToneUpdate_ = 0;
};

/// Short synthetic muffler impulse response: direct sound plus a decaying, filtered noise
/// tail (research.md §6.4: "zuerst synthetisch"). Deterministic for a given seed.
[[nodiscard]] std::vector<float> makeMufflerResponse(float sampleRate, std::uint32_t seed);

} // namespace simcore::acoustic
