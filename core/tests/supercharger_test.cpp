// Belt-driven superchargers (research.md §5.5, §6.6). The dynamics are compared with the lab in
// golden_test.cpp.

#include "acoustic/acoustic_params.hpp"
#include "acoustic/charger_sound.hpp"
#include "acoustic/order_analysis.hpp"
#include "app/engine_acoustics.hpp"
#include "app/sound_sweep.hpp"
#include "domain/boost/supercharger.hpp"
#include "domain/common/units.hpp"
#include "domain/engine/engine_simulation.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace simcore;

namespace {

constexpr std::uint32_t kSampleRate = 48000;

SimulationState fullThrottle(EngineSimulation& simulation, double speed_rpm, int steps) {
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

TEST_CASE("belt ratios outside the possible range are refused") {
    CHECK(validateBeltRatio(kMinBeltRatio).empty());
    CHECK(validateBeltRatio(kMaxBeltRatio).empty());
    CHECK_FALSE(validateBeltRatio(0.99).empty());
    CHECK_FALSE(validateBeltRatio(3.51).empty());
    CHECK_FALSE(validateBeltRatio(std::numeric_limits<double>::quiet_NaN()).empty());
}

TEST_CASE("a standing supercharger moves nothing and has a finite drive torque") {
    const SuperchargerParameters parameters =
        *test::loadEngine("i6_30_roots").definition.supercharger;
    Supercharger charger(parameters);
    charger.updateValves(0.0, BlowOffType::None, constants::kAmbientPressure_Pa, 0.0, 1e-3);
    charger.integrateAirPath(0.0, 1e-4);
    charger.updateShaft(0.0, 300.0, 0.0, constants::kAmbientPressure_Pa, 1e-3);
    CHECK(charger.driveTorque_Nm() == doctest::Approx(parameters.dragTorque_Nm));
    CHECK(charger.boostPressure_Pa() == doctest::Approx(constants::kAmbientPressure_Pa));
}

TEST_CASE("a Roots blower whines at its delivery pulses, a centrifugal charger whistles") {
    const EngineDefinition roots = test::loadEngine("i6_30_roots").definition;
    EngineSimulation rootsEngine(roots);
    const SimulationState rootsState = fullThrottle(rootsEngine, 6000.0, 1500);
    const acoustic::ChargerTarget whine =
        acoustic::soundTargetFor(acousticParams(rootsState, roots)).charger;
    // 6000 1/min x belt ratio / 60 x 2 rotors x 4 lobes
    CHECK(whine.whineFrequency_Hz ==
          doctest::Approx(100.0 * roots.supercharger->beltRatio * 8.0).epsilon(0.01));
    CHECK(whine.whineLevel > 0.5F);
    CHECK(whine.whistleLevel == 0.0F);

    const EngineDefinition centrifugal = test::loadEngine("i6_30_centrifugal").definition;
    EngineSimulation centrifugalEngine(centrifugal);
    const SimulationState state = fullThrottle(centrifugalEngine, 6000.0, 1500);
    const acoustic::ChargerTarget whistle =
        acoustic::soundTargetFor(acousticParams(state, centrifugal)).charger;
    CHECK(whistle.whistleLevel > 0.3F);
    CHECK(whistle.whineLevel == 0.0F);
}

TEST_CASE("the open bypass silences the whine at part load") {
    const EngineDefinition roots = test::loadEngine("i6_30_roots").definition;
    EngineSimulation simulation(roots);
    SimulationState state{};
    for (int i = 0; i < 1500; ++i) {
        simulation.setSpeed_rad_s(units::rpmToRadS(3000.0));
        state = simulation.step(0.05, 0.0);
    }
    const auto target = acoustic::soundTargetFor(acousticParams(state, roots)).charger;
    CHECK(target.whineLevel < 0.15F);
}

TEST_CASE("the whine contains its fundamental and overtones, but nothing between them") {
    acoustic::ChargerSound sound(static_cast<float>(kSampleRate), 1);
    acoustic::ChargerTarget target;
    target.whineFrequency_Hz = 1200.0;
    target.whineLevel = 1.0F;
    std::vector<float> samples(kSampleRate);
    std::generate(samples.begin(), samples.end(), [&] { return sound.process(target); });
    const std::vector<float> steady(samples.begin() + kSampleRate / 2, samples.end());
    const auto amplitude = [&](double frequency_Hz) {
        double re = 0.0;
        double im = 0.0;
        for (std::size_t i = 0; i < steady.size(); ++i) {
            const double phase =
                2.0 * std::numbers::pi * frequency_Hz * static_cast<double>(i) / kSampleRate;
            re += static_cast<double>(steady[i]) * std::cos(phase);
            im += static_cast<double>(steady[i]) * std::sin(phase);
        }
        return 2.0 * std::hypot(re, im) / static_cast<double>(steady.size());
    };
    const double fundamental = amplitude(1200.0);
    CHECK(fundamental ==
          doctest::Approx(static_cast<double>(acoustic::ChargerSound::kWhineGain)).epsilon(0.05));
    CHECK(amplitude(2400.0) == doctest::Approx(fundamental / 4.0).epsilon(0.05));
    CHECK(amplitude(1800.0) < 0.01 * fundamental);
}

TEST_CASE("the whine is audible, but the exhaust stays the loudest part") {
    const auto level = [](const EngineDefinition& engine) {
        const std::vector<float> samples =
            renderBoostSound(engine, BlowOffType::Recirculating, kSampleRate, 1);
        double sum = 0.0;
        for (const float sample : samples) {
            sum += static_cast<double>(sample) * static_cast<double>(sample);
        }
        return std::sqrt(sum / static_cast<double>(samples.size()));
    };
    for (const std::string id : {"i6_30_roots", "v8_62_supercharged"}) {
        CAPTURE(id);
        EngineDefinition engine = test::loadEngine(id).definition;
        const double mixed = level(engine);
        engine.supercharger->displacement->lobesPerRotor = 0; // no delivery pulses, no whine
        const double exhaust = level(engine);
        const double whine = std::sqrt(std::max(mixed * mixed - exhaust * exhaust, 0.0));
        MESSAGE(id << " whine / exhaust RMS " << whine / exhaust);
        CHECK(whine > 0.15 * exhaust);
        CHECK(whine < 0.8 * exhaust);
    }
}

TEST_CASE("every supercharged engine renders without clipping") {
    for (const std::string id : {"i6_30_roots", "i6_30_centrifugal", "v8_62_supercharged"}) {
        CAPTURE(id);
        const std::vector<float> samples = renderBoostSound(
            test::loadEngine(id).definition, BlowOffType::Recirculating, kSampleRate, 1);
        const float peak =
            std::abs(*std::max_element(samples.begin(), samples.end(),
                                       [](float a, float b) { return std::abs(a) < std::abs(b); }));
        MESSAGE(id << " peak " << peak);
        CHECK(peak < 0.99F);
        CHECK(peak > 0.05F);
    }
}
