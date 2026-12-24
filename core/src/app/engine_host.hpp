#pragma once

// Owns everything that belongs to the loaded engine (simulation, sound, protocol codec) and
// swaps it when a client asks for another engine. The WebSocket server and the message bus stay
// alive, so clients keep their connection and simply receive a new `hello`.
//
// Threads: requestEngine() is called by the simulation thread and only notes the wish; the main
// thread calls applyPending(), because it has to stop the simulation thread and the audio device.

#include "adapters/protocol.hpp"
#include "app/realtime_runner.hpp"
#include "app/simulation_service.hpp"
#include "app/sound_renderer.hpp"
#include "ports/ports.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace simcore {

class EngineHost final : public IEngineSwitch {
public:
    using AudioFactory = std::function<std::unique_ptr<IAudioOutput>(IAudioRenderer&)>;
    using CodecPtr = std::shared_ptr<const ProtocolCodec>;

    struct Ports {
        const IEngineRepository& repository;
        ICommandSource& commands;
        IStatePublisher& publisher;
        const IClock& clock;
        /// Opens the audio device; empty = run without sound output.
        AudioFactory openAudio;
        std::uint32_t sampleRate;
    };

    EngineHost(Ports ports, const std::string& engineId);
    ~EngineHost() override;
    EngineHost(const EngineHost&) = delete;
    EngineHost& operator=(const EngineHost&) = delete;

    void start();
    void stop();

    void requestEngine(EngineRequest request) override;

    /// Main thread: loads a requested engine. `onCodec` gets the new codec before `hello` is
    /// sent. A file that cannot be loaded leaves the running engine untouched.
    void applyPending(const std::function<void(CodecPtr)>& onCodec);

    [[nodiscard]] CodecPtr codec() const { return session_->codec; }
    [[nodiscard]] const AudioInfo& audioInfo() const { return session_->audioInfo; }

private:
    /// Member order matters: destruction runs bottom-up, threads stop before their data goes.
    struct Session {
        explicit Session(LoadedEngine loaded) : engine(std::move(loaded)) {}
        LoadedEngine engine;
        std::unique_ptr<SoundRenderer> sound;
        std::unique_ptr<IAudioOutput> audio;
        AudioInfo audioInfo;
        CodecPtr codec;
        std::unique_ptr<SimulationService> service;
        std::unique_ptr<RealtimeRunner> runner;
    };

    void open(LoadedEngine engine);

    Ports ports_;
    std::vector<EngineInfo> engines_;
    std::unique_ptr<Session> session_;
    std::mutex pendingMutex_;
    std::optional<EngineRequest> pending_;
};

} // namespace simcore
