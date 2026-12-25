#include "acoustic/exhaust_network.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace simcore::acoustic {

namespace {

constexpr double kMinDelaySamples = 2.0;

float pipeArea(const PipeSpec& spec) {
    return static_cast<float>(std::numbers::pi * spec.diameter_m * spec.diameter_m / 4.0);
}

/// An open pipe end radiates high frequencies well and reflects low ones (research.md §6.3).
/// The transition lies near ka = 1, i.e. f = c / (2 pi a) with a = pipe radius.
float radiationCutoffHz(const PipeSpec& spec) {
    const double radius_m = spec.diameter_m / 2.0;
    return static_cast<float>(spec.soundSpeed_m_s / (2.0 * std::numbers::pi * radius_m));
}

/// Equal-power pan: -1 left, 0 centre, +1 right.
StereoSample pan(float value, float position) {
    const float angle = (position + 1.0F) * std::numbers::pi_v<float> / 4.0F;
    return {value * std::cos(angle), value * std::sin(angle)};
}

} // namespace

ExhaustNetwork::Pipe::Pipe(const PipeSpec& spec, float sampleRate, double maxScale, float passGain)
    : downstreamWave(maxScale * spec.length_m * sampleRate / spec.soundSpeed_m_s +
                     kMinDelaySamples),
      upstreamWave(maxScale * spec.length_m * sampleRate / spec.soundSpeed_m_s + kMinDelaySamples),
      nominalDelaySamples(spec.length_m * sampleRate / spec.soundSpeed_m_s),
      delaySamples(std::max(kMinDelaySamples, nominalDelaySamples)), area_m2(pipeArea(spec)),
      gain(passGain), plainGain(passGain), downstreamLoss(kPipeLossCutoffHz, sampleRate),
      upstreamLoss(kPipeLossCutoffHz, sampleRate) {}

ExhaustNetwork::ExhaustNetwork(const LayoutSpec& layout, float sampleRate)
    : cylinderCount_(layout.cylinders.size()) {
    // Pipe order: primaries (index = cylinder), group collectors, optional merged pipe.
    for (const CylinderSpec& cylinder : layout.cylinders) {
        pipes_.emplace_back(cylinder.primary, sampleRate, kMaxPrimaryScale);
    }
    const std::size_t firstCollector = pipes_.size();
    for (const GroupSpec& group : layout.groups) {
        pipes_.emplace_back(group.collector, sampleRate);
    }

    // One junction per group: its primaries flow in, its collector pipe flows out.
    junctions_.resize(layout.groups.size());
    for (std::size_t cylinder = 0; cylinder < layout.cylinders.size(); ++cylinder) {
        const auto group = static_cast<std::size_t>(layout.cylinders[cylinder].group);
        junctions_[group].ports.push_back({cylinder, End::Downstream});
    }
    for (std::size_t group = 0; group < layout.groups.size(); ++group) {
        junctions_[group].ports.push_back({firstCollector + group, End::Upstream});
    }

    if (layout.mergeGroups) {
        const std::size_t merged = pipes_.size();
        pipes_.emplace_back(layout.mergedPipe, sampleRate);
        Junction yPipe;
        for (std::size_t group = 0; group < layout.groups.size(); ++group) {
            yPipe.ports.push_back({firstCollector + group, End::Downstream});
        }
        yPipe.ports.push_back({merged, End::Upstream});
        junctions_.push_back(yPipe);
        outlets_.push_back({splitLastPipe(merged, layout.mergedPipe, sampleRate), 0.0F,
                            OnePoleLowpass(radiationCutoffHz(layout.mergedPipe), sampleRate)});
    } else {
        for (std::size_t group = 0; group < layout.groups.size(); ++group) {
            const GroupSpec& spec = layout.groups[group];
            outlets_.push_back({splitLastPipe(firstCollector + group, spec.collector, sampleRate),
                                spec.pan,
                                OnePoleLowpass(radiationCutoffHz(spec.collector), sampleRate)});
        }
    }
}

std::size_t ExhaustNetwork::splitLastPipe(std::size_t pipe, const PipeSpec& spec,
                                          float sampleRate) {
    // Layout: front pipe | front silencer | middle pipe | rear muffler | tailpipe.
    const double plain_m =
        spec.length_m - kFrontSilencerLength_m - kRearMufflerLength_m - kTailpipeLength_m;
    const std::array<double, 5> lengths_m = {plain_m / 2.0, kFrontSilencerLength_m, plain_m / 2.0,
                                             kRearMufflerLength_m, kTailpipeLength_m};
    std::array<std::size_t, 5> sections{};
    for (std::size_t i = 0; i < lengths_m.size(); ++i) {
        // The sections together lose as much as the whole pipe did.
        const auto gain = static_cast<float>(
            std::pow(static_cast<double>(kPipeGain), lengths_m[i] / spec.length_m));
        const Pipe section({lengths_m[i], spec.diameter_m, spec.soundSpeed_m_s}, sampleRate, 1.0,
                           gain);
        if (i == 0) {
            pipes_[pipe] = section;
            sections[i] = pipe;
            continue;
        }
        sections[i] = pipes_.size();
        pipes_.push_back(section);
        pipes_.back().lossy = false;
        junctions_.push_back({{{sections[i - 1], End::Downstream}, {sections[i], End::Upstream}}});
    }
    silencers_.push_back({sections[1], sections[3], pipeArea(spec)});
    return sections.back();
}

void ExhaustNetwork::setSilencer(std::size_t pipe, float areaRatio, float pipeArea_m2) noexcept {
    const float ratio = std::max(areaRatio, 1.0F);
    pipes_[pipe].area_m2 = ratio * pipeArea_m2;
    // Fades in with the first doubling of the area: no click while a silencer is fitted.
    const float fitted = std::min(ratio - 1.0F, 1.0F);
    pipes_[pipe].gain = pipes_[pipe].plainGain * (1.0F - fitted * (1.0F - kSilencerPassGain));
}

void ExhaustNetwork::setSilencers(const SilencerAreas& areas) noexcept {
    for (const Silencers& silencers : silencers_) {
        setSilencer(silencers.front, areas.front, silencers.pipeArea_m2);
        setSilencer(silencers.rear, areas.rear, silencers.pipeArea_m2);
    }
}

void ExhaustNetwork::reset() noexcept {
    for (Pipe& pipe : pipes_) {
        pipe.downstreamWave.reset();
        pipe.upstreamWave.reset();
        pipe.downstreamLoss.reset();
        pipe.upstreamLoss.reset();
        pipe.arrivingAtDownstream = pipe.arrivingAtUpstream = 0.0F;
        pipe.leavingUpstreamEnd = pipe.leavingDownstreamEnd = 0.0F;
    }
    for (Outlet& outlet : outlets_) {
        outlet.radiationLowpass.reset();
    }
}

void ExhaustNetwork::setPrimaryScale(double scale) noexcept {
    const double limited = std::clamp(scale, 0.0, kMaxPrimaryScale);
    for (std::size_t cylinder = 0; cylinder < cylinderCount_; ++cylinder) {
        Pipe& primary = pipes_[cylinder];
        primary.delaySamples = std::max(kMinDelaySamples, limited * primary.nominalDelaySamples);
    }
}

float& ExhaustNetwork::arriving(const Port& port) noexcept {
    Pipe& pipe = pipes_[port.pipe];
    return port.end == End::Downstream ? pipe.arrivingAtDownstream : pipe.arrivingAtUpstream;
}

float& ExhaustNetwork::leaving(const Port& port) noexcept {
    Pipe& pipe = pipes_[port.pipe];
    return port.end == End::Downstream ? pipe.leavingDownstreamEnd : pipe.leavingUpstreamEnd;
}

StereoSample ExhaustNetwork::process(std::span<const float> cylinderSources) noexcept {
    // 1. Waves arrive at both ends of every pipe (delayed, with losses).
    for (Pipe& pipe : pipes_) {
        const float downstream = pipe.downstreamWave.read(pipe.delaySamples);
        const float upstream = pipe.upstreamWave.read(pipe.delaySamples);
        pipe.arrivingAtDownstream =
            pipe.gain * (pipe.lossy ? pipe.downstreamLoss.process(downstream) : downstream);
        pipe.arrivingAtUpstream =
            pipe.gain * (pipe.lossy ? pipe.upstreamLoss.process(upstream) : upstream);
    }

    // 2. Valves: inject the cylinder pulse, partly reflect what comes back.
    for (std::size_t cylinder = 0; cylinder < cylinderCount_; ++cylinder) {
        Pipe& primary = pipes_[cylinder];
        primary.leavingUpstreamEnd =
            cylinderSources[cylinder] + kValveReflection * primary.arrivingAtUpstream;
    }

    // 3. Junctions: scattering with admittance proportional to the pipe area (§6.3).
    for (const Junction& junction : junctions_) {
        float weightedSum = 0.0F;
        float areaSum = 0.0F;
        for (const Port& port : junction.ports) {
            const float area = pipes_[port.pipe].area_m2;
            weightedSum += area * arriving(port);
            areaSum += area;
        }
        const float junctionPressure = 2.0F * weightedSum / areaSum;
        for (const Port& port : junction.ports) {
            leaving(port) = junctionPressure - arriving(port);
        }
    }

    // 4. Outlets: low frequencies reflect inverted (r = -lowpass), the rest radiates.
    StereoSample output;
    for (Outlet& outlet : outlets_) {
        Pipe& pipe = pipes_[outlet.pipe];
        const float incoming = pipe.arrivingAtDownstream;
        const float reflected = -outlet.radiationLowpass.process(incoming);
        pipe.leavingDownstreamEnd = reflected;
        const StereoSample radiated = pan(incoming + reflected, outlet.pan);
        output.left += radiated.left;
        output.right += radiated.right;
    }

    // 5. Waves leave the ends into the delay lines.
    for (Pipe& pipe : pipes_) {
        pipe.downstreamWave.write(pipe.leavingUpstreamEnd);
        pipe.upstreamWave.write(pipe.leavingDownstreamEnd);
    }
    return output;
}

} // namespace simcore::acoustic
