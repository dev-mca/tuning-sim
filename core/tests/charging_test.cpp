// Turbo building blocks and ECU protection (research.md §5, §3.3). The dynamics are compared
// with the lab in golden_test.cpp.

#include "domain/boost/turbocharger.hpp"
#include "domain/common/units.hpp"
#include "domain/engine/engine_simulation.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace simcore;

namespace {

const EngineDefinition& turboEngine() {
    static const EngineDefinition definition = test::loadEngine("i6_30_turbo").definition;
    return definition;
}

/// Full throttle at a held speed (the load cancels the engine torque of the last step).
SimulationState holdAtFullThrottle(EngineSimulation& simulation, double speed_rpm, int steps) {
    SimulationState state{};
    double load = 0.0;
    for (int i = 0; i < steps; ++i) {
        simulation.setSpeed_rad_s(units::rpmToRadS(speed_rpm));
        state = simulation.step(1.0, load);
        load = state.engine.brakeTorque_Nm;
    }
    return state;
}

} // namespace

TEST_CASE("compressor head falls from the peak to zero at choke") {
    const CompressorParameters& compressor = turboEngine().charging->compressor;
    constexpr double kTipSpeed = 350.0;
    const auto head = [&](double flowCoefficient) {
        return boost::compressorHead_J_kg(kTipSpeed, flowCoefficient * kTipSpeed, compressor);
    };
    CHECK(head(compressor.peakFlowCoefficient) ==
          doctest::Approx(compressor.headCoefficient * kTipSpeed * kTipSpeed));
    CHECK(head(compressor.chokeFlowCoefficient) == doctest::Approx(0.0));
    CHECK(head(0.5 * compressor.peakFlowCoefficient) < head(compressor.peakFlowCoefficient));
}

TEST_CASE("the turbine turns exhaust flow into back pressure") {
    CHECK(boost::turbineInletPressure_Pa(0.0, 1100.0, 1.05e5, 3.2e-5) == doctest::Approx(1.05e5));
    CHECK(boost::turbineInletPressure_Pa(0.15, 1100.0, 1.05e5, 3.2e-5) >
          boost::turbineInletPressure_Pa(0.05, 1100.0, 1.05e5, 3.2e-5));
}

TEST_CASE("the overboost cut stops the fuel") {
    Tune tune = Tune::fromTables(turboEngine().tables);
    tune.boost.overboostCut_Pa = 1.4e5; // below the 1.75 bar target
    EngineSimulation simulation(turboEngine(), tune);
    bool cut = false;
    double load = 0.0;
    for (int i = 0; i < 3000; ++i) {
        simulation.setSpeed_rad_s(units::rpmToRadS(4000.0));
        const SimulationState state = simulation.step(1.0, load);
        load = state.engine.brakeTorque_Nm;
        cut = cut || state.command.fuelCut;
    }
    CHECK(cut);
}

TEST_CASE("knock control takes ignition back, without it the engine knocks") {
    const auto run = [](bool controlEnabled) {
        Tune tune = Tune::fromTables(turboEngine().tables);
        tune.ignition = tune.ignition.withOffset(8.0);
        tune.knock.controlEnabled = controlEnabled;
        EngineSimulation simulation(turboEngine(), tune);
        return holdAtFullThrottle(simulation, 4000.0, 3000);
    };
    const SimulationState knocking = run(false);
    const SimulationState protectedEngine = run(true);
    CHECK(knocking.knockIndex > 1.0);
    CHECK(knocking.command.knockRetard_deg == 0.0);
    CHECK(protectedEngine.command.knockRetard_deg > 3.0);
    CHECK(protectedEngine.knockIndex < knocking.knockIndex);
}

TEST_CASE("boost and knock settings outside of their range are rejected") {
    CHECK(validateBoostSettings({}).empty());
    BoostSettings boost;
    boost.overboostCut_Pa = 1.0e5;
    CHECK_FALSE(validateBoostSettings(boost).empty());
    CHECK(validateKnockSettings({}).empty());
    CHECK_FALSE(validateKnockSettings({true, 130.0}).empty());
}
