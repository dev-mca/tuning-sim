#pragma once

// Fixed-step engine simulation: ECU + engine model + manifold + crank dynamics.
// Port of lab simulation.py (docs/plan.md §2.3, research.md §9):
// - manifold pressure: explicit Euler with substeps (stiff near wide-open throttle),
// - crank speed: semi-implicit Euler, J d(omega)/dt = T_e - T_load (research.md §2.11).

#include "domain/boost/supercharger.hpp"
#include "domain/boost/turbocharger.hpp"
#include "domain/ecu/ecu.hpp"
#include "domain/engine/engine_model.hpp"
#include "domain/engine/exhaust_settings.hpp"
#include "domain/engine/knock.hpp"

#include <algorithm>
#include <memory>
#include <optional>

namespace simcore {

inline constexpr double kDefaultTimeStep_s = 1.0e-3;
/// Near wide-open throttle the manifold time constant drops below 1 ms; 10 substeps of
/// 0.1 ms keep explicit Euler stable. Must match lab simulation.py for the golden file.
inline constexpr int kManifoldSubsteps = 10;
/// Speed at which the starter lets go; above the stall speed of the drivetrain.
inline constexpr double kStarterSpeed_rpm = 450.0;
inline constexpr double kMinManifoldPressure_Pa = 1.0e3;

struct SimulationState {
    double time_s;
    double speed_rad_s;
    double manifoldPressure_Pa;
    double throttle;
    double loadTorque_Nm;
    EcuCommand command;
    EngineOutputs engine;
    double catalystTemperature_K;
    double manifoldTemperature_K;
    double knockIndex;                     // 0 = no knock (research.md §4.3)
    std::optional<ChargingState> charging; // turbocharger; empty = none
    std::optional<SuperchargerState> supercharger;
    double engineTemperature_K = constants::kWarmEngineTemperature_K; // coolant (§2.10b)
};

class EngineSimulation {
public:
    /// Uses the engine's stock tune unless `tune` is given; idle speed unless a start speed is.
    explicit EngineSimulation(const EngineDefinition& definition,
                              std::optional<Tune> tune = std::nullopt,
                              const Table2D* trueVe = nullptr,
                              std::optional<double> initialSpeed_rad_s = std::nullopt,
                              double timeStep_s = kDefaultTimeStep_s);

    /// Advances by one time step with throttle 0..1 and the load (brake) torque.
    SimulationState step(double throttle, double loadTorque_Nm) noexcept;

    /// First half of a step: ECU, manifold and engine torque at the current speed. The
    /// drivetrain needs the engine torque before it knows the load (clutch) torque.
    const EngineOutputs& prepare(double throttle) noexcept;
    /// Second half: crank speed and catalyst with the given load torque.
    SimulationState finish(double loadTorque_Nm) noexcept;

    /// Clutch locking or the starter set the crank speed directly.
    void setSpeed_rad_s(double speed_rad_s) noexcept { speed_rad_s_ = std::max(0.0, speed_rad_s); }

    /// The starter turns the engine: cold (everything at ambient) or at running temperature.
    void restart(bool cold) noexcept;

    [[nodiscard]] double timeStep_s() const noexcept { return timeStep_s_; }
    [[nodiscard]] double speed_rad_s() const noexcept { return speed_rad_s_; }
    [[nodiscard]] const EngineDefinition& definition() const noexcept { return definition_; }
    [[nodiscard]] Ecu& ecu() noexcept { return ecu_; }
    [[nodiscard]] const Ecu& ecu() const noexcept { return ecu_; }
    /// Fits another exhaust manifold with this mean primary length (research.md §7.6a).
    void setPrimaryLength_m(double length_m) noexcept { model_.setPrimaryLength_m(length_m); }
    [[nodiscard]] double primaryLength_m() const noexcept { return model_.primaryLength_m(); }
    /// Fits other catalysts and silencers (research.md §2.8a).
    void setExhaustSystem(const ExhaustSystem& system) noexcept {
        model_.setExhaustRestriction(system.restriction());
    }
    /// Null without a belt-driven charger.
    [[nodiscard]] Supercharger* supercharger() noexcept { return supercharger_; }

private:
    void integrateManifold(double throttle, double idleAir, double dt) noexcept;
    void updateEngineTemperature(const EngineOutputs& outputs, double dt) noexcept;
    void updateCatalyst(const EngineOutputs& outputs, double dt) noexcept;

    EngineDefinition definition_;
    EngineModel model_;
    Ecu ecu_;
    double timeStep_s_;
    double time_s_ = 0.0;
    double speed_rad_s_;
    double manifoldPressure_Pa_;
    double manifoldTemperature_K_;
    double catalystTemperature_K_;
    double engineTemperature_K_ = constants::kWarmEngineTemperature_K;
    std::unique_ptr<Charger> charger_; // null = naturally aspirated
    // The same object by its real type (null if it is another one), for state and settings.
    const Turbocharger* turbocharger_ = nullptr;
    Supercharger* supercharger_ = nullptr;
    KnockDetector knock_;
    // Between prepare() and finish():
    double pendingThrottle_ = 0.0;
    EcuCommand pendingCommand_{};
    EngineOutputs pendingOutputs_{};
};

} // namespace simcore
