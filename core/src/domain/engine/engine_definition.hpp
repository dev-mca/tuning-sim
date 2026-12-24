#pragma once

// Engine definition in SI units (docs/plan.md §5.2). Loaded from shared/engines/<id>.json by
// an adapter (adapters/json_file_repository); the domain never touches files.

#include "domain/boost/charging_parameters.hpp"
#include "domain/common/units.hpp"
#include "domain/ecu/table.hpp"
#include "domain/engine/knock.hpp"

#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace simcore {

struct IntakeParameters {
    double manifoldVolume_m3;
    double throttleDiameter_m;
    double throttleClosedAngle_deg;
    double throttleDischargeCoefficient;
    double throttleLeakArea_m2;
};

struct CombustionParameters {
    double indicatedEfficiencyBase;
    double lambdaOptimum;
    double lambdaCurvature;
    double ignitionCurvature_per_deg2;
    double coolingFraction;
};

/// fmep = c0 + c1 (N/1000) + c2 (N/1000)^2 with N in 1/min (research.md §2.8).
struct FrictionParameters {
    double c0_Pa;
    double c1_Pa_per_krpm;
    double c2_Pa_per_krpm2;

    [[nodiscard]] double fmep_Pa(double speed_rad_s) const noexcept {
        constexpr double kRpmPerKrpm = 1.0e3;
        const double krpm = units::radSToRpm(speed_rad_s) / kRpmPerKrpm;
        return c0_Pa + c1_Pa_per_krpm * krpm + c2_Pa_per_krpm2 * krpm * krpm;
    }
};

/// ECU tune (ve, lambdaTarget, ignition) plus the model property ignitionMbt.
/// Axes: x = engine speed [rad/s], y = manifold pressure [Pa]. Values: ve as fraction,
/// lambda dimensionless, ignition in deg BTDC.
struct EngineTables {
    Table2D ve;
    Table2D lambdaTarget;
    Table2D ignition;
    Table2D ignitionMbt;
    // Only charged engines have these:
    std::optional<Table2D> boostTarget;   // absolute pressure [Pa] over speed and pedal
    std::optional<Table2D> wastegateDuty; // open-loop duty 0..1 over speed and boost target
    std::optional<Table2D> iatCorrection; // ignition correction [deg] over IAT [K] and MAP
};

/// Deceleration fuel cut (Schubabschaltung, research.md §3.3).
struct OverrunCutParameters {
    double enter_rad_s = 0.0;
    double exit_rad_s = 0.0;
    double closedThrottle = 0.0; // throttle positions at or below this count as closed
};

/// Late combustion, afterburn and catalyst temperature (research.md §2.10a).
struct AfterburnParameters {
    double lateCombustionStart_deg = 0.0;
    double lateCombustionSpan_deg = 1.0;
    double lateCombustionMax = 0.0;
    double afterburnEfficiency = 0.0;
    double catalystTimeConstant_s = 1.0;
    double catalystInitial_K = 0.0;
};

/// Exhaust pipes as far as the sound model needs them (research.md §6.3, plan.md §5.2).
/// Cylinder numbers in collectorGroups are 1-based, like the firing order.
struct ExhaustGeometry {
    std::vector<double> primaryLength_m; // one per cylinder (index = cylinder - 1)
    double primaryDiameter_m = 0.0;
    std::vector<std::vector<int>> collectorGroups;
    double collectorLength_m = 0.0;
    double collectorDiameter_m = 0.0;
    bool mergeGroups = true; // Y-piece into one tailpipe, otherwise one outlet per group
    double tailpipeLength_m = 0.0;
    double tailpipeDiameter_m = 0.0;
};

/// Gearbox, clutch and the car on the roller dyno (research.md §8).
struct DrivetrainParameters {
    std::vector<double> gearRatios; // i_g of the forward gears, index 0 = 1st gear
    double finalDriveRatio = 1.0;
    double efficiency = 1.0; // eta_dl of gearbox and differential, on the wheel torque (§8.1)
    double wheelRadius_m = 0.3;
    double vehicleMass_kg = 1000.0;
    double wheelInertia_kgm2 = 0.0; // all wheels, axles and the propshaft, at wheel speed
    double dragArea_m2 = 0.0;       // c_w * A
    double rollingResistance = 0.0; // c_r
    double clutchMaxTorque_Nm = 0.0;
    double clutchReleaseTime_s = 1.0;       // pedal up to a fully closed clutch
    double shiftTime_s = 0.1;               // torque interruption; the gear changes at its end
    double shiftEngageTime_s = 0.1;         // clutch closing after a shift
    double launchMaxSpeed_m_s = 0.0;        // the clutch arms launch control only below this speed
    double stallSpeed_rad_s = 0.0;          // below this the engine has stalled
    double brakeMaxDeceleration_m_s2 = 0.0; // full brake on the moving car (tyre grip, §8.5)
    double brakeHoldFactor = 1.0;           // standing, the brake torque holds this many times more

    [[nodiscard]] int gearCount() const noexcept { return static_cast<int>(gearRatios.size()); }
    /// i = i_g i_f from engine to wheels (research.md §8.1); gear 1 = first gear.
    [[nodiscard]] double overallRatio(int gear) const {
        return gearRatios.at(static_cast<std::size_t>(gear - 1)) * finalDriveRatio;
    }
};

struct EngineDefinition {
    std::string id;
    std::string name;
    int cylinders;
    double bore_m;
    double stroke_m;
    double compressionRatio;
    std::vector<int> firingOrder;
    std::vector<double> firingAngles_deg;
    double idleSpeed_rad_s;
    double revLimit_rad_s;
    double revLimitHysteresis_rad_s;
    double inertia_kgm2;
    IntakeParameters intake;
    CombustionParameters combustion;
    FrictionParameters friction;
    double accessoryTorque_Nm;
    double exhaustBackpressureCoefficient;
    EngineTables tables;
    ExhaustGeometry exhaustGeometry;
    OverrunCutParameters overrunCut;
    AfterburnParameters afterburn;
    DrivetrainParameters drivetrain;
    KnockParameters knock;
    // At most one of the two; both empty = naturally aspirated.
    std::optional<ChargingParameters> charging; // turbocharger
    std::optional<SuperchargerParameters> supercharger;

    /// V_d = z pi/4 B^2 S (research.md §1.4).
    [[nodiscard]] double displacement_m3() const noexcept {
        return cylinders * std::numbers::pi / 4.0 * (bore_m * bore_m) * stroke_m;
    }
};

} // namespace simcore
