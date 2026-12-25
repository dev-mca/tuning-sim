#pragma once

// Minimal speed-density ECU (docs/research.md §2.2, §2.4, §3); port of lab ecu.py.
// Rev limiter (fuel cut with hysteresis) and overrun fuel cut (research.md §3.3). With the cut
// switched off the ECU keeps fuelling in overrun with optional retard and extra fuel: the
// "pops & bangs" map (research.md §3.3, §2.10a).
// Launch control (2-step, research.md §3.4): with the launch switch held and the throttle open
// the ECU retards the ignition and holds a lower speed limit by cutting the spark while it keeps
// injecting, so the unburnt mixture can bang in the exhaust.
// Boost control (research.md §3.3, §5.4): open-loop wastegate duty from a table plus a PID trim.
// Knock control (research.md §3.3, §4.3): takes ignition back when the sensor hears knock.
// Concepts as in Speeduino/rusEFI, no code taken from them (GPL).

#include "domain/boost/charging_parameters.hpp"
#include "domain/common/constants.hpp"
#include "domain/common/units.hpp"
#include "domain/ecu/table.hpp"
#include "domain/ecu/warm_up_control.hpp"
#include "domain/engine/engine_definition.hpp"

#include <optional>
#include <string>

namespace simcore {

/// What the ECU does when the driver lifts off at speed (research.md §3.3).
struct OverrunSettings {
    bool fuelCut = true;     // false: keep fuelling in overrun (needed for pops)
    double retard_deg = 0.0; // ignition taken back from the map while fuelling in overrun
    double enrichment = 0.0; // extra fuel while fuelling in overrun, fraction (0.1 = +10 %)
};

/// Allowed ranges of the overrun settings; outside them the ECU rejects the change.
inline constexpr double kMaxOverrunRetard_deg = 60.0;
inline constexpr double kMaxOverrunEnrichment = 0.5;

/// Empty if the settings are valid, otherwise the reason.
[[nodiscard]] std::string validateOverrunSettings(const OverrunSettings& settings);

/// Typical 2-step launch speed of a naturally aspirated engine (research.md §3.4).
inline constexpr double kDefaultLaunch_rpm = 4000.0;

/// Launch control / 2-step while standing (research.md §3.4).
struct LaunchSettings {
    bool enabled = false; // stock ECUs have no launch control
    /// Speed the ECU holds by cutting the spark while the launch switch is held.
    double launchSpeed_rad_s = units::rpmToRadS(kDefaultLaunch_rpm);
    double retard_deg = 0.0; // ignition taken back from the map while launch control is active
    bool flatShift = false;  // cut the spark during an upshift at open throttle (§3.4)
};

/// Allowed ranges of the launch settings; outside them the ECU rejects the change.
inline constexpr double kMinLaunch_rpm = 2000.0;
inline constexpr double kMaxLaunch_rpm = 6500.0;
inline constexpr double kMaxLaunchRetard_deg = 30.0;

/// Empty if the settings are valid, otherwise the reason.
[[nodiscard]] std::string validateLaunchSettings(const LaunchSettings& settings);

/// Boost controller of the ECU and the blow-off valve fitted to the car (research.md §3.3).
struct BoostSettings {
    bool closedLoop = true;         // false: only the open-loop duty table
    double kp_per_Pa = 0.4e-5;      // duty per pascal of boost error (0.4e-5 = 0.4 % per kPa)
    double ki_per_Pas = 0.8e-5;     // duty per pascal second
    double kd_s_per_Pa = 0.02e-5;   // duty per pascal/second of measured boost
    double overboostCut_Pa = 2.6e5; // absolute charge pressure at which the fuel is cut
    BlowOffType blowOff = BlowOffType::Atmospheric;
};

/// Allowed ranges; the gains reach far beyond sensible values so that a bad PID can be tried.
inline constexpr double kMaxBoostKp_per_Pa = 10.0e-5;
inline constexpr double kMaxBoostKi_per_Pas = 100.0e-5;
inline constexpr double kMaxBoostKd_s_per_Pa = 1.0e-5;
inline constexpr double kMinOverboostCut_Pa = 1.1e5;
inline constexpr double kMaxOverboostCut_Pa = 3.5e5;

/// Empty if the settings are valid, otherwise the reason.
[[nodiscard]] std::string validateBoostSettings(const BoostSettings& settings);

struct KnockSettings {
    bool controlEnabled = true;
    double octane_RON = kDefaultOctane_RON; // fuel in the tank, chosen together with the tune
};
inline constexpr double kMinOctane_RON = 85.0;
inline constexpr double kMaxOctane_RON = 115.0;

[[nodiscard]] std::string validateKnockSettings(const KnockSettings& settings);

/// The PID integrator only works this close to the target (no windup during turbo lag).
inline constexpr double kBoostIntegratorWindow_Pa = 3.0e4;
inline constexpr double kBoostIntegratorLimit = 0.4;
/// Targets less than this above ambient mean "no boost wanted": the wastegate stays open.
inline constexpr double kBoostActiveMargin_Pa = 5.0e3;
inline constexpr double kKnockRetardStep_deg = 2.0;
inline constexpr double kKnockEventInterval_s = 0.05;
inline constexpr double kKnockRecovery_deg_per_s = 1.0;
inline constexpr double kMaxKnockRetard_deg = 12.0;

/// The tables and settings the user tunes. Axes and units as in EngineTables.
struct Tune {
    Table2D ve;
    Table2D lambdaTarget;
    Table2D ignition;
    OverrunSettings overrun;
    LaunchSettings launch;
    std::optional<Table2D> boostTarget; // the next three only with a charger, see EngineTables
    std::optional<Table2D> wastegateDuty;
    std::optional<Table2D> iatCorrection;
    BoostSettings boost;
    KnockSettings knock;

    [[nodiscard]] static Tune fromTables(const EngineTables& tables) {
        return {tables.ve,          tables.lambdaTarget,  tables.ignition,      {}, {},
                tables.boostTarget, tables.wastegateDuty, tables.iatCorrection, {}, {}};
    }
};

struct EcuCommand {
    double fuelMassPerCycle_kg;
    double ignition_deg;
    double lambdaTarget;
    bool fuelCut;
    bool overrunFueling = false;  // fuelling in overrun with the cut switched off: pops possible
    bool launchActive = false;    // launch control works (enabled, switch held, throttle open)
    bool sparkCut = false;        // launch control or flat shift cuts the spark, keeps injecting
    bool flatShiftActive = false; // flat shift cuts the spark during a shift
    double boostTarget_Pa = constants::kAmbientPressure_Pa;
    double wastegateDuty = 0.0;
    double knockRetard_deg = 0.0; // ignition currently taken back by the knock control
    double idleAir = 0.0;         // idle air valve 0..1, only after a cold start (§3.6)
    double idleTarget_rad_s = 0.0;
    bool catalystHeating = false; // raised idle and late ignition until the catalyst converts
};

class Ecu {
public:
    Ecu(Tune tune, double displacement_m3, double revLimit_rad_s, double revLimitHysteresis_rad_s,
        OverrunCutParameters overrunCut, WarmUpControl warmUp, double timeStep_s);

    /// `throttle` (0..1) decides whether the driver lifted off (overrun fuel cut).
    [[nodiscard]] EcuCommand update(double speed_rad_s, double manifoldPressure_Pa,
                                    double intakeTemperature_K, double throttle,
                                    double boostPressure_Pa) noexcept;
    /// Knock sensor: steps the ignition back per event, then creeps forward again (§3.3).
    void observeKnock(double knockIndex) noexcept;
    /// Coolant sensor and the catalyst temperature (modelled in a real ECU).
    void observeTemperatures(double engine_K, double catalyst_K) noexcept {
        engineTemperature_K_ = engine_K;
        catalystTemperature_K_ = catalyst_K;
    }
    /// The driver starts the engine; a cold one gets the warm-up control (research.md §3.6).
    void restart(bool cold) noexcept { warmUp_.restart(cold); }

    /// The driver's launch button (later: clutch pedal while standing, iteration 10).
    void setLaunchSwitch(bool held) noexcept { launchSwitch_ = held; }
    /// The gearbox interrupts the torque for a shift (iteration 10).
    void setShiftCutRequest(bool requested) noexcept { shiftCutRequest_ = requested; }
    [[nodiscard]] bool launchSwitch() const noexcept { return launchSwitch_; }

    [[nodiscard]] const Tune& tune() const noexcept { return tune_; }
    [[nodiscard]] Tune& tune() noexcept { return tune_; } // live table editing

private:
    void updateRevLimiter(double speed_rad_s) noexcept;
    void updateOverrun(double speed_rad_s, double throttle) noexcept;
    [[nodiscard]] bool updateLaunch(double speed_rad_s, double throttle) noexcept;
    struct BoostCommand {
        double target_Pa;
        double duty;
    };
    [[nodiscard]] BoostCommand updateBoost(double speed_rad_s, double throttle,
                                           double boostPressure_Pa) noexcept;

    Tune tune_;
    double displacement_m3_;
    double revLimit_rad_s_;
    double revResume_rad_s_;
    double revLimitHysteresis_rad_s_;
    OverrunCutParameters overrun_;
    WarmUpControl warmUp_;
    double engineTemperature_K_ = constants::kWarmEngineTemperature_K;
    double catalystTemperature_K_ = constants::kWarmEngineTemperature_K;
    bool limiterCut_ = false;
    bool inOverrun_ = false;
    bool launchSwitch_ = false;
    bool launchCut_ = false;
    bool shiftCutRequest_ = false;
    double timeStep_s_;
    double boostIntegral_ = 0.0;
    double previousBoost_Pa_ = constants::kAmbientPressure_Pa;
    double knockRetard_deg_ = 0.0;
    double knockPause_s_ = 0.0;
};

} // namespace simcore
