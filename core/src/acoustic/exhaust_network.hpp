#pragma once

#include "acoustic/layout.hpp"
#include "dsp/delay_line.hpp"
#include "dsp/filters.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace simcore::acoustic {

/// Stereo sample pair.
struct StereoSample {
    float left = 0.0F;
    float right = 0.0F;
};

/// Silencers behind the collectors (research.md §6.4a): sections of the last pipe with a larger
/// cross-section. An area ratio of 1 is plain pipe, i.e. no silencer.
struct SilencerAreas {
    float front = 1.0F;
    float rear = 1.0F;
};

/// Exhaust system as a network of digital waveguides (research.md §6.3).
///
/// Every pipe holds two delay lines: one wave travelling downstream, one upstream.
/// Pipe ends are connected to
/// - a valve (cylinder): the pulse is injected, the returning wave is partly reflected,
/// - a junction (collector): scattering junction, p_J = 2 sum(G_i p_i+) / sum(G_i), G_i = A_i,
/// - a step in the cross-section (silencer chamber): the same junction with two pipes,
/// - an outlet (open tailpipe end): reflection r = -lowpass, the rest is radiated (= output).
/// All buffers are allocated in the constructor; process() never allocates.
class ExhaustNetwork {
public:
    ExhaustNetwork(const LayoutSpec& layout, float sampleRate);

    void reset() noexcept;

    /// Length of all primaries relative to the layout (another exhaust manifold). Change it
    /// slowly: the pipes then stretch like a trombone instead of clicking.
    void setPrimaryScale(double scale) noexcept;

    /// Cross-sections of the silencers. Change them slowly like the primary scale.
    void setSilencers(const SilencerAreas& areas) noexcept;

    /// One sample: per-cylinder source pressures in, radiated stereo sound out.
    StereoSample process(std::span<const float> cylinderSources) noexcept;

    [[nodiscard]] std::size_t pipeCount() const noexcept { return pipes_.size(); }

    static constexpr float kValveReflection = 0.6F; // mostly closed valve, lossy
    static constexpr float kPipeGain = 0.985F;      // wall friction and heat loss per pass
    static constexpr double kMaxPrimaryScale = 5.0;
    /// Share of the wave a silencer lets through per pass: perforated walls and wool turn the
    /// rest into heat. A lossless chamber would only move resonances around.
    static constexpr float kSilencerPassGain = 0.8F;
    static constexpr double kFrontSilencerLength_m = 0.35;
    static constexpr double kRearMufflerLength_m = 0.50;
    static constexpr double kTailpipeLength_m = 0.25; // behind the rear muffler
    static constexpr float kPipeLossCutoffHz = 9000.0F;

private:
    enum class End { Upstream, Downstream };

    struct Port {
        std::size_t pipe;
        End end;
    };

    struct Pipe {
        /// The buffers have room for `maxScale` times the length.
        /// `passGain` = share of the wave that survives one pass.
        Pipe(const PipeSpec& spec, float sampleRate, double maxScale = 1.0,
             float passGain = kPipeGain);
        DelayLine downstreamWave; // travels from the upstream end to the downstream end
        DelayLine upstreamWave;   // travels back
        double nominalDelaySamples;
        double delaySamples;
        float area_m2;
        float gain;
        float plainGain; // without a silencer
        /// The high-frequency loss counts once per physical pipe, not once per section.
        bool lossy = true;
        OnePoleLowpass downstreamLoss;
        OnePoleLowpass upstreamLoss;
        float arrivingAtDownstream = 0.0F;
        float arrivingAtUpstream = 0.0F;
        float leavingUpstreamEnd = 0.0F;   // written into downstreamWave
        float leavingDownstreamEnd = 0.0F; // written into upstreamWave
    };

    struct Junction {
        std::vector<Port> ports;
    };

    struct Outlet {
        std::size_t pipe;
        float pan;
        OnePoleLowpass radiationLowpass;
    };

    /// The last pipe up to an outlet, cut into sections so that silencers can be fitted.
    /// Returns its last section.
    std::size_t splitLastPipe(std::size_t pipe, const PipeSpec& spec, float sampleRate);

    void setSilencer(std::size_t pipe, float areaRatio, float pipeArea_m2) noexcept;

    float& arriving(const Port& port) noexcept;
    float& leaving(const Port& port) noexcept;

    std::vector<Pipe> pipes_;
    std::vector<Junction> junctions_;
    std::vector<Outlet> outlets_;
    struct Silencers {
        std::size_t front; // pipe indices
        std::size_t rear;
        float pipeArea_m2;
    };
    std::vector<Silencers> silencers_; // one pair per outlet
    std::size_t cylinderCount_;
};

} // namespace simcore::acoustic
