#include "domain/boost/supercharger.hpp"

#include "domain/boost/turbocharger.hpp"
#include "domain/engine/intake.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace simcore {

using constants::kAmbientPressure_Pa;
using constants::kAmbientTemperature_K;

namespace {

constexpr double kAmbientDensity_kg_m3 =
    kAmbientPressure_Pa / (constants::kGasConstantAir_J_kgK * kAmbientTemperature_K);

} // namespace

std::string validateBeltRatio(double beltRatio) {
    // Written so that NaN fails too.
    return beltRatio >= kMinBeltRatio && beltRatio <= kMaxBeltRatio ? ""
                                                                    : "belt ratio must be 1.0..3.5";
}

Supercharger::Supercharger(const SuperchargerParameters& parameters) noexcept
    : parameters_(parameters), beltRatio_(parameters.beltRatio),
      driveTorque_Nm_(parameters.dragTorque_Nm) {}

SuperchargerState Supercharger::state() const noexcept {
    return {boostPressure_Pa_, chargeTemperature_K_, speed_rad_s_,   flow_kg_s_,
            pressureRatio_,    bypassOpening_,       driveTorque_Nm_};
}

void Supercharger::updateValves(double /*wastegateDuty*/, BlowOffType /*blowOff*/,
                                double manifoldPressure_Pa, double engineSpeed_rad_s,
                                double dt) noexcept {
    const SuperchargerParameters& p = parameters_;
    engineSpeed_rad_s_ = engineSpeed_rad_s;
    speed_rad_s_ = engineSpeed_rad_s * beltRatio_ * p.internalGearRatio;
    const double difference = boostPressure_Pa_ - manifoldPressure_Pa;
    const double target =
        std::min(std::max((difference - p.bypassOpening_Pa) / p.bypassSpan_Pa, 0.0), 1.0);
    bypassOpening_ += dt * (target - bypassOpening_) / p.bypassLag_s;
}

void Supercharger::integrateAirPath(double throttleFlow_kg_s, double subDt) noexcept {
    const SuperchargerParameters& p = parameters_;
    if (p.displacement) {
        flow_kg_s_ = displacementFlow_kg_s(*p.displacement);
    } else if (p.compressor) {
        flow_kg_s_ = centrifugalFlow_kg_s(*p.compressor, subDt);
    }
    double bypassFlow = 0.0;
    if (boostPressure_Pa_ > kAmbientPressure_Pa) {
        bypassFlow = intake::orificeMassFlow_kg_s(p.bypassArea_m2 * bypassOpening_,
                                                  p.bypassDischargeCoefficient, boostPressure_Pa_,
                                                  chargeTemperature_K_, kAmbientPressure_Pa);
    }
    // Filling and emptying of the charge volume, like the manifold (§2.5).
    const double netFlow = flow_kg_s_ - throttleFlow_kg_s - bypassFlow;
    boostPressure_Pa_ += subDt * constants::kGasConstantAir_J_kgK * chargeTemperature_K_ /
                         p.chargeVolume_m3 * netFlow;
}

double Supercharger::displacementFlow_kg_s(const DisplacementParameters& blower) noexcept {
    // mdot = eta_v rho_1 V_sc N_sc / 60 minus the leakage through the rotor gaps (§5.5).
    const SuperchargerParameters& p = parameters_;
    const double swept = kAmbientDensity_kg_m3 * blower.volumePerRevolution_m3 * speed_rad_s_ /
                         (2.0 * std::numbers::pi);
    // The rotors push against the pressure in front of the intercooler.
    const double previous = flow_kg_s_;
    const double outlet = boostPressure_Pa_ + p.intercoolerLossCoefficient * previous * previous;
    pressureRatio_ = outlet / kAmbientPressure_Pa;
    const double slip = blower.leakage_kg_sPa * (outlet - kAmbientPressure_Pa);
    return std::max(blower.volumetricEfficiency * swept - slip, 0.0);
}

double Supercharger::centrifugalFlow_kg_s(const CompressorParameters& compressor,
                                          double subDt) noexcept {
    // Same wheel and duct model as the turbo compressor (§5.4a), speed from the belt.
    const SuperchargerParameters& p = parameters_;
    const double flow = flow_kg_s_;
    const WheelVelocities velocities = wheelVelocities(compressor);
    const double head =
        boost::compressorHead_J_kg(velocities.tip_m_s, velocities.flow_m_s, compressor);
    pressureRatio_ = boost::compressorPressureRatio(head);
    const double drivingPressure = kAmbientPressure_Pa * pressureRatio_ -
                                   p.intercoolerLossCoefficient * flow * std::abs(flow) -
                                   boostPressure_Pa_;
    return flow + subDt * p.ductArea_m2 / p.ductLength_m * drivingPressure;
}

Supercharger::WheelVelocities
Supercharger::wheelVelocities(const CompressorParameters& compressor) const noexcept {
    return {speed_rad_s_ * compressor.wheelDiameter_m / 2.0,
            flow_kg_s_ / (kAmbientDensity_kg_m3 * compressor.inletArea_m2())};
}

double Supercharger::specificWork_J_kg() const noexcept {
    // Work per kilogram of air; it becomes heat in the charge air and load on the belt.
    const SuperchargerParameters& p = parameters_;
    if (p.displacement) {
        // P_sc = mdot cp T1 (Pi^((g-1)/g) - 1) / eta_sc (§5.5)
        const double ratio = std::max(pressureRatio_, 1.0);
        const double rise =
            std::pow(ratio, (constants::kGammaAir - 1.0) / constants::kGammaAir) - 1.0;
        return constants::kCpAir_J_kgK * kAmbientTemperature_K * rise /
               p.displacement->isentropicEfficiency;
    }
    if (!p.compressor) {
        return 0.0;
    }
    const WheelVelocities velocities = wheelVelocities(*p.compressor);
    return boost::compressorWork_J_kg(velocities.tip_m_s, velocities.flow_m_s, *p.compressor);
}

void Supercharger::updateShaft(double /*exhaustFlow_kg_s*/, double /*exhaustTemperature_K*/,
                               double /*afterburnRise_K*/, double /*outletPressure_Pa*/,
                               double dt) noexcept {
    const SuperchargerParameters& p = parameters_;
    const double work = specificWork_J_kg();
    const double power = std::abs(flow_kg_s_) * work / p.driveEfficiency;
    // T_aux = P_sc / omega (§5.5); the rotor inertia is part of the engine inertia.
    driveTorque_Nm_ =
        p.dragTorque_Nm + power / std::max(engineSpeed_rad_s_, kMinSuperchargerDriveSpeed_rad_s);
    const double heating = flow_kg_s_ > 0.0 ? work / constants::kCpAir_J_kgK : 0.0;
    const double target = kAmbientTemperature_K + (1.0 - p.intercoolerEffectiveness) * heating;
    chargeTemperature_K_ += dt * (target - chargeTemperature_K_) / p.chargeTemperatureLag_s;
}

} // namespace simcore
