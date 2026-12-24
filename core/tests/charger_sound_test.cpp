// Sound of the charging system (research.md §6.6): whistle, blow-off valve, surge.

#include "acoustic/acoustic_params.hpp"
#include "acoustic/charger_sound.hpp"
#include "acoustic/order_analysis.hpp"
#include "app/sound_sweep.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

using namespace simcore;
using namespace simcore::acoustic;

namespace {

constexpr float kSampleRate = 48000.0F;

std::vector<float> renderCharger(const ChargerTarget& target, std::size_t samples = 24000) {
    ChargerSound sound(kSampleRate, 1);
    std::vector<float> output(samples);
    std::generate(output.begin(), output.end(), [&] { return sound.process(target); });
    return output;
}

double rms(std::span<const float> signal) {
    double sum = 0.0;
    for (const float sample : signal) {
        sum += static_cast<double>(sample) * static_cast<double>(sample);
    }
    return std::sqrt(sum / static_cast<double>(signal.size()));
}

AcousticParams onBoost(double turbo_rpm) {
    AcousticParams params;
    params.speed_rad_s = 400.0;
    params.chargeRatio = 1.6;
    params.turbo = true;
    params.compressorSpeed_rad_s = turbo_rpm * 2.0 * std::numbers::pi / 60.0;
    params.compressorPressureRatio = 1.8;
    params.compressorFlow_kg_s = 0.15;
    return params;
}

/// Section of an interleaved stereo signal, in seconds.
std::span<const float> section(const std::vector<float>& stereo, double from_s, double to_s) {
    const auto index = [](double time_s) {
        return 2 * static_cast<std::size_t>(time_s * static_cast<double>(kSampleRate));
    };
    return std::span<const float>(stereo).subspan(index(from_s), index(to_s) - index(from_s));
}

} // namespace

TEST_CASE("no charger, no sound") {
    CHECK(rms(renderCharger({})) == 0.0);
    const SoundTarget target = soundTargetFor(AcousticParams{.speed_rad_s = 400.0});
    CHECK(target.charger.whistleLevel == 0.0F);
    CHECK(target.charger.blowOffLevel == 0.0F);
}

TEST_CASE("the whistle follows the shaft speed into the audible range") {
    const ChargerTarget slow = soundTargetFor(onBoost(60'000.0)).charger;
    const ChargerTarget fast = soundTargetFor(onBoost(150'000.0)).charger;
    CHECK(fast.whistleFrequency_Hz == doctest::Approx(2.5 * slow.whistleFrequency_Hz));
    CHECK(slow.whistleFrequency_Hz > 1000.0);
    CHECK(fast.whistleFrequency_Hz < 8000.0); // research.md §6.6: about 2-8 kHz

    const std::vector<float> sound = renderCharger(fast);
    const std::span<const float> settled = std::span<const float>(sound).subspan(12000);
    const double onTone = testing::goertzelPower(settled, fast.whistleFrequency_Hz, 48000.0);
    const double offTone = testing::goertzelPower(settled, 0.8 * fast.whistleFrequency_Hz, 48000.0);
    CHECK(onTone > 20.0 * offTone);
}

TEST_CASE("an atmospheric blow-off valve is much louder than a recirculating one") {
    AcousticParams params = onBoost(100'000.0);
    params.blowOffFlow_kg_s = 0.12;
    params.blowOffToAtmosphere = true;
    const float loud = soundTargetFor(params).charger.blowOffLevel;
    params.blowOffToAtmosphere = false;
    CHECK(loud > 3.0F * soundTargetFor(params).charger.blowOffLevel);
}

TEST_CASE("only reversed compressor flow flutters") {
    AcousticParams params = onBoost(100'000.0);
    CHECK(soundTargetFor(params).charger.surgeLevel == 0.0F);
    params.compressorFlow_kg_s = -0.08;
    const ChargerTarget surge = soundTargetFor(params).charger;
    CHECK(surge.surgeLevel > 0.5F);
    CHECK(surge.whistleLevel == 0.0F);
}

TEST_CASE("the turbine makes the exhaust duller") {
    AcousticParams turbo = onBoost(100'000.0);
    AcousticParams free = turbo;
    free.turbo = false;
    CHECK(soundTargetFor(turbo).brightness < soundTargetFor(free).brightness);
}

TEST_CASE("lift-off is audible and depends on the blow-off valve; nothing clips") {
    const EngineDefinition engine = test::loadEngine("i6_30_turbo").definition;
    const auto liftOff = [&](BlowOffType type) {
        const std::vector<float> sound = renderBoostSound(engine, type);
        for (const float sample : sound) {
            REQUIRE(std::isfinite(sample));
            REQUIRE(std::abs(sample) < 1.0F);
        }
        const std::span<const float> window = section(sound, 2.5, 2.9); // throttle shuts at 2.5 s
        return rms(window);
    };
    const double atmospheric = liftOff(BlowOffType::Atmospheric);
    const double recirculating = liftOff(BlowOffType::Recirculating);
    const double surge = liftOff(BlowOffType::None);
    MESSAGE("lift-off RMS: " << atmospheric << " / " << recirculating << " / " << surge);
    CHECK(atmospheric > 1.3 * recirculating);
    CHECK(surge > 1.3 * recirculating);
}
