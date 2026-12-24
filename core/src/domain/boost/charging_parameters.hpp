#pragma once

// Data of the charging system (shared/engines/<id>.json, block "charging"), SI units.
// Port of lab charging_parameters.py; the model is in domain/boost/turbocharger.

#include <numbers>
#include <optional>

namespace simcore {

/// What happens with the charge air when the throttle shuts (research.md §5.4).
enum class BlowOffType { Atmospheric, Recirculating, None };

/// Dimensionless radial compressor (ADR 0016); u = tip speed, c = mean inlet velocity.
struct CompressorParameters {
    double wheelDiameter_m;
    double peakFlowCoefficient;  // c/u with the highest pressure; left of it it surges
    double chokeFlowCoefficient; // c/u where the pressure rise has dropped to zero
    double headCoefficient;      // isentropic head / u^2 at the peak
    double shutoffHeadCoefficient;
    double workCoefficient; // Euler work / u^2 = workCoefficient - workSlope c/u
    double workSlope;

    [[nodiscard]] double inletArea_m2() const noexcept {
        return std::numbers::pi / 4.0 * wheelDiameter_m * wheelDiameter_m;
    }
};

struct TurbineParameters {
    double wheelDiameter_m;
    double flowCapacity; // k_t in mdot sqrt(T3) = k_t sqrt(p3^2 - p4^2), kg sqrt(K) / (s Pa)
    double peakEfficiency;
    double optimalBladeSpeedRatio;
    double wastegateCapacity; // same as flowCapacity for the fully open wastegate
    double afterburnShare;    // afterburn heat (§2.10a) released before the turbine
};

struct ChargingParameters {
    CompressorParameters compressor;
    TurbineParameters turbine;
    double shaftInertia_kgm2;
    double shaftFriction_Nms;
    double mechanicalEfficiency;
    double initialShaftSpeed_rad_s;
    double chargeVolume_m3;
    double ductArea_m2;
    double ductLength_m;
    double intercoolerEffectiveness;
    double intercoolerLossCoefficient; // pressure loss = k mdot^2
    double chargeTemperatureLag_s;
    double wastegateSpring_Pa; // gauge pressure at which the wastegate starts to open
    double wastegateSpan_Pa;
    double wastegateLag_s;
    double blowOffArea_m2;
    double blowOffDischargeCoefficient;
    double blowOffOpening_Pa; // pressure difference charge pipe - manifold
    double blowOffClosingGauge_Pa;
    double blowOffLag_s;
};

enum class SuperchargerType { Roots, Screw, Centrifugal };

/// Roots or twin-screw blower (research.md §5.5).
struct DisplacementParameters {
    double volumePerRevolution_m3;
    double volumetricEfficiency; // filled share of the swept volume without pressure rise
    double leakage_kg_sPa;       // flow back through the rotor gaps per pascal of pressure rise
    double isentropicEfficiency; // 0.5-0.6 Roots (no internal compression), 0.65-0.75 screw
    int lobesPerRotor;           // only for the sound: two rotors give 2 z pulses per turn
};

struct SuperchargerParameters {
    SuperchargerType type;
    std::optional<DisplacementParameters> displacement; // set for Roots and Screw
    std::optional<CompressorParameters> compressor;     // set for Centrifugal
    double beltRatio;         // stock pulley: input shaft speed / crank speed
    double internalGearRatio; // rotor speed / input shaft speed (step-up gear, otherwise 1)
    double driveEfficiency;
    double dragTorque_Nm; // crank torque that belt and bearings always cost
    double chargeVolume_m3;
    double ductArea_m2;
    double ductLength_m;
    double intercoolerEffectiveness;
    double intercoolerLossCoefficient;
    double chargeTemperatureLag_s;
    double bypassArea_m2;
    double bypassDischargeCoefficient;
    double bypassOpening_Pa; // pressure drop across the throttle that starts to open the valve
    double bypassSpan_Pa;
    double bypassLag_s;
};

} // namespace simcore
