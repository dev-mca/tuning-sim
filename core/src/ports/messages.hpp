#pragma once

// Messages between the outside world (network adapter) and the simulation service.
// Plain C++ types in SI units: the JSON protocol lives in adapters/protocol (docs/interface.md).

#include "domain/dyno/dyno.hpp"
#include "domain/dyno/roller.hpp"
#include "domain/ecu/ecu.hpp"
#include "domain/ecu/table.hpp"
#include "domain/engine/exhaust_settings.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace simcore {

// --- commands (client -> simulation) ---

struct SetPedal {
    double value; // 0..1
};
struct StartSweep {
    SweepParameters parameters;
};
struct StopSweep {};
struct GetTable {
    std::string tableId;
};
struct CellEdit {
    std::size_t x;
    std::size_t y;
    double value; // SI, already converted from the table's display unit
};
struct SetTableCells {
    std::string tableId;
    std::vector<CellEdit> cells;
};

struct SetAudio {
    double volume; // 0..1
    bool muted;
};

struct GetOverrunSettings {};
struct SetOverrunSettings {
    OverrunSettings settings; // SI: enrichment as fraction
};

struct GetLaunchSettings {};
struct SetLaunchSettings {
    LaunchSettings settings; // SI: launch speed in rad/s
};
/// The driver's launch button (2-step, research.md §3.4); like the pedal a live input.
struct SetLaunchSwitch {
    bool held;
};

/// Sequential shift to `gear` (0 = neutral) with the automatic clutch (research.md §8.3).
struct Shift {
    int gear;
};
/// The clutch pedal (true = pressed = clutch open).
struct SetClutch {
    bool pressed;
};
/// The brake pedal 0..1 (a live input like the pedal).
struct SetBrake {
    double value;
};
/// Roller dyno run in one gear (research.md §8.4); stopSweep ends it early.
struct StartRollerRun {
    RollerParameters parameters;
};

struct GetBoostSettings {};
struct SetBoostSettings {
    BoostSettings settings; // SI: gains per pascal
};
struct GetKnockSettings {};
struct SetKnockSettings {
    KnockSettings settings;
};
struct GetSuperchargerSettings {};
/// Fits another pulley: input shaft speed of the supercharger / crank speed.
struct SetSuperchargerSettings {
    double beltRatio;
};
struct GetExhaustSettings {};
/// Fits another exhaust manifold and selects the pulse model of the sound.
struct SetExhaustSettings {
    ExhaustSettings settings;
};
/// The starter: cold = everything at ambient temperature (research.md §3.6), otherwise the engine
/// is at running temperature at once. The gearbox goes to neutral.
struct StartEngine {
    bool cold;
};
/// Replaces the running engine; answered once the new one runs, followed by a new `hello`.
struct LoadEngine {
    std::string engineId;
};

using Command =
    std::variant<SetPedal, StartSweep, StopSweep, GetTable, SetTableCells, SetAudio,
                 GetOverrunSettings, SetOverrunSettings, GetLaunchSettings, SetLaunchSettings,
                 SetLaunchSwitch, Shift, SetClutch, StartRollerRun, SetBrake, GetBoostSettings,
                 SetBoostSettings, GetKnockSettings, SetKnockSettings, LoadEngine,
                 GetSuperchargerSettings, SetSuperchargerSettings, GetExhaustSettings,
                 SetExhaustSettings, StartEngine>;

struct IncomingCommand {
    std::string clientId;
    std::string requestId; // empty if the client sent none
    Command command;
};

// --- replies and events (simulation -> client) ---

struct Ack {};
struct ErrorReply {
    std::string message;
};
struct TableData {
    std::string tableId;
    Table2D table; // SI
};
struct DynoProgress {
    double progress; // 0..1
    double setpoint_rpm;
};
struct DynoResult {
    std::vector<SweepSample> samples;
};

struct OverrunSettingsData {
    OverrunSettings settings;
};

/// Result of a roller run; sent as `dynoResult` with kind "roller".
struct RollerResult {
    int gear;
    double overallRatio; // to turn the wheel torque into an engine-equivalent torque
    std::vector<RollerSample> samples;
};

struct LaunchSettingsData {
    LaunchSettings settings;
};

struct BoostSettingsData {
    BoostSettings settings;
};
struct KnockSettingsData {
    KnockSettings settings;
};
struct SuperchargerSettingsData {
    double beltRatio;
};
struct ExhaustSettingsData {
    ExhaustSettings settings;
    double stockPrimaryLength_m;
    bool affectsTorque; // false with a turbo: the turbine damps the waves, only the sound changes
};
/// Another engine runs now; sent to all clients as `hello`.
struct EngineChanged {};

using OutgoingPayload =
    std::variant<Ack, ErrorReply, TableData, DynoProgress, DynoResult, OverrunSettingsData,
                 LaunchSettingsData, RollerResult, BoostSettingsData, KnockSettingsData,
                 EngineChanged, SuperchargerSettingsData, ExhaustSettingsData>;

struct OutgoingMessage {
    std::string clientId; // empty = broadcast to all clients
    std::string requestId;
    OutgoingPayload payload;
};

// --- state (simulation -> clients, sent at 60 Hz) ---

enum class DynoMode { Free, Sweep, Roller };

struct StateSnapshot {
    double time_s = 0.0;
    double speed_rad_s = 0.0;
    double pedal = 0.0;
    double manifoldPressure_Pa = 0.0;
    double lambdaActual = 0.0; // +infinity during fuel cut
    double lambdaTarget = 0.0;
    double ignition_deg = 0.0;
    double brakeTorque_Nm = 0.0;
    double power_W = 0.0;
    double airMassFlow_kg_s = 0.0;
    double fuelMassFlow_kg_s = 0.0;
    double exhaustTemperature_K = 0.0;
    DynoMode dynoMode = DynoMode::Free;
    double sweepProgress = 0.0;
    bool fuelCut = false;
    bool overrunFueling = false; // fuelling in overrun with the cut switched off (pops possible)
    double catalystTemperature_K = 0.0;
    bool launchSwitch = false; // launch button held (ignored during a dyno sweep)
    bool launchActive = false; // launch control works (enabled, switch held, throttle open)
    bool sparkCut = false;     // launch control cuts the spark right now
    // Empty = the engine has no such part (sent as null).
    // Charging (iteration 8):
    double intakeTemperature_K = 0.0;              // manifold, after the intercooler
    std::optional<double> boostPressure_Pa;        // gauge pressure above ambient
    std::optional<double> turboSpeed_rad_s;        // turbocharger shaft speed
    std::optional<double> wastegateDuty;           // 0..1
    std::optional<double> boostTarget_Pa;          // gauge pressure the ECU aims for
    bool blowOffActive = false;                    // blow-off valve lets air out
    std::optional<double> superchargerSpeed_rad_s; // rotor or wheel speed (iteration 9)
    std::optional<double> superchargerPower_W;     // taken from the crankshaft
    std::optional<double> bypassOpening;           // supercharger bypass valve 0..1
    bool compressorSurge = false;                  // reversed flow through the compressor
    double knockIndex = 0.0;                       // 0 = no knock (research.md §4.3)
    double knockRetard_deg = 0.0;                  // ignition taken back by the knock control
    // Drivetrain (iteration 10):
    std::optional<int> gear;                // 0 = neutral, 1.. = forward gears
    std::optional<double> clutchEngagement; // 0 = open (pedal pressed) .. 1 = closed
    std::optional<double> vehicleSpeed_m_s;
    std::optional<double> wheelTorque_Nm; // sum of both driven wheels
    bool clutchLocked = false;            // engine and car turn together
    bool shifting = false;                // torque interruption of a shift
    double brake = 0.0;                   // brake pedal 0..1
    // Warm-up (iteration 14):
    double coolantTemperature_K = 0.0;
    double idleTarget_rad_s = 0.0;
    bool catalystHeating = false; // raised idle and late ignition after a cold start
};

} // namespace simcore
