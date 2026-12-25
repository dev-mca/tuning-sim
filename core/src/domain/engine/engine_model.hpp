#pragma once

// Mean-value engine model: air, fuel, torque, losses, exhaust (docs/research.md §2).
// Port of lab/src/tuning_lab/mvm.py; everything per engine cycle (720 deg), so torque stays
// defined at standstill. Mass flows = per cycle * cycles per second (omega / 4 pi).

#include "domain/common/constants.hpp"
#include "domain/engine/engine_definition.hpp"

namespace simcore {

struct OperatingPoint {
    double speed_rad_s;
    double manifoldPressure_Pa;
    double manifoldTemperature_K;
    double fuelMassPerCycle_kg;
    double ignition_deg; // advance, deg BTDC
    /// Spark cut while injecting (2-step, research.md §3.4): the mixture leaves the cylinder
    /// unburnt and can afterburn in the exhaust (§2.10a).
    bool sparkCut = false;
    /// Extra back pressure p3 - p4 in front of the turbine (research.md §5.2); 0 without turbo.
    double turbinePressureRise_Pa = 0.0;
    /// Crank torque that drives a belt-driven supercharger (research.md §5.5).
    double chargerTorque_Nm = 0.0;
    double octane_RON = kDefaultOctane_RON;
    double knockIndex = 0.0; // knock of the running combustion (KnockDetector), 0 = none
    /// Coolant; cold oil costs friction (research.md §2.10b).
    double engineTemperature_K = constants::kWarmEngineTemperature_K;
};

struct EngineOutputs {
    double volumetricEfficiency;
    double airMassPerCycle_kg;
    double airMassFlow_kg_s;
    double fuelMassFlow_kg_s;
    double lambdaActual; // +infinity without fuel (fuel cut)
    double ignitionMbt_deg;
    double ignitionEfficiency;
    double lambdaEfficiency;
    double indicatedTorque_Nm;
    double frictionTorque_Nm;
    double pumpingTorque_Nm;
    double accessoryTorque_Nm;
    double brakeTorque_Nm;
    double exhaustPressure_Pa;
    double exhaustTemperature_K;
    double lateCombustionFraction;     // burned fuel still burning at EVO (§2.10a); 1 at spark cut
    double afterburnTemperatureRise_K; // extra catalyst heat from afterburn (§2.10a)
    /// Ignition advance beyond the knock limit (research.md §4.3); negative = margin left.
    double knockExcess_deg;
};

/// rho = p / (R T) (research.md §2.1).
[[nodiscard]] double airDensity_kg_m3(double pressure_Pa, double temperature_K) noexcept;
/// T = mep V_d / (4 pi) (research.md §2.8).
[[nodiscard]] double meanEffectivePressureToTorque_Nm(double mep_Pa,
                                                      double displacement_m3) noexcept;
/// bmep = 4 pi T / V_d (research.md §2.9).
[[nodiscard]] double torqueToBmep_Pa(double torque_Nm, double displacement_m3) noexcept;
/// eta_ign = max(0, 1 - k (theta - theta_MBT)^2) (research.md §2.7).
[[nodiscard]] double ignitionEfficiency(double ignition_deg, double ignitionMbt_deg,
                                        const CombustionParameters& combustion) noexcept;
/// Parabola with maximum 1 at lambdaOptimum, 0 for infinite lambda (research.md §2.6).
[[nodiscard]] double lambdaEfficiency(double lambda,
                                      const CombustionParameters& combustion) noexcept;

/// Gas behind the exhaust ports, a pipe with cooled walls (research.md §2.10):
/// T = T_wall + (T_gas - T_wall) exp(-UA / (mdot c_p)). At idle the gas has much time to cool.
[[nodiscard]] double exhaustPortTemperature_K(double gas_K, double wall_K, double flow_kg_s,
                                              double heatLoss_W_per_K) noexcept;

/// The "real" engine. Its true VE may differ from the VE table the ECU believes in
/// (research.md §2.4) – that difference is what VE tuning is about.
class EngineModel {
public:
    /// Uses definition.tables.ve as true VE unless `trueVe` is given.
    explicit EngineModel(const EngineDefinition& definition, const Table2D* trueVe = nullptr);

    /// m_air,cyc = eta_v rho_m V_d (research.md §2.2).
    [[nodiscard]] double airMassPerCycle_kg(double speed_rad_s, double manifoldPressure_Pa,
                                            double manifoldTemperature_K) const noexcept;
    /// mdot_air = m_air,cyc omega / (4 pi) (research.md §2.2).
    [[nodiscard]] double airMassFlow_kg_s(double speed_rad_s, double manifoldPressure_Pa,
                                          double manifoldTemperature_K) const noexcept;

    /// Mean length of the fitted exhaust primaries (research.md §7.6a).
    [[nodiscard]] double primaryLength_m() const noexcept { return primaryLength_m_; }
    void setPrimaryLength_m(double length_m) noexcept { primaryLength_m_ = length_m; }
    /// Back pressure of the exhaust system relative to the reference (research.md §2.8a).
    void setExhaustRestriction(double restriction) noexcept { exhaustRestriction_ = restriction; }

    [[nodiscard]] EngineOutputs evaluate(const OperatingPoint& point) const noexcept;

private:
    [[nodiscard]] double volumetricEfficiency(double speed_rad_s,
                                              double manifoldPressure_Pa) const noexcept;

    EngineDefinition
        definition_; // own copy: no dangling reference, edits to the ECU tune stay separate
    Table2D trueVe_;
    double displacement_m3_;
    double stockPrimaryLength_m_;
    double primaryLength_m_;
    double exhaustRestriction_ = 1.0;
};

} // namespace simcore
