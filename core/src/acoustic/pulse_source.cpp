#include "acoustic/pulse_source.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace simcore::acoustic {

namespace {

constexpr double kCycleDeg = 720.0;
constexpr double kDegPerRevolution = 360.0;
constexpr double kSecondsPerMinute = 60.0;
constexpr double kRearmDistance_deg = 180.0;

double wrapAngle(double angle_deg) {
    angle_deg = std::fmod(angle_deg, kCycleDeg);
    return angle_deg < 0.0 ? angle_deg + kCycleDeg : angle_deg;
}

/// Fraction in (0, 1] of the step [previous, previous + step] at which `target` is passed,
/// or a negative value if it is not passed. Handles the wrap at 720 deg.
double crossingFraction(double previous_deg, double step_deg, double target_deg) {
    if (step_deg <= 0.0) {
        return -1.0;
    }
    double target = target_deg;
    if (target <= previous_deg) {
        target += kCycleDeg;
    }
    const double distance = target - previous_deg;
    return distance <= step_deg ? distance / step_deg : -1.0;
}

struct BinPosition {
    std::size_t lower;
    std::size_t upper;
    float fraction; // 0 = at lower, 1 = at upper
};

/// Neighbouring bins of `value`, clamped at the ends of the axis.
BinPosition locate(const std::vector<double>& bins, double value) noexcept {
    const auto above = std::upper_bound(bins.begin(), bins.end(), value);
    if (above == bins.begin()) {
        return {0, 0, 0.0F};
    }
    if (above == bins.end()) {
        return {bins.size() - 1, bins.size() - 1, 0.0F};
    }
    const auto upper = static_cast<std::size_t>(above - bins.begin());
    const std::size_t lower = upper - 1;
    return {lower, upper, static_cast<float>((value - bins[lower]) / (bins[upper] - bins[lower]))};
}

} // namespace

PulseSource::PulseSource(const std::vector<CylinderSpec>& cylinders, float sampleRate,
                         std::uint32_t seed, PulseShapeTable shapes)
    : shapes_(std::move(shapes)), sampleRate_(static_cast<double>(sampleRate)), seed_(seed),
      random_(seed) {
    if (!shapes_.empty() &&
        (shapes_.points < 2 || shapes_.points > kMaxShapePoints || shapes_.duration_deg <= 0.0 ||
         shapes_.values.size() !=
             shapes_.points * shapes_.speedBins_rpm.size() * shapes_.loadBins.size())) {
        throw std::invalid_argument("malformed exhaust pulse shapes");
    }
    cylinders_.reserve(cylinders.size());
    for (const CylinderSpec& spec : cylinders) {
        const double evo = wrapAngle(spec.firingAngle_deg + kEvoAfterTdc_deg);
        Cylinder cylinder{};
        cylinder.evoAngle_deg = cylinder.nextTrigger_deg = evo;
        cylinders_.push_back(cylinder);
    }
    reset();
}

void PulseSource::reset() noexcept {
    random_ = Random(seed_);
    crankAngle_deg_ = 0.0;
    sampleIndex_ = 0;
    for (Cylinder& cylinder : cylinders_) {
        cylinder.imbalance = 1.0F + kCylinderImbalance * random_.uniform();
        cylinder.nextTrigger_deg = jitteredTrigger(cylinder.evoAngle_deg);
        cylinder.armed = true;
        cylinder.active = false;
    }
}

double PulseSource::jitteredTrigger(double evoAngle_deg) noexcept {
    return wrapAngle(evoAngle_deg + kTimingJitter_deg * static_cast<double>(random_.uniform()));
}

float PulseSource::pulseShape(double phase, double riseFraction) noexcept {
    // Smooth (continuous slope) raised-cosine pulse with a fast rise and a slower decay.
    // Smoothness keeps the spectrum band-limited; hard rectangles would alias (§6.2 step 4).
    if (phase < 0.0 || phase >= 1.0) {
        return 0.0F;
    }
    const double pi = std::numbers::pi;
    const double value =
        phase < riseFraction
            ? 0.5 * (1.0 - std::cos(pi * phase / riseFraction))
            : 0.5 * (1.0 + std::cos(pi * (phase - riseFraction) / (1.0 - riseFraction)));
    return static_cast<float>(value);
}

void PulseSource::blendShape(double speed_rpm, Shape& shape) const noexcept {
    const BinPosition speed = locate(shapes_.speedBins_rpm, speed_rpm);
    const BinPosition load = locate(shapes_.loadBins, static_cast<double>(shapeLoad_));
    const auto row = [&](std::size_t loadIndex, std::size_t speedIndex) {
        return shapes_.values.data() +
               (loadIndex * shapes_.speedBins_rpm.size() + speedIndex) * shapes_.points;
    };
    const float* lowSlow = row(load.lower, speed.lower);
    const float* lowFast = row(load.lower, speed.upper);
    const float* highSlow = row(load.upper, speed.lower);
    const float* highFast = row(load.upper, speed.upper);
    const auto valueAt = [&](std::size_t i) {
        const float low = std::lerp(lowSlow[i], lowFast[i], speed.fraction);
        const float high = std::lerp(highSlow[i], highFast[i], speed.fraction);
        return std::lerp(low, high, load.fraction);
    };
    // Resample to the full resolution, which the steep fronts need.
    for (std::size_t i = 0; i < shape.size(); ++i) {
        const double position =
            static_cast<double>(i * (shapes_.points - 1)) / static_cast<double>(shape.size() - 1);
        const std::size_t lower = std::min(static_cast<std::size_t>(position), shapes_.points - 2);
        shape[i] = std::lerp(valueAt(lower), valueAt(lower + 1),
                             static_cast<float>(position - static_cast<double>(lower)));
    }
}

void PulseSource::steepen(Shape& shape, double lead) noexcept {
    const double step = 1.0 / static_cast<double>(shape.size() - 1);
    double steepestRise = 0.0; // per pulse duration
    for (std::size_t i = 1; i < shape.size(); ++i) {
        steepestRise = std::max(steepestRise, static_cast<double>(shape[i] - shape[i - 1]) / step);
    }
    if (steepestRise <= 0.0) {
        return;
    }
    const double limitedLead = std::min(lead, kMaxSteepening / steepestRise);
    // The value at phase x arrives at x - lead * value. This stays monotonic (see the limit),
    // so one walk through the source finds the values for all target points.
    const auto arrival = [&](std::size_t i) {
        return static_cast<double>(i) * step - limitedLead * static_cast<double>(shape[i]);
    };
    Shape result{};
    std::size_t source = 0;
    for (std::size_t target = 0; target < shape.size(); ++target) {
        const double phase = static_cast<double>(target) * step;
        while (source + 2 < shape.size() && arrival(source + 1) < phase) {
            ++source;
        }
        const double from = arrival(source);
        const double fraction = std::clamp((phase - from) / (arrival(source + 1) - from), 0.0, 1.0);
        result[target] = std::lerp(shape[source], shape[source + 1], static_cast<float>(fraction));
    }
    shape = result;
}

float PulseSource::shapedPulse(double phase, const Shape& shape) noexcept {
    if (phase < 0.0 || phase >= 1.0) {
        return 0.0F;
    }
    // Catmull-Rom spline: continuous slope, so the points do not add harmonics of their own.
    const double position = phase * static_cast<double>(shape.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(position), shape.size() - 2);
    const auto t = static_cast<float>(position - static_cast<double>(i));
    const float p1 = shape[i];
    const float p2 = shape[i + 1];
    const float p0 = i > 0 ? shape[i - 1] : p1;
    const float p3 = i + 2 < shape.size() ? shape[i + 2] : p2;
    return p1 +
           0.5F * t *
               (p2 - p0 +
                t * (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3 + t * (3.0F * (p1 - p2) + p3 - p0)));
}

std::uint32_t PulseSource::process(double speed_rpm, float load, std::span<float> out) noexcept {
    const double step_deg = speed_rpm / kSecondsPerMinute * kDegPerRevolution / sampleRate_;
    const double previous = crankAngle_deg_;
    const double now = static_cast<double>(sampleIndex_);
    const double degPerSecond = std::max(step_deg * sampleRate_, 1.0e-9);
    const double softness = static_cast<double>(softness_);
    const double durationSamples =
        std::clamp(kPulseCrankAngle_deg / degPerSecond, kMinPulseDuration_s, kMaxPulseDuration_s) *
        (1.0 + kSoftWidening * softness) * sampleRate_;
    const double riseFraction = kRiseFraction + (kSoftRiseFraction - kRiseFraction) * softness;
    const float loadAmplitude = kMinLoadAmplitude + (1.0F - kMinLoadAmplitude) * load;
    std::uint32_t opened = 0;

    for (std::size_t k = 0; k < cylinders_.size(); ++k) {
        Cylinder& cylinder = cylinders_[k];
        // Re-arm half a cycle away from EVO: the jitter of the next cycle may move the trigger
        // slightly behind the one that just fired, which must not fire again immediately.
        const double fromEvo = wrapAngle(previous - cylinder.evoAngle_deg);
        if (fromEvo > kRearmDistance_deg && fromEvo < kCycleDeg - kRearmDistance_deg) {
            cylinder.armed = true;
        }
        const double fraction = crossingFraction(previous, step_deg, cylinder.nextTrigger_deg);
        if (cylinder.armed && fraction > 0.0) {
            cylinder.armed = false;
            cylinder.active = true;
            if (k < kMaxCylinders) {
                opened |= 1U << k;
            }
            cylinder.pulseStart = now - 1.0 + fraction; // between the previous and this sample
            cylinder.shaped = useShapes_;
            if (cylinder.shaped) {
                blendShape(speed_rpm, cylinder.shape);
                const double duration_s = shapes_.duration_deg / degPerSecond;
                steepen(cylinder.shape,
                        kCrestLead_s * static_cast<double>(loadAmplitude) / duration_s);
            }
            // The real event follows the crank from EVO to EVC, whatever the speed.
            cylinder.pulseDuration =
                cylinder.shaped ? shapes_.duration_deg / step_deg : durationSamples;
            cylinder.riseFraction = riseFraction;
            cylinder.amplitude = loadAmplitude * cylinder.imbalance *
                                 (1.0F + amplitudeVariation_ * random_.gaussian());
            cylinder.nextTrigger_deg = jitteredTrigger(cylinder.evoAngle_deg);
        }
        float value = 0.0F;
        if (cylinder.active) {
            const double phase = (now - cylinder.pulseStart) / cylinder.pulseDuration;
            value = cylinder.amplitude * (cylinder.shaped
                                              ? kShapeGain * shapedPulse(phase, cylinder.shape)
                                              : pulseShape(phase, cylinder.riseFraction));
            cylinder.active = phase < 1.0;
        }
        out[k] = value;
    }
    crankAngle_deg_ = wrapAngle(previous + step_deg);
    ++sampleIndex_;
    return opened;
}

} // namespace simcore::acoustic
