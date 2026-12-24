#include "domain/boost/turbocharger.hpp"

#include "domain/engine/intake.hpp"

#include <algorithm>
#include <cmath>

namespace simcore {

using constants::kAmbientPressure_Pa;
using constants::kAmbientTemperature_K;

namespace boost {

double compressorHead_J_kg(double tipSpeed_m_s, double velocity_m_s,
                           const CompressorParameters& compressor) noexcept {
    // Right of the peak: parabola down to choke. Left of it the head drops towards the shut-off
    // value (stalled blades), which makes this branch unstable = surge. Reversed flow meets a
    // quadratic resistance. Velocities instead of coefficients keep it valid at standstill.
    const double tipSquared = tipSpeed_m_s * tipSpeed_m_s;
    const double peakVelocity = compressor.peakFlowCoefficient * tipSpeed_m_s;
    const double span = compressor.chokeFlowCoefficient - compressor.peakFlowCoefficient;
    if (velocity_m_s >= peakVelocity) {
        const double excess = (velocity_m_s - peakVelocity) / span;
        return compressor.headCoefficient * (tipSquared - excess * excess);
    }
    // The stall drop fades in with the wheel speed: a slowly turning wheel does not surge.
    const double stall =
        std::min(std::max((tipSpeed_m_s - kStallStart_m_s) / kStallSpan_m_s, 0.0), 1.0);
    const double shutoff = compressor.headCoefficient -
                           stall * (compressor.headCoefficient - compressor.shutoffHeadCoefficient);
    if (velocity_m_s >= 0.0) {
        const double x = velocity_m_s / peakVelocity;
        const double blend = x * x * (3.0 - 2.0 * x);
        return tipSquared * (shutoff + (compressor.headCoefficient - shutoff) * blend);
    }
    const double backflow = velocity_m_s / span;
    return shutoff * tipSquared + compressor.headCoefficient * backflow * backflow;
}

double compressorPressureRatio(double head_J_kg) noexcept {
    const double factor = std::max(
        1.0 + head_J_kg / (constants::kCpAir_J_kgK * kAmbientTemperature_K), kMinIsentropicFactor);
    return std::pow(factor, constants::kGammaAir / (constants::kGammaAir - 1.0));
}

double compressorWork_J_kg(double tipSpeed_m_s, double velocity_m_s,
                           const CompressorParameters& compressor) noexcept {
    const double slopeTerm = compressor.workSlope * std::abs(velocity_m_s) * tipSpeed_m_s;
    return std::max(compressor.workCoefficient * tipSpeed_m_s * tipSpeed_m_s - slopeTerm, 0.0);
}

double turbineInletPressure_Pa(double exhaustFlow_kg_s, double inletTemperature_K,
                               double outletPressure_Pa, double capacity) noexcept {
    const double reducedFlow = exhaustFlow_kg_s * std::sqrt(inletTemperature_K) / capacity;
    return std::sqrt(outletPressure_Pa * outletPressure_Pa + reducedFlow * reducedFlow);
}

double turbineEfficiency(double bladeSpeedRatio, const TurbineParameters& turbine) noexcept {
    const double x = bladeSpeedRatio / turbine.optimalBladeSpeedRatio;
    return std::max(turbine.peakEfficiency * x * (2.0 - x), 0.0);
}

} // namespace boost

Turbocharger::Turbocharger(const ChargingParameters& parameters) noexcept
    : parameters_(parameters), shaftSpeed_rad_s_(parameters.initialShaftSpeed_rad_s) {}

ChargingState Turbocharger::state() const noexcept {
    return {boostPressure_Pa_, chargeTemperature_K_,
            shaftSpeed_rad_s_, compressorFlow_kg_s_,
            pressureRatio_,    blowOffFlow_kg_s_,
            wastegateOpening_, turbinePressureRise_Pa_,
            turbineShare_,     surging_};
}

void Turbocharger::updateValves(double wastegateDuty, BlowOffType blowOff,
                                double manifoldPressure_Pa, double /*engineSpeed_rad_s*/,
                                double dt) noexcept {
    const ChargingParameters& p = parameters_;
    // The solenoid bleeds boost off the actuator: more duty = less pressure on the diaphragm =
    // wastegate opens later = more boost. Duty 0 gives spring pressure only.
    const double gauge = boostPressure_Pa_ - kAmbientPressure_Pa;
    const double actuator = gauge * (1.0 - wastegateDuty);
    const double opening =
        std::min(std::max((actuator - p.wastegateSpring_Pa) / p.wastegateSpan_Pa, 0.0), 1.0);
    wastegateOpening_ += dt * (opening - wastegateOpening_) / p.wastegateLag_s;

    const double difference = boostPressure_Pa_ - manifoldPressure_Pa;
    if (blowOff == BlowOffType::None || gauge < p.blowOffClosingGauge_Pa) {
        blowOffRequested_ = false;
    } else if (difference > p.blowOffOpening_Pa &&
               gauge > boost::kBlowOffHysteresis * p.blowOffClosingGauge_Pa) {
        blowOffRequested_ = true;
    }
    const double target = blowOffRequested_ ? 1.0 : 0.0;
    blowOffOpening_ += dt * (target - blowOffOpening_) / p.blowOffLag_s;
}

void Turbocharger::integrateAirPath(double throttleFlow_kg_s, double subDt) noexcept {
    const ChargingParameters& p = parameters_;
    const CompressorParameters& compressor = p.compressor;
    const double tipSpeed = shaftSpeed_rad_s_ * compressor.wheelDiameter_m / 2.0;
    const double density =
        kAmbientPressure_Pa / (constants::kGasConstantAir_J_kgK * kAmbientTemperature_K);
    const double velocity = compressorFlow_kg_s_ / (density * compressor.inletArea_m2());
    const double head = boost::compressorHead_J_kg(tipSpeed, velocity, compressor);
    pressureRatio_ = boost::compressorPressureRatio(head);
    const double gauge = boostPressure_Pa_ - kAmbientPressure_Pa;
    surging_ = velocity < 0.0 && gauge > boost::kSurgeMinGauge_Pa;

    const double flow = compressorFlow_kg_s_;
    const double intercoolerLoss = p.intercoolerLossCoefficient * flow * std::abs(flow);
    const double drivingPressure =
        kAmbientPressure_Pa * pressureRatio_ - intercoolerLoss - boostPressure_Pa_;
    // Greitzer: momentum balance of the air column in the duct, dmdot/dt = A/L dp.
    compressorFlow_kg_s_ = flow + subDt * p.ductArea_m2 / p.ductLength_m * drivingPressure;
    blowOffFlow_kg_s_ = 0.0;
    if (boostPressure_Pa_ > kAmbientPressure_Pa) {
        blowOffFlow_kg_s_ = intake::orificeMassFlow_kg_s(
            p.blowOffArea_m2 * blowOffOpening_, p.blowOffDischargeCoefficient, boostPressure_Pa_,
            chargeTemperature_K_, kAmbientPressure_Pa);
    }
    // Filling and emptying of the charge volume, like the manifold (§2.5).
    const double netFlow = compressorFlow_kg_s_ - throttleFlow_kg_s - blowOffFlow_kg_s_;
    boostPressure_Pa_ += subDt * constants::kGasConstantAir_J_kgK * chargeTemperature_K_ /
                         p.chargeVolume_m3 * netFlow;
}

void Turbocharger::updateShaft(double exhaustFlow_kg_s, double exhaustTemperature_K,
                               double afterburnRise_K, double outletPressure_Pa,
                               double dt) noexcept {
    const ChargingParameters& p = parameters_;
    const TurbineParameters& turbine = p.turbine;
    const double inletTemperature = exhaustTemperature_K + turbine.afterburnShare * afterburnRise_K;
    const double bypass = turbine.wastegateCapacity * wastegateOpening_;
    const double capacity = turbine.flowCapacity + bypass;
    const double inletPressure = boost::turbineInletPressure_Pa(exhaustFlow_kg_s, inletTemperature,
                                                                outletPressure_Pa, capacity);
    // Turbine and wastegate see the same pressures, so the flow splits by capacity.
    turbineShare_ = turbine.flowCapacity / capacity;
    constexpr double kExponent = (constants::kGammaExhaust - 1.0) / constants::kGammaExhaust;
    const double expansion = 1.0 - std::pow(inletPressure / outletPressure_Pa, -kExponent);
    const double idealWork = constants::kCpExhaust_J_kgK * inletTemperature * expansion;
    double turbinePower = 0.0;
    if (idealWork > 0.0) {
        const double bladeSpeed = shaftSpeed_rad_s_ * turbine.wheelDiameter_m / 2.0;
        const double ratio = bladeSpeed / std::sqrt(2.0 * idealWork);
        turbinePower =
            exhaustFlow_kg_s * turbineShare_ * idealWork * boost::turbineEfficiency(ratio, turbine);
    }
    const double rise = inletPressure - outletPressure_Pa;
    turbinePressureRise_Pa_ += dt * (rise - turbinePressureRise_Pa_) / boost::kTurbinePressureLag_s;

    const CompressorParameters& compressor = p.compressor;
    const double density =
        kAmbientPressure_Pa / (constants::kGasConstantAir_J_kgK * kAmbientTemperature_K);
    const double tipSpeed = shaftSpeed_rad_s_ * compressor.wheelDiameter_m / 2.0;
    const double velocity = compressorFlow_kg_s_ / (density * compressor.inletArea_m2());
    const double work = boost::compressorWork_J_kg(tipSpeed, velocity, compressor);
    const double compressorPower = std::abs(compressorFlow_kg_s_) * work;
    // J dw/dt = (eta_m P_t - P_c) / w - friction (research.md §5.3)
    const double torque = (p.mechanicalEfficiency * turbinePower - compressorPower) /
                              std::max(shaftSpeed_rad_s_, boost::kMinTurbineSpeed_rad_s) -
                          p.shaftFriction_Nms * shaftSpeed_rad_s_;
    shaftSpeed_rad_s_ = std::max(0.0, shaftSpeed_rad_s_ + dt * torque / p.shaftInertia_kgm2);

    // §5.1 outlet temperature, then the intercooler (§5.4): T = T2 - eps (T2 - T_amb).
    const double heating = compressorFlow_kg_s_ > 0.0 ? work / constants::kCpAir_J_kgK : 0.0;
    const double target = kAmbientTemperature_K + (1.0 - p.intercoolerEffectiveness) * heating;
    chargeTemperature_K_ += dt * (target - chargeTemperature_K_) / p.chargeTemperatureLag_s;
}

} // namespace simcore
