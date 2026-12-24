#pragma once

// Belt-driven superchargers: Roots, twin-screw and centrifugal (docs/research.md §5.5,
// ADR 0017). Port of lab supercharger.py, expression by expression (golden file test).
//
// Air path:  ambient -> supercharger -> intercooler -> charge volume -> throttle -> manifold
//                          ^------------ bypass valve ------------/
//
// The belt ties the rotors to the crankshaft: boost is there at once, but the drive power comes
// straight out of the engine torque.

#include "domain/boost/charger.hpp"
#include "domain/common/constants.hpp"

#include <string>

namespace simcore {

/// Drive power is divided by at least this engine speed (finite torque near standstill).
inline constexpr double kMinSuperchargerDriveSpeed_rad_s = 10.0;
/// Pulley ratios that fit in the engine bay.
inline constexpr double kMinBeltRatio = 1.0;
inline constexpr double kMaxBeltRatio = 3.5;

/// Empty string if the ratio is acceptable, otherwise the reason.
[[nodiscard]] std::string validateBeltRatio(double beltRatio);

/// Snapshot of the supercharger.
struct SuperchargerState {
    double boostPressure_Pa; // absolute, in front of the throttle
    double chargeTemperature_K;
    double speed_rad_s; // rotor or wheel speed
    double flow_kg_s;
    double pressureRatio;
    double bypassOpening;
    double driveTorque_Nm; // taken from the crankshaft
};

class Supercharger final : public Charger {
public:
    explicit Supercharger(const SuperchargerParameters& parameters) noexcept;

    /// Rotor speed from the belt and the bypass valve. The bypass diaphragm sees the pressure
    /// drop across the throttle: closed at full load, open at part load, so the blower only
    /// stirs air in circles and costs little power.
    void updateValves(double wastegateDuty, BlowOffType blowOff, double manifoldPressure_Pa,
                      double engineSpeed_rad_s, double dt) noexcept override;
    void integrateAirPath(double throttleFlow_kg_s, double subDt) noexcept override;
    void updateShaft(double exhaustFlow_kg_s, double exhaustTemperature_K, double afterburnRise_K,
                     double outletPressure_Pa, double dt) noexcept override;

    [[nodiscard]] double boostPressure_Pa() const noexcept override { return boostPressure_Pa_; }
    [[nodiscard]] double chargeTemperature_K() const noexcept override {
        return chargeTemperature_K_;
    }
    [[nodiscard]] double turbinePressureRise_Pa() const noexcept override { return 0.0; }
    [[nodiscard]] double driveTorque_Nm() const noexcept override { return driveTorque_Nm_; }
    [[nodiscard]] SuperchargerState state() const noexcept;

    /// Input shaft speed / crank speed; a smaller pulley = more ratio = more boost.
    [[nodiscard]] double beltRatio() const noexcept { return beltRatio_; }
    void setBeltRatio(double beltRatio) noexcept { beltRatio_ = beltRatio; }

private:
    struct WheelVelocities {
        double tip_m_s;
        double flow_m_s;
    };

    [[nodiscard]] double displacementFlow_kg_s(const DisplacementParameters& blower) noexcept;
    [[nodiscard]] double centrifugalFlow_kg_s(const CompressorParameters& compressor,
                                              double subDt) noexcept;
    [[nodiscard]] WheelVelocities
    wheelVelocities(const CompressorParameters& compressor) const noexcept;
    [[nodiscard]] double specificWork_J_kg() const noexcept;

    SuperchargerParameters parameters_;
    double beltRatio_;
    double boostPressure_Pa_ = constants::kAmbientPressure_Pa;
    double chargeTemperature_K_ = constants::kAmbientTemperature_K;
    double engineSpeed_rad_s_ = 0.0;
    double speed_rad_s_ = 0.0;
    double flow_kg_s_ = 0.0;
    double pressureRatio_ = 1.0;
    double bypassOpening_ = 0.0;
    double driveTorque_Nm_;
};

} // namespace simcore
