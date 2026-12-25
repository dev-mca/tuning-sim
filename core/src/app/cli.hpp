#pragma once

// Command line of simcore (docs/plan.md iteration 4):
//   simcore                                  serve the WebSocket API (default)
//   simcore --engine i6_30_na --sweep 1000 7000 [--rate 300]   dyno sweep as CSV on stdout
//   simcore --sound-sweep out.wav [--ignition-offset -10] [--pulses gas-dynamics]
//                                 engine sound of a sweep as WAV
// Both sweeps take --primary-length 0.95 (another exhaust manifold, in metres).
//   simcore --sound-blips out.wav [--no-overrun-cut] [--overrun-retard 35]
//                                 [--overrun-enrichment 0.1]     throttle blips with overrun
//   simcore --sound-launch out.wav [--launch-rpm 4000] [--launch-retard 10]   2-step
//   simcore --sound-boost out.wav [--blow-off none]      spool-up and lift-off in 3rd gear
//   simcore --sound-drive out.wav [--no-flat-shift]     launch and upshifts on the rollers
// Options: --engine <id>, --shared <dir>, --port <n>, --no-audio, --version, --help.

#include "domain/ecu/ecu.hpp"
#include "domain/engine/exhaust_settings.hpp"

#include <optional>
#include <string>
#include <vector>

namespace simcore {

enum class CliMode {
    Serve,
    Sweep,
    SoundSweep,
    SoundBlips,
    SoundLaunch,
    SoundColdStart,
    SoundDrive,
    SoundBoost,
    Version,
    Help
};

/// Range of --sound-sweep: the full speed range of the reference engine.
inline constexpr double kSoundSweepFrom_rpm = 1000.0;
inline constexpr double kSoundSweepTo_rpm = 7000.0;

/// Retard of --sound-launch unless --launch-retard is given: a typical 2-step map.
inline constexpr double kDefaultSoundLaunchRetard_deg = 10.0;

struct CliOptions {
    CliMode mode = CliMode::Serve;
    std::string engineId = "i6_30_na";
    std::string sharedDir; // empty = built-in default (source tree)
    int port = 47800;
    double sweepFrom_rpm = 0.0;
    double sweepTo_rpm = 0.0;
    std::optional<double> sweepRate_rpm_s;
    bool audio = true;          // false with --no-audio (CI, tests, machines without sound)
    std::string soundSweepFile; // target of --sound-sweep
    double ignitionOffset_deg = 0.0;
    std::optional<double> primaryLength_m;       // --primary-length for --sweep and --sound-sweep
    PulseModel pulseModel = PulseModel::Classic; // --pulses for --sound-sweep
    ExhaustSystem exhaustSystem{};               // --catalyst, --front-silencer, --rear-muffler
    std::string soundBlipsFile;                  // target of --sound-blips
    bool overrunFuelCut = true;
    double overrunRetard_deg = 0.0;
    double overrunEnrichment = 0.0;
    std::string soundLaunchFile;    // target of --sound-launch
    std::string soundColdStartFile; // target of --sound-cold-start
    std::string soundDriveFile;     // target of --sound-drive
    std::string soundBoostFile;     // target of --sound-boost
    BlowOffType blowOff = BlowOffType::Atmospheric;
    bool flatShift = true; // --no-flat-shift turns it off for --sound-drive
    double launch_rpm = kDefaultLaunch_rpm;
    double launchRetard_deg = kDefaultSoundLaunchRetard_deg;
};

struct CliParseResult {
    std::optional<CliOptions> options;
    std::string error;
};

[[nodiscard]] CliParseResult parseCommandLine(const std::vector<std::string>& arguments);
[[nodiscard]] std::string usageText();

} // namespace simcore
