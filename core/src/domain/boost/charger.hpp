#pragma once

// What EngineSimulation needs from any charging system (ADR 0017), like a Java interface:
// Turbocharger and Supercharger implement it, the engine model does not know which one runs.
//
// One time step: updateValves, then integrateAirPath once per manifold substep, then updateShaft.

#include "domain/boost/charging_parameters.hpp"

namespace simcore {

class Charger {
public:
    virtual ~Charger() = default;
    Charger(const Charger&) = delete;
    Charger& operator=(const Charger&) = delete;

    /// Actuators and, for a belt drive, the rotor speed; once per time step.
    virtual void updateValves(double wastegateDuty, BlowOffType blowOff, double manifoldPressure_Pa,
                              double engineSpeed_rad_s, double dt) noexcept = 0;
    /// One substep: flow through the charger and pressure of the charge volume.
    virtual void integrateAirPath(double throttleFlow_kg_s, double subDt) noexcept = 0;
    /// Drive power and charge temperature, once per time step.
    virtual void updateShaft(double exhaustFlow_kg_s, double exhaustTemperature_K,
                             double afterburnRise_K, double outletPressure_Pa,
                             double dt) noexcept = 0;

    /// Absolute pressure in front of the throttle.
    [[nodiscard]] virtual double boostPressure_Pa() const noexcept = 0;
    [[nodiscard]] virtual double chargeTemperature_K() const noexcept = 0;
    /// Extra exhaust back pressure in front of a turbine; 0 without one.
    [[nodiscard]] virtual double turbinePressureRise_Pa() const noexcept = 0;
    /// Torque a belt drive takes from the crankshaft; 0 for a turbo.
    [[nodiscard]] virtual double driveTorque_Nm() const noexcept = 0;

protected:
    Charger() = default;
};

} // namespace simcore
