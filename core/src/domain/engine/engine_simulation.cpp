#include "domain/engine/engine_simulation.hpp"

#include "domain/common/constants.hpp"
#include "domain/common/units.hpp"
#include "domain/engine/intake.hpp"

#include <algorithm>
#include <utility>

namespace simcore {

EngineSimulation::EngineSimulation(const EngineDefinition& definition, std::optional<Tune> tune,
                                   const Table2D* trueVe, std::optional<double> initialSpeed_rad_s,
                                   double timeStep_s)
    : definition_(definition), model_(definition, trueVe),
      ecu_(tune ? std::move(*tune) : Tune::fromTables(definition.tables),
           definition.displacement_m3(), definition.revLimit_rad_s,
           definition.revLimitHysteresis_rad_s, definition.overrunCut,
           WarmUpControl(definition.coldStart, definition.idleSpeed_rad_s), timeStep_s),
      timeStep_s_(timeStep_s),
      speed_rad_s_(initialSpeed_rad_s.value_or(definition.idleSpeed_rad_s)),
      manifoldPressure_Pa_(constants::kAmbientPressure_Pa),
      manifoldTemperature_K_(constants::kAmbientTemperature_K),
      catalystTemperature_K_(definition.afterburn.catalystInitial_K),
      knock_(definition.knock.scale_deg) {
    if (definition.charging) {
        auto turbocharger = std::make_unique<Turbocharger>(*definition.charging);
        turbocharger_ = turbocharger.get();
        charger_ = std::move(turbocharger);
    } else if (definition.supercharger) {
        auto supercharger = std::make_unique<Supercharger>(*definition.supercharger);
        supercharger_ = supercharger.get();
        charger_ = std::move(supercharger);
    }
}

SimulationState EngineSimulation::step(double throttle, double loadTorque_Nm) noexcept {
    static_cast<void>(prepare(throttle));
    return finish(loadTorque_Nm);
}

const EngineOutputs& EngineSimulation::prepare(double throttle) noexcept {
    const double dt = timeStep_s_;
    pendingThrottle_ = throttle;
    double upstreamPressure = constants::kAmbientPressure_Pa;
    if (charger_) {
        upstreamPressure = charger_->boostPressure_Pa();
        manifoldTemperature_K_ = charger_->chargeTemperature_K();
    }
    ecu_.observeTemperatures(engineTemperature_K_, catalystTemperature_K_);
    pendingCommand_ = ecu_.update(speed_rad_s_, manifoldPressure_Pa_, manifoldTemperature_K_,
                                  throttle, upstreamPressure);
    if (charger_) {
        charger_->updateValves(pendingCommand_.wastegateDuty, ecu_.tune().boost.blowOff,
                               manifoldPressure_Pa_, speed_rad_s_, dt);
    }
    integrateManifold(throttle, pendingCommand_.idleAir, dt);
    const double turbineRise = charger_ ? charger_->turbinePressureRise_Pa() : 0.0;
    pendingOutputs_ = model_.evaluate(
        {speed_rad_s_, manifoldPressure_Pa_, manifoldTemperature_K_,
         pendingCommand_.fuelMassPerCycle_kg, pendingCommand_.ignition_deg,
         pendingCommand_.sparkCut, turbineRise, charger_ ? charger_->driveTorque_Nm() : 0.0,
         ecu_.tune().knock.octane_RON, knock_.index(), engineTemperature_K_});
    knock_.update(pendingOutputs_.knockExcess_deg, dt);
    ecu_.observeKnock(knock_.index());
    if (charger_) {
        charger_->updateShaft(pendingOutputs_.airMassFlow_kg_s + pendingOutputs_.fuelMassFlow_kg_s,
                              pendingOutputs_.exhaustTemperature_K,
                              pendingOutputs_.afterburnTemperatureRise_K,
                              pendingOutputs_.exhaustPressure_Pa - turbineRise, dt);
    }
    return pendingOutputs_;
}

SimulationState EngineSimulation::finish(double loadTorque_Nm) noexcept {
    const double dt = timeStep_s_;
    // Semi-implicit Euler: new speed from the current torque balance.
    const double acceleration =
        (pendingOutputs_.brakeTorque_Nm - loadTorque_Nm) / definition_.inertia_kgm2;
    speed_rad_s_ = std::max(0.0, speed_rad_s_ + dt * acceleration);
    updateCatalyst(pendingOutputs_, dt);
    updateEngineTemperature(pendingOutputs_, dt);
    time_s_ += dt;
    return {time_s_,
            speed_rad_s_,
            manifoldPressure_Pa_,
            pendingThrottle_,
            loadTorque_Nm,
            pendingCommand_,
            pendingOutputs_,
            catalystTemperature_K_,
            manifoldTemperature_K_,
            knock_.index(),
            turbocharger_ ? std::optional(turbocharger_->state()) : std::nullopt,
            supercharger_ ? std::optional(supercharger_->state()) : std::nullopt,
            engineTemperature_K_};
}

void EngineSimulation::restart(bool cold) noexcept {
    engineTemperature_K_ =
        cold ? constants::kAmbientTemperature_K : constants::kWarmEngineTemperature_K;
    catalystTemperature_K_ =
        cold ? constants::kAmbientTemperature_K : definition_.afterburn.catalystInitial_K;
    manifoldPressure_Pa_ = constants::kAmbientPressure_Pa;
    speed_rad_s_ = units::rpmToRadS(kStarterSpeed_rpm);
    ecu_.restart(cold);
}

void EngineSimulation::updateEngineTemperature(const EngineOutputs& outputs, double dt) noexcept {
    // The wall heat of the combustion warms the engine; the thermostat holds the end (§2.10b).
    const double heat_W = definition_.combustion.coolingFraction * outputs.fuelMassFlow_kg_s *
                          constants::kLowerHeatingValueGasoline_J_kg;
    engineTemperature_K_ =
        std::min(constants::kWarmEngineTemperature_K,
                 engineTemperature_K_ + dt * heat_W / definition_.thermal.heatCapacity_J_per_K);
}

void EngineSimulation::updateCatalyst(const EngineOutputs& outputs, double dt) noexcept {
    // First-order lag towards exhaust temperature plus afterburn heat (research.md §2.10a).
    const double target = outputs.exhaustTemperature_K + outputs.afterburnTemperatureRise_K;
    const double timeConstant = definition_.afterburn.catalystTimeConstant_s;
    // Little gas carries little heat: the catalyst follows slowly at idle (§2.10a).
    const double flow = outputs.airMassFlow_kg_s + outputs.fuelMassFlow_kg_s;
    const double flowFactor = flow / (flow + definition_.thermal.catalystFlowScale_kg_s);
    catalystTemperature_K_ =
        catalystTemperature_K_ + dt * (target - catalystTemperature_K_) / timeConstant * flowFactor;
}

void EngineSimulation::integrateManifold(double throttle, double idleAir, double dt) noexcept {
    const IntakeParameters& intakeParameters = definition_.intake;
    const double idleValve_m2 =
        definition_.coldStart.idleAirFactor * intakeParameters.throttleLeakArea_m2;
    const double area =
        intake::throttleArea_m2(throttle, intakeParameters) + idleAir * idleValve_m2;
    const double subDt = dt / kManifoldSubsteps;
    double pressure = manifoldPressure_Pa_;
    double upstreamPressure = constants::kAmbientPressure_Pa;
    double upstreamTemperature = constants::kAmbientTemperature_K;
    for (int substep = 0; substep < kManifoldSubsteps; ++substep) {
        if (charger_) {
            upstreamPressure = charger_->boostPressure_Pa();
            upstreamTemperature = charger_->chargeTemperature_K();
        }
        const double throttleFlow =
            intake::orificeMassFlow_kg_s(area, intakeParameters.throttleDischargeCoefficient,
                                         upstreamPressure, upstreamTemperature, pressure);
        const double cylinderFlow =
            model_.airMassFlow_kg_s(speed_rad_s_, pressure, manifoldTemperature_K_);
        const double derivative = intake::manifoldPressureDerivative_Pa_s(
            throttleFlow, cylinderFlow, manifoldTemperature_K_, intakeParameters.manifoldVolume_m3);
        pressure = std::max(kMinManifoldPressure_Pa, pressure + subDt * derivative);
        if (charger_) {
            charger_->integrateAirPath(throttleFlow, subDt);
        }
    }
    manifoldPressure_Pa_ = pressure;
}

} // namespace simcore
