#include "app/engine_acoustics.hpp"

#include "domain/common/constants.hpp"
#include "domain/common/units.hpp"
#include "domain/engine/engine_model.hpp"

#include <algorithm>
#include <cstddef>
#include <numbers>

namespace simcore {

acoustic::LayoutSpec exhaustLayout(const EngineDefinition& definition) {
    const ExhaustGeometry& exhaust = definition.exhaustGeometry;
    acoustic::LayoutSpec layout{definition.name, {}, {}, exhaust.mergeGroups, {}};

    std::vector<int> groupOfCylinder(exhaust.primaryLength_m.size(), 0);
    for (std::size_t group = 0; group < exhaust.collectorGroups.size(); ++group) {
        for (const int cylinder : exhaust.collectorGroups[group]) {
            groupOfCylinder[static_cast<std::size_t>(cylinder - 1)] = static_cast<int>(group);
        }
    }
    for (std::size_t cylinder = 0; cylinder < exhaust.primaryLength_m.size(); ++cylinder) {
        layout.cylinders.push_back({definition.firingAngles_deg[cylinder],
                                    {exhaust.primaryLength_m[cylinder], exhaust.primaryDiameter_m,
                                     acoustic::kHotSoundSpeed_m_s},
                                    groupOfCylinder[cylinder]});
    }
    const std::size_t groups = exhaust.collectorGroups.size();
    for (std::size_t group = 0; group < groups; ++group) {
        // Spread separate outlets from left to right; a single outlet sits in the middle.
        const float pan =
            groups < 2
                ? 0.0F
                : kOutletPanSpread *
                      (2.0F * static_cast<float>(group) / static_cast<float>(groups - 1) - 1.0F);
        layout.groups.push_back({{exhaust.collectorLength_m, exhaust.collectorDiameter_m,
                                  acoustic::kWarmSoundSpeed_m_s},
                                 exhaust.mergeGroups ? 0.0F : pan});
    }
    layout.mergedPipe = {exhaust.tailpipeLength_m, exhaust.tailpipeDiameter_m,
                         acoustic::kCoolSoundSpeed_m_s};
    const ExhaustPulseShapes& pulses = definition.exhaustPulses;
    layout.pulseShapes = {pulses.duration_deg, {}, pulses.loadBins, pulses.points, pulses.values};
    for (const double speed_rad_s : pulses.speedBins_rad_s) {
        layout.pulseShapes.speedBins_rpm.push_back(units::radSToRpm(speed_rad_s));
    }
    return layout;
}

void applyExhaustSystem(const ExhaustSystem& system, acoustic::AcousticParams& params) noexcept {
    params.silencers.front = system.frontSilencer ? kFrontSilencerAreaRatio : 1.0F;
    // The honeycomb of a catalyst damps mainly high frequencies.
    if (system.catalyst == CatalystType::Sport) {
        params.exhaustLevel *= 1.02;
        params.exhaustPresence += 0.2;
        params.exhaustTone *= 1.1;
    } else if (system.catalyst == CatalystType::None) {
        params.exhaustLevel *= 1.05;
        params.exhaustPresence += 0.5;
        params.exhaustTone *= 1.25;
    }
    if (system.rearMuffler == RearMufflerType::Chamber) {
        params.silencers.rear = kChamberMufflerAreaRatio;
        params.exhaustTone *= 0.85;
    } else if (system.rearMuffler == RearMufflerType::Straight) {
        params.exhaustPresence += 1.5;
        params.exhaustTone *= 1.3;
    }
}

double catalystHotness(double catalystTemperature_K) noexcept {
    return std::clamp((catalystTemperature_K - kPopLightOff_K) / (kPopFullyHot_K - kPopLightOff_K),
                      0.0, 1.0);
}

acoustic::AcousticParams acousticParams(const SimulationState& state,
                                        const EngineDefinition& definition, BlowOffType blowOff,
                                        const std::optional<ExhaustSettings>& exhaust) noexcept {
    // Reference: a cylinder set completely filled at ambient conditions (VE = 1, §2.2).
    const double fullCharge_kg =
        airDensity_kg_m3(constants::kAmbientPressure_Pa, constants::kAmbientTemperature_K) *
        definition.displacement_m3();
    acoustic::AcousticParams params;
    params.speed_rad_s = state.speed_rad_s;
    params.chargeRatio =
        fullCharge_kg > 0.0 ? state.engine.airMassPerCycle_kg / fullCharge_kg : 0.0;
    params.ignitionRetard_deg =
        std::max(0.0, state.engine.ignitionMbt_deg - state.command.ignition_deg);
    params.lambda = state.engine.lambdaActual;
    // Spark cut (2-step) burns nothing in the cylinder either: only pumping pulses remain.
    params.fuelCut = state.command.fuelCut || state.command.sparkCut;
    // Pops need fuel in overrun or a spark-cutting 2-step, late or no combustion in the
    // cylinder and a hot exhaust (research.md §2.10a, §3.4, §6.7).
    const bool flatShift = state.command.flatShiftActive;
    if (state.command.overrunFueling || state.command.launchActive || flatShift) {
        params.afterburnRate = (flatShift ? kFlatShiftEventShare : kAfterburnEventShare) *
                               state.engine.lateCombustionFraction *
                               catalystHotness(state.catalystTemperature_K);
        params.afterburnStrength = flatShift ? kFlatShiftBangStrength : 0.0;
    }
    params.manifoldPressureRatio = state.manifoldPressure_Pa / constants::kAmbientPressure_Pa;
    if (exhaust) {
        params.primaryScale =
            exhaust->primaryLength_m / definition.exhaustGeometry.meanPrimaryLength_m();
        params.gasDynamicPulses = exhaust->pulseModel == PulseModel::GasDynamics;
        applyExhaustSystem(exhaust->system, params);
    }
    if (state.charging) {
        const ChargingState& charging = *state.charging;
        params.turbo = true;
        params.compressorSpeed_rad_s = charging.shaftSpeed_rad_s;
        params.compressorPressureRatio = charging.compressorPressureRatio;
        params.compressorFlow_kg_s = charging.compressorFlow_kg_s;
        params.blowOffFlow_kg_s = charging.blowOffFlow_kg_s;
        params.blowOffToAtmosphere = blowOff == BlowOffType::Atmospheric;
    }
    if (state.supercharger && definition.supercharger) {
        const SuperchargerState& supercharger = *state.supercharger;
        params.supercharged = true;
        if (const auto& blower = definition.supercharger->displacement) {
            // Two rotors with z lobes deliver 2 z pulses per turn (research.md §6.6).
            params.blowerPulse_Hz =
                2.0 * blower->lobesPerRotor * supercharger.speed_rad_s / (2.0 * std::numbers::pi);
            params.blowerPressureRatio = supercharger.pressureRatio;
        } else {
            params.compressorSpeed_rad_s = supercharger.speed_rad_s;
            params.compressorPressureRatio = supercharger.pressureRatio;
            params.compressorFlow_kg_s = supercharger.flow_kg_s;
        }
    }
    return params;
}

} // namespace simcore
