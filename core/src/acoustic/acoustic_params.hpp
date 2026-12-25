#pragma once

// What the simulation hands to the sound (plan.md §2.2: AcousticParams). Written by the
// simulation thread at 1 kHz, read by the audio thread. Plain values in SI units, no
// dependency on the simulation code, so the acoustic library stays independent.

#include "acoustic/engine_sound.hpp"

namespace simcore::acoustic {

struct AcousticParams {
    double speed_rad_s = 0.0;
    /// Air mass per cycle relative to a full cylinder at ambient conditions (VE = 1).
    /// About 0.3 at idle and 0.9-1.0 at wide-open throttle for the NA reference engine.
    double chargeRatio = 0.0;
    /// How much later than MBT the ECU ignites, deg crank angle (>= 0; early ignition is 0).
    double ignitionRetard_deg = 0.0;
    /// Measured lambda; +infinity without fuel.
    double lambda = 1.0;
    /// True while the ECU cuts fuel (rev limiter or overrun): no combustion, only pumping.
    bool fuelCut = false;
    /// Probability per exhaust event that unburnt mixture bangs in the exhaust (0..1).
    double afterburnRate = 0.0;
    double afterburnStrength = 0.0; // 0..1, see SoundTarget

    // Charging system (research.md §6.6); all zero on a naturally aspirated engine.
    bool turbo = false;                 // the turbine damps the exhaust pulses
    double compressorSpeed_rad_s = 0.0; // turbo or centrifugal supercharger
    double compressorPressureRatio = 1.0;
    double compressorFlow_kg_s = 0.0; // negative during surge
    double blowOffFlow_kg_s = 0.0;
    bool supercharged = false; // boost without a turbine: the exhaust stays loud
    /// Delivery pulses of a Roots or screw blower per second (2 lobes per rotor and turn).
    double blowerPulse_Hz = 0.0;
    double blowerPressureRatio = 1.0;
    bool blowOffToAtmosphere = false; // false: recirculated into the intake, much quieter

    // Exhaust hardware (research.md §7.5, §7.6a).
    double primaryScale = 1.0;          // length of the primaries / stock length
    bool gasDynamicPulses = false;      // pulse shapes of the 0D cylinder model
    double manifoldPressureRatio = 1.0; // manifold / ambient pressure
    SilencerAreas silencers{};
    double exhaustLevel = 1.0; // openness of the system, see SoundTarget
    double exhaustTone = 1.0;
    double exhaustPresence = 0.0;
};

/// Maps the engine's operating point to the sound (research.md §6.2 step 3):
/// - amplitude follows the cylinder charge (pressure at exhaust valve opening),
/// - retarded ignition leaves more pressure at EVO (slightly louder) but burns slower and
///   later, which removes the sharp onset: the tone gets duller,
/// - lean mixtures burn less evenly: more cycle-to-cycle variation (rougher),
/// - fuel cut: no combustion, only weak pumping pulses with a dull tone.
[[nodiscard]] SoundTarget soundTargetFor(const AcousticParams& params) noexcept;

/// The turbine takes energy out of the exhaust pulses and smooths them (research.md §6.6).
inline constexpr double kTurbineAmplitude = 0.65;
inline constexpr float kTurbineBrightness = 0.85F;
/// Knock-limited turbo engines ignite 10-15 deg after MBT even when well tuned; their dense
/// charge burns fast, so only this share of the retard dulls the tone.
inline constexpr double kTurboRetardShare = 0.35;
/// Supercharged engines keep their full exhaust note; a little less than the charge asks for,
/// so that the mix stays below the limiter.
inline constexpr double kSuperchargedAmplitude = 0.75;
/// Pressure rise that gives the full whine (research.md §6.6).
inline constexpr double kFullWhinePressureRise = 0.7;
/// Highest charge that still makes the exhaust louder (about 1 bar of boost).
inline constexpr double kMaxChargeRatio = 2.0;
/// Whistle tone per shaft revolution. The real blade-pass tone (6 per turn) lies mostly above
/// hearing; this artistic scaling puts the spool-up between about 1 and 6 kHz (§6.6).
inline constexpr double kWhistleTonesPerRevolution = 2.4;
/// Pressure rise x flow that gives the full whistle level.
inline constexpr double kFullWhistlePressureRise = 1.0;
inline constexpr double kFullWhistleFlow_kg_s = 0.15;
/// Jet noise rises steeply with the flow, so the level goes with its square: a short, loud
/// burst, although air keeps leaking until the compressor has slowed down.
inline constexpr double kFullBlowOffFlow_kg_s = 0.16;
inline constexpr double kRecirculatedBlowOffLevel = 0.2;
inline constexpr double kFullSurgeFlow_kg_s = 0.10;

/// Extra pulse amplitude per degree of retard (hotter, higher-pressure exhaust at EVO).
inline constexpr double kRetardAmplitudeGain_per_deg = 0.01;
/// Retard at which the brightness has fallen to 1/e (about 37 %).
inline constexpr double kRetardDullness_deg = 15.0;
/// Above this lambda the combustion becomes noticeably uneven.
inline constexpr double kLeanRoughnessThreshold = 1.05;
/// Extra cycle variation per unit lambda above the threshold, and its upper limit.
inline constexpr double kLeanRoughnessGain = 1.0;
inline constexpr float kMaxCycleVariation = 0.3F;
/// Tone of the bare pumping pulses during fuel cut.
inline constexpr float kFuelCutBrightness = 0.6F;

} // namespace simcore::acoustic
