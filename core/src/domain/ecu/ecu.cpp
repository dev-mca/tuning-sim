#include "domain/ecu/ecu.hpp"

#include "domain/common/constants.hpp"
#include "domain/engine/engine_model.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace simcore {

Ecu::Ecu(Tune tune, double displacement_m3, double revLimit_rad_s, double revLimitHysteresis_rad_s,
         OverrunCutParameters overrunCut, WarmUpControl warmUp, double timeStep_s)
    : tune_(std::move(tune)), displacement_m3_(displacement_m3), revLimit_rad_s_(revLimit_rad_s),
      revResume_rad_s_(revLimit_rad_s - revLimitHysteresis_rad_s),
      revLimitHysteresis_rad_s_(revLimitHysteresis_rad_s), overrun_(overrunCut), warmUp_(warmUp),
      timeStep_s_(timeStep_s) {}

std::string validateOverrunSettings(const OverrunSettings& settings) {
    if (!(settings.retard_deg >= 0.0 && settings.retard_deg <= kMaxOverrunRetard_deg)) {
        return "overrun retard must be 0..60 deg";
    }
    if (!(settings.enrichment >= 0.0 && settings.enrichment <= kMaxOverrunEnrichment)) {
        return "overrun enrichment must be 0..50 %";
    }
    return {};
}

std::string validateLaunchSettings(const LaunchSettings& settings) {
    const double launch_rpm = units::radSToRpm(settings.launchSpeed_rad_s);
    if (!(launch_rpm >= kMinLaunch_rpm && launch_rpm <= kMaxLaunch_rpm)) {
        return "launch speed must be 2000..6500 1/min";
    }
    if (!(settings.retard_deg >= 0.0 && settings.retard_deg <= kMaxLaunchRetard_deg)) {
        return "launch retard must be 0..30 deg";
    }
    return {};
}

std::string validateBoostSettings(const BoostSettings& settings) {
    const auto inRange = [](double value, double max) { return value >= 0.0 && value <= max; };
    if (!inRange(settings.kp_per_Pa, kMaxBoostKp_per_Pa) ||
        !inRange(settings.ki_per_Pas, kMaxBoostKi_per_Pas) ||
        !inRange(settings.kd_s_per_Pa, kMaxBoostKd_s_per_Pa)) {
        return "boost gains must be kp 0..10 %/kPa, ki 0..100 %/kPa/s, kd 0..1 % s/kPa";
    }
    if (!(settings.overboostCut_Pa >= kMinOverboostCut_Pa &&
          settings.overboostCut_Pa <= kMaxOverboostCut_Pa)) {
        return "overboost cut must be 110..350 kPa absolute";
    }
    return {};
}

std::string validateKnockSettings(const KnockSettings& settings) {
    if (!(settings.octane_RON >= kMinOctane_RON && settings.octane_RON <= kMaxOctane_RON)) {
        return "octane must be 85..115 RON";
    }
    return {};
}

void Ecu::observeKnock(double knockIndex) noexcept {
    if (!tune_.knock.controlEnabled) {
        knockRetard_deg_ = 0.0;
        return;
    }
    knockPause_s_ = std::max(0.0, knockPause_s_ - timeStep_s_);
    if (knockIndex > 0.0) {
        if (knockPause_s_ <= 0.0) {
            knockRetard_deg_ =
                std::min(kMaxKnockRetard_deg, knockRetard_deg_ + kKnockRetardStep_deg);
            knockPause_s_ = kKnockEventInterval_s;
        }
    } else {
        knockRetard_deg_ = std::max(0.0, knockRetard_deg_ - kKnockRecovery_deg_per_s * timeStep_s_);
    }
}

Ecu::BoostCommand Ecu::updateBoost(double speed_rad_s, double throttle,
                                   double boostPressure_Pa) noexcept {
    // Boost target and wastegate duty: open-loop table plus PID trim (research.md §3.3).
    if (!tune_.boostTarget || !tune_.wastegateDuty) {
        return {constants::kAmbientPressure_Pa, 0.0};
    }
    const BoostSettings& settings = tune_.boost;
    const double target = tune_.boostTarget->lookup(speed_rad_s, throttle);
    const double rate = (boostPressure_Pa - previousBoost_Pa_) / timeStep_s_;
    previousBoost_Pa_ = boostPressure_Pa;
    if (target < constants::kAmbientPressure_Pa + kBoostActiveMargin_Pa) {
        boostIntegral_ = 0.0;
        return {target, 0.0};
    }
    double duty = tune_.wastegateDuty->lookup(speed_rad_s, target);
    if (settings.closedLoop) {
        const double error = target - boostPressure_Pa;
        if (std::abs(error) < kBoostIntegratorWindow_Pa) {
            const double integral = boostIntegral_ + settings.ki_per_Pas * error * timeStep_s_;
            boostIntegral_ =
                std::min(std::max(integral, -kBoostIntegratorLimit), kBoostIntegratorLimit);
        } else {
            boostIntegral_ = 0.0;
        }
        // Derivative on the measurement: a jump of the target must not kick (§9).
        duty = duty + settings.kp_per_Pa * error + boostIntegral_ - settings.kd_s_per_Pa * rate;
    }
    return {target, std::min(std::max(duty, 0.0), 1.0)};
}

EcuCommand Ecu::update(double speed_rad_s, double manifoldPressure_Pa, double intakeTemperature_K,
                       double throttle, double boostPressure_Pa) noexcept {
    updateRevLimiter(speed_rad_s);
    updateOverrun(speed_rad_s, throttle);
    const bool throttleClosed = throttle <= overrun_.closedThrottle;
    warmUp_.update(speed_rad_s, throttleClosed, engineTemperature_K_, catalystTemperature_K_,
                   timeStep_s_);
    const bool launchActive = updateLaunch(speed_rad_s, throttle);
    // Flat shift: keep the throttle open during an upshift, the spark cut keeps the engine from
    // flaring up while the clutch is open (research.md §3.4).
    const bool flatShiftActive =
        tune_.launch.flatShift && shiftCutRequest_ && throttle > overrun_.closedThrottle;
    const OverrunSettings& overrun = tune_.overrun;
    const double lambdaTarget = tune_.lambdaTarget.lookup(speed_rad_s, manifoldPressure_Pa);
    double ignition_deg = tune_.ignition.lookup(speed_rad_s, manifoldPressure_Pa);
    const BoostCommand boost = updateBoost(speed_rad_s, throttle, boostPressure_Pa);
    if (tune_.iatCorrection) {
        ignition_deg =
            ignition_deg + tune_.iatCorrection->lookup(intakeTemperature_K, manifoldPressure_Pa);
    }
    ignition_deg = ignition_deg - knockRetard_deg_;
    const bool overboost = boostPressure_Pa > tune_.boost.overboostCut_Pa;
    if (limiterCut_ || overboost || (inOverrun_ && overrun.fuelCut)) {
        return {0.0,
                ignition_deg,
                lambdaTarget,
                true,
                false,
                false,
                false,
                false,
                boost.target_Pa,
                boost.duty,
                knockRetard_deg_,
                warmUp_.idleAir(),
                warmUp_.idleTarget_rad_s(),
                warmUp_.catalystHeating()};
    }
    ignition_deg = ignition_deg - warmUp_.ignitionRetard_deg(throttleClosed);
    if (inOverrun_) {
        ignition_deg = ignition_deg - overrun.retard_deg;
    }
    if (launchActive) {
        ignition_deg = ignition_deg - tune_.launch.retard_deg;
    }
    // §2.2 + §2.4: the ECU's belief of the air mass, then fuel for the target lambda.
    const double believedVe = tune_.ve.lookup(speed_rad_s, manifoldPressure_Pa);
    const double believedAirPerCycle =
        believedVe * airDensity_kg_m3(manifoldPressure_Pa, intakeTemperature_K) * displacement_m3_;
    double fuelPerCycle = believedAirPerCycle / (lambdaTarget * constants::kAfrStoichGasoline);
    if (inOverrun_) {
        fuelPerCycle = fuelPerCycle * (1.0 + overrun.enrichment);
    }
    return {fuelPerCycle,
            ignition_deg,
            lambdaTarget,
            false,
            inOverrun_,
            launchActive,
            (launchActive && launchCut_) || flatShiftActive,
            flatShiftActive,
            boost.target_Pa,
            boost.duty,
            knockRetard_deg_,
            warmUp_.idleAir(),
            warmUp_.idleTarget_rad_s(),
            warmUp_.catalystHeating()};
}

bool Ecu::updateLaunch(double speed_rad_s, double throttle) noexcept {
    // Launch limiter: spark cut with the same hysteresis as the rev limiter.
    const LaunchSettings& launch = tune_.launch;
    const bool active = launch.enabled && launchSwitch_ && throttle > overrun_.closedThrottle;
    if (!active || speed_rad_s < launch.launchSpeed_rad_s - revLimitHysteresis_rad_s_) {
        launchCut_ = false;
    } else if (speed_rad_s > launch.launchSpeed_rad_s) {
        launchCut_ = true;
    }
    return active;
}

void Ecu::updateRevLimiter(double speed_rad_s) noexcept {
    // Hysteresis: cut above the limit, resume only below limit - hysteresis.
    if (speed_rad_s > revLimit_rad_s_) {
        limiterCut_ = true;
    } else if (speed_rad_s < revResume_rad_s_) {
        limiterCut_ = false;
    }
}

void Ecu::updateOverrun(double speed_rad_s, double throttle) noexcept {
    // Overrun = coasting with closed throttle above enter speed; it ends below the exit speed
    // (before idle, so the engine catches itself) or when the throttle opens.
    const bool closed = throttle <= overrun_.closedThrottle;
    if (!closed || speed_rad_s < overrun_.exit_rad_s) {
        inOverrun_ = false;
    } else if (speed_rad_s > overrun_.enter_rad_s && !warmUp_.catalystHeating()) {
        // Cold air would cool the catalyst down again, and the raised idle is close to the
        // threshold: no overrun mode while the catalyst is heated (§3.6).
        inOverrun_ = true;
    }
}

} // namespace simcore
