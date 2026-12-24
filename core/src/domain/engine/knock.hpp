#pragma once

// Knock limit for the mean-value model (docs/research.md §4.3); port of lab knock.py.
// K = (theta_ign - theta_KL) / theta_scale; K > 0 means knock. The limit theta_KL is given
// relative to MBT, falls with manifold pressure, intake temperature and lean mixtures, and
// rises with the octane number.

#include "domain/ecu/table.hpp"

namespace simcore {

/// Premium unleaded, what the engines are designed for.
inline constexpr double kDefaultOctane_RON = 95.0;

struct KnockParameters {
    Table1D limitOffset_deg; // theta_KL - theta_MBT over engine speed [rad/s] at reference state
    double pressureSlope_deg_per_kPa;
    double temperatureSlope_deg_per_K;
    double octaneSlope_deg_per_RON;
    double lambdaSlope_deg;
    double referenceOctane_RON;
    double referenceLambda;
    double scale_deg;
    double torqueLossPerIndex; // relative loss of indicated torque per unit of the index
};

namespace knock {

inline constexpr double kReferencePressure_Pa = 1.0e5;
inline constexpr double kReferenceTemperature_K = 298.15;
inline constexpr double kMaxTorqueLoss = 0.5;
/// Leaner than this burns cooler again and does not move the limit any further.
inline constexpr double kMaxLeanLambda = 1.1;
inline constexpr double kLag_s = 0.03;
/// Distance to the limit is tracked only this far, so knock is noticed quickly.
inline constexpr double kMaxTrackedMargin_deg = 5.0;
/// Excess reported when nothing burns: certainly no knock.
inline constexpr double kNoCombustionExcess_deg = -90.0;

struct Conditions {
    double speed_rad_s;
    double manifoldPressure_Pa;
    double intakeTemperature_K;
    double lambda;
    double ignitionMbt_deg;
    double octane_RON;
};

/// theta_KL(N, p_m, T_m, lambda, ON) in deg BTDC (research.md §4.3).
[[nodiscard]] double limit_deg(const Conditions& conditions,
                               const KnockParameters& parameters) noexcept;
/// Knocking combustion loses heat to the walls, so it also costs torque.
[[nodiscard]] double torqueFactor(double index, const KnockParameters& parameters) noexcept;

} // namespace knock

/// Turns the excess over the knock limit into the knock index K >= 0. Knock needs a whole cycle
/// at bad conditions; the lag keeps single unmatched time steps at tip-in from counting.
class KnockDetector {
public:
    explicit KnockDetector(double scale_deg) noexcept : scale_deg_(scale_deg) {}

    [[nodiscard]] double index() const noexcept;
    void update(double excess_deg, double dt) noexcept;

private:
    double scale_deg_;
    double excess_deg_ = -knock::kMaxTrackedMargin_deg;
};

} // namespace simcore
