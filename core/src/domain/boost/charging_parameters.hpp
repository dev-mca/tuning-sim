#pragma once

// Data of the charging system (shared/engines/<id>.json, block "charging"), SI units.
// Port of lab charging_parameters.py; the model is in domain/boost/turbocharger.

#include <numbers>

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

} // namespace simcore
