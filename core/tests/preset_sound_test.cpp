// Every engine layout must sound like itself (docs/research.md §1.3): crossplane burble,
// flatplane scream, boxer rumble. Measured as engine orders at one exhaust outlet.

#include "acoustic/order_analysis.hpp"
#include "app/engine_acoustics.hpp"
#include "app/sound_renderer.hpp"
#include "domain/common/units.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using namespace simcore;

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kSpeed_rpm = 2400.0; // 20 cycles per second: whole cycles in the analysis

/// Full-load sound of the left outlet at constant speed, 1 s long.
std::vector<float> leftOutlet(const EngineDefinition& definition) {
    SoundRenderer renderer(exhaustLayout(definition), static_cast<float>(kSampleRate), 1);
    renderer.setOutput(1.0, false);
    acoustic::AcousticParams params;
    params.speed_rad_s = units::rpmToRadS(kSpeed_rpm);
    params.chargeRatio = 1.0;
    renderer.publish(params);
    std::vector<float> settle(static_cast<std::size_t>(kSampleRate));
    renderer.render(settle);
    std::vector<float> stereo(2 * static_cast<std::size_t>(kSampleRate));
    renderer.render(stereo);
    return acoustic::testing::channel(stereo, 0);
}

/// Energy between the multiples of `firingOrder` relative to the energy on them. An engine whose
/// pulses arrive evenly has almost none; uneven pulses rumble or burble.
double unevenness(const std::vector<float>& sound, double firingOrder) {
    constexpr double kHighestOrder = 12.0;
    double between = 0.0;
    double onFiring = 0.0;
    for (double order = 0.5; order <= kHighestOrder; order += 0.5) {
        const double power = acoustic::testing::orderPower(sound, order, kSpeed_rpm, kSampleRate);
        const bool firing = std::abs(std::remainder(order, firingOrder)) < 0.01;
        (firing ? onFiring : between) += power;
    }
    return between / onFiring;
}

} // namespace

TEST_CASE("the crossplane V8 burbles, the flatplane V8 fires evenly per bank") {
    // Each bank of four cylinders has its own outlet: its firing order is 2.
    const double crossplane =
        unevenness(leftOutlet(test::loadEngine("v8_50_crossplane_na").definition), 2.0);
    const double flatplane =
        unevenness(leftOutlet(test::loadEngine("v8_50_flatplane_na").definition), 2.0);
    CAPTURE(crossplane);
    CAPTURE(flatplane);
    CHECK(crossplane > 5.0 * flatplane);
}

TEST_CASE("only the unequal headers make the boxer rumble") {
    EngineDefinition boxer = test::loadEngine("boxer4_20_turbo").definition;
    const double unequal = unevenness(leftOutlet(boxer), 2.0);
    std::fill(boxer.exhaustGeometry.primaryLength_m.begin(),
              boxer.exhaustGeometry.primaryLength_m.end(),
              boxer.exhaustGeometry.meanPrimaryLength_m());
    const double equal = unevenness(leftOutlet(boxer), 2.0);
    CAPTURE(unequal);
    CAPTURE(equal);
    CHECK(unequal > 5.0 * equal);
}
