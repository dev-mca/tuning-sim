#include "domain/engine/engine_simulation.hpp"

#include "domain/common/constants.hpp"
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
           definition.revLimitHysteresis_rad_s, definition.overrunCut, timeStep_s),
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
    pendingCommand_ = ecu_.update(speed_rad_s_, manifoldPressure_Pa_, manifoldTemperature_K_,
                                  throttle, upstreamPressure);
    if (charger_) {
        charger_->updateValves(pendingCommand_.wastegateDuty, ecu_.tune().boost.blowOff,
                               manifoldPressure_Pa_, speed_rad_s_, dt);
    }
    integrateManifold(throttle, dt);
    const double turbineRise = charger_ ? charger_->turbinePressureRise_Pa() : 0.0;
    pendingOutputs_ = model_.evaluate({speed_rad_s_, manifoldPressure_Pa_, manifoldTemperature_K_,
                                       pendingCommand_.fuelMassPerCycle_kg,
                                       pendingCommand_.ignition_deg, pendingCommand_.sparkCut,
                                       turbineRise, charger_ ? charger_->driveTorque_Nm() : 0.0,
                                       ecu_.tune().knock.octane_RON, knock_.index()});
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
            supercharger_ ? std::optional(supercharger_->state()) : std::nullopt};
}

void EngineSimulation::updateCatalyst(const EngineOutputs& outputs, double dt) noexcept {
    // First-order lag towards exhaust temperature plus afterburn heat (research.md §2.10a).
    const double target = outputs.exhaustTemperature_K + outputs.afterburnTemperatureRise_K;
    const double timeConstant = definition_.afterburn.catalystTimeConstant_s;
    catalystTemperature_K_ =
        catalystTemperature_K_ + dt * (target - catalystTemperature_K_) / timeConstant;
}

void EngineSimulation::integrateManifold(double throttle, double dt) noexcept {
    const IntakeParameters& intakeParameters = definition_.intake;
    const double area = intake::throttleArea_m2(throttle, intakeParameters);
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
