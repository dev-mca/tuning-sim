#pragma once

// Turbocharger, intercooler, wastegate and blow-off valve (docs/research.md §5, ADR 0016).
// Port of lab charging.py, expression by expression (golden file test).
//
// Air path:  ambient -> compressor -> intercooler -> charge volume -> throttle -> manifold
// Gas path:  cylinders -> exhaust manifold (p3) -> turbine | wastegate -> exhaust system (p4)
//
// The compressor duct has inertia (Greitzer model): if the throttle shuts without a blow-off
// valve, the flow collapses, reverses and recovers again and again. Compressor surge comes out
// of the equations, it is not scripted.

#include "domain/boost/charger.hpp"
#include "domain/common/constants.hpp"

namespace simcore {

namespace boost {

/// Lower bound of 1 + head / (cp T1): a stalled wheel cannot create a vacuum.
inline constexpr double kMinIsentropicFactor = 0.5;
/// Shaft power is divided by at least this speed (finite torque near standstill, §5.3).
inline constexpr double kMinTurbineSpeed_rad_s = 1000.0;
/// Filling of the exhaust manifold; breaks the algebraic loop between p3 and the torque.
inline constexpr double kTurbinePressureLag_s = 0.02;
/// Tip speed range over which the stalled branch of the speed lines develops.
inline constexpr double kStallStart_m_s = 80.0;
inline constexpr double kStallSpan_m_s = 120.0;
/// Reversed flow below this gauge pressure (idling turbo) is inaudible and harmless.
inline constexpr double kSurgeMinGauge_Pa = 1.0e4;
/// The blow-off valve needs this many times its closing gauge pressure to open (no chatter).
inline constexpr double kBlowOffHysteresis = 2.0;

/// One speed line: isentropic head over the flow velocity at a tip speed.
[[nodiscard]] double compressorHead_J_kg(double tipSpeed_m_s, double velocity_m_s,
                                         const CompressorParameters& compressor) noexcept;
/// Pi_c = (1 + head / (cp T1))^(gamma/(gamma-1)) (research.md §5.1).
[[nodiscard]] double compressorPressureRatio(double head_J_kg) noexcept;
/// Euler work of the wheel, never negative; eta_c = isentropic head / this work.
[[nodiscard]] double compressorWork_J_kg(double tipSpeed_m_s, double velocity_m_s,
                                         const CompressorParameters& compressor) noexcept;
/// Stodola's ellipse law (§5.2) solved for p3: p3^2 = p4^2 + mdot^2 T3 / k^2.
[[nodiscard]] double turbineInletPressure_Pa(double exhaustFlow_kg_s, double inletTemperature_K,
                                             double outletPressure_Pa, double capacity) noexcept;
/// Parabola over u/c_s with its maximum at the optimal blade speed ratio (§5.2).
[[nodiscard]] double turbineEfficiency(double bladeSpeedRatio,
                                       const TurbineParameters& turbine) noexcept;

} // namespace boost

/// Snapshot of the charging system.
struct ChargingState {
    double boostPressure_Pa; // absolute, in front of the throttle
    double chargeTemperature_K;
    double shaftSpeed_rad_s;
    double compressorFlow_kg_s;
    double compressorPressureRatio;
    double blowOffFlow_kg_s;
    double wastegateOpening;
    double turbinePressureRise_Pa;
    double turbineFlowShare;
    bool surging;
};

/// Dynamic state of the charging system; stepped by EngineSimulation.
class Turbocharger final : public Charger {
public:
    explicit Turbocharger(const ChargingParameters& parameters) noexcept;

    /// Wastegate actuator and blow-off valve (research.md §5.4), once per time step.
    void updateValves(double wastegateDuty, BlowOffType blowOff, double manifoldPressure_Pa,
                      double engineSpeed_rad_s, double dt) noexcept override;
    /// One substep: compressor duct flow and pressure of the charge volume.
    void integrateAirPath(double throttleFlow_kg_s, double subDt) noexcept override;
    /// Turbine, shaft speed (§5.2, §5.3) and charge temperature after the intercooler.
    void updateShaft(double exhaustFlow_kg_s, double exhaustTemperature_K, double afterburnRise_K,
                     double outletPressure_Pa, double dt) noexcept override;

    [[nodiscard]] double boostPressure_Pa() const noexcept override { return boostPressure_Pa_; }
    [[nodiscard]] double chargeTemperature_K() const noexcept override {
        return chargeTemperature_K_;
    }
    [[nodiscard]] double turbinePressureRise_Pa() const noexcept override {
        return turbinePressureRise_Pa_;
    }
    [[nodiscard]] double driveTorque_Nm() const noexcept override { return 0.0; }
    [[nodiscard]] ChargingState state() const noexcept;

private:
    ChargingParameters parameters_;
    double boostPressure_Pa_ = constants::kAmbientPressure_Pa;
    double chargeTemperature_K_ = constants::kAmbientTemperature_K;
    double shaftSpeed_rad_s_;
    double compressorFlow_kg_s_ = 0.0;
    double pressureRatio_ = 1.0;
    bool blowOffRequested_ = false;
    double blowOffOpening_ = 0.0;
    double blowOffFlow_kg_s_ = 0.0;
    double wastegateOpening_ = 0.0;
    double turbinePressureRise_Pa_ = 0.0;
    double turbineShare_ = 1.0;
    bool surging_ = false;
};

} // namespace simcore
