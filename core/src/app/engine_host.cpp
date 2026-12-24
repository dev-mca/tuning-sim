#include "app/engine_host.hpp"

#include "app/engine_acoustics.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

namespace simcore {

namespace {

constexpr std::uint32_t kSoundSeed = 1;

} // namespace

EngineHost::EngineHost(Ports ports, const std::string& engineId)
    : ports_(std::move(ports)), engines_(ports_.repository.list()) {
    open(ports_.repository.load(engineId));
}

EngineHost::~EngineHost() = default;

void EngineHost::open(LoadedEngine engine) {
    // The driver's volume survives the change of the engine.
    std::optional<std::pair<double, bool>> output;
    if (session_) {
        output.emplace(static_cast<double>(session_->sound->volume()), session_->sound->muted());
        session_.reset(); // stops the simulation thread, then the audio device
    }
    session_ = std::make_unique<Session>(std::move(engine));
    Session& s = *session_;
    s.sound = std::make_unique<SoundRenderer>(exhaustLayout(s.engine.definition),
                                              static_cast<float>(ports_.sampleRate), kSoundSeed);
    if (output) {
        s.sound->setOutput(output->first, output->second);
    }
    s.audioInfo = {false, "disabled with --no-audio"};
    if (ports_.openAudio) {
        s.audio = ports_.openAudio(*s.sound);
        s.audioInfo = s.audio->info();
    }
    s.codec = std::make_shared<const ProtocolCodec>(s.engine, s.audioInfo, engines_);
    s.service = std::make_unique<SimulationService>(s.engine, ports_.commands, ports_.publisher,
                                                    s.sound.get(), this);
    s.runner = std::make_unique<RealtimeRunner>(*s.service, ports_.clock);
}

void EngineHost::start() {
    session_->runner->start();
}

void EngineHost::stop() {
    session_->runner->stop();
    session_->audio.reset();
}

void EngineHost::requestEngine(EngineRequest request) {
    const std::lock_guard<std::mutex> lock(pendingMutex_);
    pending_ = std::move(request);
}

void EngineHost::applyPending(const std::function<void(CodecPtr)>& onCodec) {
    std::optional<EngineRequest> request;
    {
        const std::lock_guard<std::mutex> lock(pendingMutex_);
        request.swap(pending_);
    }
    if (!request) {
        return;
    }
    // Stopped first: from here on this thread is the only one that uses the publisher.
    session_->runner->stop();
    OutgoingPayload reply = Ack{};
    bool changed = false;
    try {
        // Only listed ids: the id comes from the network and ends up in a file path.
        if (std::none_of(engines_.begin(), engines_.end(),
                         [&](const EngineInfo& e) { return e.id == request->engineId; })) {
            throw std::invalid_argument("unknown engine '" + request->engineId + "'");
        }
        open(ports_.repository.load(request->engineId));
        changed = true;
    } catch (const std::exception& error) {
        reply = ErrorReply{error.what()};
    }
    if (changed) {
        onCodec(codec());
    }
    ports_.publisher.send({request->clientId, request->requestId, std::move(reply)});
    if (changed) {
        ports_.publisher.send({"", "", EngineChanged{}});
    }
    session_->runner->start();
}

} // namespace simcore
