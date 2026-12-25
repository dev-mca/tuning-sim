// Exhaust manifold length and pulse shapes (docs/research.md §7.5, §7.6a): what the user hears
// and what the dyno shows. Acceptance of iteration 11 in docs/plan.md.

#include "acoustic/order_analysis.hpp"
#include "acoustic/pulse_source.hpp"
#include "app/engine_acoustics.hpp"
#include "app/sound_renderer.hpp"
#include "domain/common/units.hpp"
#include "domain/dyno/dyno.hpp"
#include "domain/engine/exhaust_settings.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace simcore;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kSpeed_rpm = 4800.0; // 40 cycles per second: whole cycles in the analysis

/// Full-load exhaust sound at constant speed with the given hardware; mono, `seconds` long.
std::vector<float> steadySound(const EngineDefinition& definition, const ExhaustSettings& exhaust,
                               double load = 1.0, double seconds = 1.0,
                               double speed_rpm = kSpeed_rpm) {
    SoundRenderer renderer(exhaustLayout(definition), static_cast<float>(kSampleRate), 1);
    renderer.setOutput(1.0, false);
    acoustic::AcousticParams params;
    params.speed_rad_s = units::rpmToRadS(speed_rpm);
    params.chargeRatio = load;
    params.manifoldPressureRatio = load;
    params.primaryScale =
        exhaust.primaryLength_m / definition.exhaustGeometry.meanPrimaryLength_m();
    params.gasDynamicPulses = exhaust.pulseModel == PulseModel::GasDynamics;
    applyExhaustSystem(exhaust.system, params);
    renderer.publish(params);
    std::vector<float> settle(static_cast<std::size_t>(kSampleRate)); // 0.5 s stereo
    renderer.render(settle);
    std::vector<float> stereo(2 * static_cast<std::size_t>(seconds * kSampleRate));
    renderer.render(stereo);
    return acoustic::testing::channel(stereo, 0);
}

double rms(const std::vector<float>& signal) {
    double sum = 0.0;
    for (const float sample : signal) {
        sum += static_cast<double>(sample) * sample;
    }
    return std::sqrt(sum / static_cast<double>(signal.size()));
}

double decibels(double powerRatio) {
    return 10.0 * std::log10(powerRatio);
}

/// Largest level change of the main firing orders 3, 6, ... 18 between two sounds, dB.
double largestOrderChange_dB(const std::vector<float>& a, const std::vector<float>& b) {
    double largest = 0.0;
    for (int order = 3; order <= 18; order += 3) {
        const double before = acoustic::testing::orderPower(a, order, kSpeed_rpm, kSampleRate);
        const double after = acoustic::testing::orderPower(b, order, kSpeed_rpm, kSampleRate);
        largest = std::max(largest, std::abs(decibels(after / before)));
    }
    return largest;
}

double torqueAt(const std::vector<SweepSample>& samples, double rpm) {
    const auto sample = std::find_if(samples.begin(), samples.end(), [&](const SweepSample& s) {
        return std::abs(units::radSToRpm(s.setpoint_rad_s) - rpm) < 1.0;
    });
    REQUIRE(sample != samples.end());
    return sample->measuredTorque_Nm;
}

} // namespace

TEST_CASE("exhaust settings outside the computed range are refused") {
    CHECK(validateExhaustSettings({0.55}).empty());
    CHECK(validateExhaustSettings({kMinPrimaryLength_m}).empty());
    CHECK(validateExhaustSettings({kMaxPrimaryLength_m}).empty());
    CHECK_FALSE(validateExhaustSettings({0.24}).empty());
    CHECK_FALSE(validateExhaustSettings({1.26}).empty());
    CHECK_FALSE(validateExhaustSettings({std::numeric_limits<double>::quiet_NaN()}).empty());
}

TEST_CASE("another primary length measurably changes the torque curve") {
    const EngineDefinition& engine = test::referenceEngine().definition;
    const SweepParameters sweep{3000.0, 6000.0, 1500.0, 1.0, 100.0};
    const auto stock = runSweep(engine, sweep);
    const auto longPipes = runSweep(engine, sweep, std::nullopt, 0.95);
    CHECK(torqueAt(longPipes, 5500.0) > torqueAt(stock, 5500.0) + 8.0);
    CHECK(torqueAt(longPipes, 3600.0) < torqueAt(stock, 3600.0) - 5.0);
}

TEST_CASE("another primary length audibly changes the spectrum, not the loudness") {
    const EngineDefinition& engine = test::referenceEngine().definition;
    const auto stock = steadySound(engine, {0.55});
    const auto longPipes = steadySound(engine, {1.1});
    CHECK(largestOrderChange_dB(stock, longPipes) > 6.0); // a few dB per order are audible
    CHECK(std::abs(decibels(std::pow(rms(longPipes) / rms(stock), 2.0))) < 6.0);
}

TEST_CASE("changing the pipe length while the engine runs does not click") {
    const EngineDefinition& engine = test::referenceEngine().definition;
    SoundRenderer renderer(exhaustLayout(engine), static_cast<float>(kSampleRate), 1);
    renderer.setOutput(1.0, false);
    acoustic::AcousticParams params;
    params.speed_rad_s = units::rpmToRadS(kSpeed_rpm);
    params.chargeRatio = 1.0;
    std::vector<float> mono;
    std::vector<float> block(96);
    for (int step = 0; step < 1500; ++step) {
        params.primaryScale = step < 700 ? 0.5 : 2.2;
        renderer.publish(params);
        renderer.render(block);
        const auto left = acoustic::testing::channel(block, 0);
        mono.insert(mono.end(), left.begin(), left.end());
    }
    float largest = 0.0F;
    for (std::size_t i = 1; i < mono.size(); ++i) {
        largest = std::max(largest, std::abs(mono[i] - mono[i - 1]));
    }
    CHECK(largest < 0.1F);
}

TEST_CASE("gas-dynamic pulses are about as loud as the classic ones but sound different") {
    for (const char* id : {"i6_30_na", "v8_62_supercharged", "i4_20_turbo"}) {
        CAPTURE(id);
        const EngineDefinition engine = test::loadEngine(id).definition;
        const double stock_m = engine.exhaustGeometry.meanPrimaryLength_m();
        for (const double load : {0.4, 1.0}) {
            CAPTURE(load);
            const auto classic = steadySound(engine, {stock_m, PulseModel::Classic}, load);
            const auto computed = steadySound(engine, {stock_m, PulseModel::GasDynamics}, load);
            const double level_dB = 2.0 * decibels(rms(computed) / rms(classic));
            CAPTURE(level_dB);
            // At part load the piston pushes the gas out gently, so a bit quieter is right.
            CHECK(std::abs(level_dB) < (load < 1.0 ? 7.0 : 4.0));
        }
    }
    const EngineDefinition& engine = test::referenceEngine().definition;
    constexpr double kPartLoad = 0.4; // here the two shapes differ most
    CHECK(largestOrderChange_dB(steadySound(engine, {0.55}, kPartLoad),
                                steadySound(engine, {0.55, PulseModel::GasDynamics}, kPartLoad)) >
          3.0);
}

TEST_CASE("a computed pulse follows its shape over the crank angle") {
    acoustic::PulseShapeTable shapes;
    shapes.duration_deg = 180.0;
    shapes.speedBins_rpm = {1000.0, 3000.0};
    shapes.loadBins = {0.5, 1.0};
    shapes.points = 5;
    shapes.values = {0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F,  // load 0.5
                     0.0F, 1.0F, 0.2F, 0.0F, 0.0F, 0.0F, 0.6F, 0.2F, 0.0F, 0.0F}; // load 1.0
    const std::vector<acoustic::CylinderSpec> cylinder = {{0.0, {0.5, 0.04, 590.0}, 0}};
    acoustic::PulseSource source(cylinder, 48000.0F, 7, shapes);
    source.setCycleVariation(0.0F);
    source.setGasDynamicShapes(true, 1.0F);
    std::vector<float> out(1);
    std::vector<float> pulse;
    while (pulse.size() < 720) { // 2000 1/min: 0.25 deg per sample, the pulse lasts 720 samples
        const bool opened = source.process(2000.0, 1.0F, out) != 0U;
        if (opened || !pulse.empty()) {
            pulse.push_back(out[0]);
        }
    }
    // Halfway between the two speeds the crest is (1.0 + 0.6) / 2 = 0.8 high.
    const auto crest = std::max_element(pulse.begin(), pulse.end());
    CHECK(*crest == doctest::Approx(0.8 * acoustic::PulseSource::kShapeGain).epsilon(0.05));
    // A quarter of the event is 180 samples, but loud waves run ahead (steepening).
    const double lead_samples = 0.8 * acoustic::PulseSource::kCrestLead_s * 48000.0;
    CHECK(static_cast<double>(crest - pulse.begin()) ==
          doctest::Approx(180.0 - lead_samples).epsilon(0.05));
    CHECK(std::abs(pulse.front()) < 0.05F);
    CHECK(std::abs(pulse.back()) < 0.01F);

    shapes.points = 4;
    CHECK_THROWS_AS(acoustic::PulseSource(cylinder, 48000.0F, 7, shapes), std::invalid_argument);
}

TEST_CASE("every silencer and catalyst adds back pressure, the default is the reference") {
    CHECK(ExhaustSystem{}.restriction() == 1.0); // exactly: the golden files rely on it
    CHECK(kOpenExhaust.restriction() == 0.25);
    CHECK(ExhaustSystem{CatalystType::Sport}.restriction() < 1.0);
    CHECK(ExhaustSystem{CatalystType::Stock, true, RearMufflerType::Chamber}.restriction() > 1.0);
}

TEST_CASE("exhaust part names survive the round trip, unknown names are refused") {
    for (const CatalystType type : {CatalystType::Stock, CatalystType::Sport, CatalystType::None}) {
        CHECK(catalystFromName(catalystName(type)) == type);
    }
    for (const RearMufflerType type :
         {RearMufflerType::Chamber, RearMufflerType::Absorption, RearMufflerType::Straight}) {
        CHECK(rearMufflerFromName(rearMufflerName(type)) == type);
    }
    CHECK_FALSE(catalystFromName("wood").has_value());
    CHECK_FALSE(rearMufflerFromName("").has_value());
}

TEST_CASE("silencers make the exhaust quieter, an open system louder and brighter (§6.4a)") {
    for (const char* id : {"i6_30_na", "i4_20_na", "v8_50_crossplane_na"}) {
        CAPTURE(id);
        const EngineDefinition engine = test::loadEngine(id).definition;
        const double stock_m = engine.exhaustGeometry.meanPrimaryLength_m();
        // Mean over the speed range: single resonances may get louder (that is the drone of a
        // badly matched silencer), the exhaust as a whole must not.
        const auto level_dB = [&](const ExhaustSystem& system) {
            constexpr std::array kSpeeds_rpm = {1500.0, 2400.0, 3300.0, 4200.0, 5100.0, 6000.0};
            double sum = 0.0;
            for (const double speed_rpm : kSpeeds_rpm) {
                sum +=
                    2.0 * decibels(rms(steadySound(engine, {stock_m, PulseModel::Classic, system},
                                                   1.0, 0.25, speed_rpm)));
            }
            return sum / static_cast<double>(kSpeeds_rpm.size());
        };
        const double reference = level_dB({});
        const double front = level_dB({CatalystType::Stock, true, RearMufflerType::Absorption});
        const double chamber = level_dB({CatalystType::Stock, false, RearMufflerType::Chamber});
        const double open = level_dB(kOpenExhaust);
        MESSAGE(id << " dB: front " << front - reference << " chamber " << chamber - reference
                   << " open " << open - reference);
        CHECK(chamber < reference - 4.0);
        CHECK(front < reference - 1.0);
        CHECK(open > reference + 1.0);
    }
}

TEST_CASE("without catalyst and silencers the exhaust sounds brighter, not only louder (§6.4a)") {
    for (const char* id : {"i6_30_na", "i4_20_na", "v8_50_flatplane_na"}) {
        CAPTURE(id);
        const EngineDefinition engine = test::loadEngine(id).definition;
        const double stock_m = engine.exhaustGeometry.meanPrimaryLength_m();
        const auto brightness = [&](const ExhaustSystem& system) {
            const auto sound = steadySound(engine, {stock_m, PulseModel::Classic, system});
            std::vector<float> difference;
            for (std::size_t i = 1; i < sound.size(); ++i) {
                difference.push_back(sound[i] - sound[i - 1]);
            }
            return rms(difference) / rms(sound);
        };
        CHECK(brightness(kOpenExhaust) > 1.05 * brightness({}));
    }
}
