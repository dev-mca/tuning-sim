// Changing the engine at runtime: new simulation, codec and hello, same bus.

#include "adapters/json_file_repository.hpp"
#include "adapters/message_bus.hpp"
#include "adapters/steady_clock.hpp"
#include "app/engine_host.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using namespace simcore;

namespace {

struct HostFixture {
    JsonFileRepository repository{test::sharedDir()};
    std::unique_ptr<MessageBus> bus = std::make_unique<MessageBus>();
    SteadyClock clock;
    int openedDevices = 0;

    std::unique_ptr<EngineHost> makeHost() {
        struct SilentOutput final : IAudioOutput {
            AudioInfo audio{true, "test device"};
            [[nodiscard]] const AudioInfo& info() const noexcept override { return audio; }
        };
        const auto openAudio = [this](IAudioRenderer&) {
            ++openedDevices;
            return std::make_unique<SilentOutput>();
        };
        return std::make_unique<EngineHost>(
            EngineHost::Ports{repository, *bus, *bus, clock, openAudio, 48000}, "i6_30_na");
    }

    /// Runs the main loop until a payload of type T arrives (or 5 s are over).
    template <typename T>
    std::optional<OutgoingMessage> waitFor(EngineHost& host, EngineHost::CodecPtr& codec) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            host.applyPending([&](EngineHost::CodecPtr changed) { codec = std::move(changed); });
            while (std::optional<OutgoingMessage> message = bus->nextOutgoing()) {
                if (std::holds_alternative<T>(message->payload)) {
                    return message;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return std::nullopt;
    }
};

} // namespace

TEST_CASE("loadEngine replaces the running engine and announces it with a new hello") {
    HostFixture fixture;
    const auto host = fixture.makeHost();
    EngineHost::CodecPtr codec = host->codec();
    host->start();
    REQUIRE(fixture.bus->submit({"client", "42", LoadEngine{"i6_30_turbo"}}));
    const auto ack = fixture.waitFor<Ack>(*host, codec);
    REQUIRE(ack.has_value());
    CHECK(ack->requestId == "42");
    const auto changed = fixture.waitFor<EngineChanged>(*host, codec);
    REQUIRE(changed.has_value());
    CHECK(changed->clientId.empty()); // everyone learns about it
    const auto hello = nlohmann::json::parse(codec->encode(*changed));
    CHECK(hello["type"] == "hello");
    CHECK(hello["payload"]["engine"]["id"] == "i6_30_turbo");
    CHECK(hello["payload"]["engines"].size() >= 3);
    CHECK(fixture.openedDevices == 2);

    // The new engine runs: its boost tables answer.
    REQUIRE(fixture.bus->submit({"client", "43", GetTable{"boostTarget"}}));
    CHECK(fixture.waitFor<TableData>(*host, codec).has_value());
    host->stop();
}

TEST_CASE("an unknown engine is an error and the old engine keeps running") {
    HostFixture fixture;
    const auto host = fixture.makeHost();
    EngineHost::CodecPtr codec = host->codec();
    const EngineHost::CodecPtr before = codec;
    host->start();
    REQUIRE(fixture.bus->submit({"client", "1", LoadEngine{"w16"}}));
    CHECK(fixture.waitFor<ErrorReply>(*host, codec).has_value());
    CHECK(codec == before);
    CHECK(fixture.openedDevices == 1);
    REQUIRE(fixture.bus->submit({"client", "2", GetTable{"ve"}}));
    CHECK(fixture.waitFor<TableData>(*host, codec).has_value());
    host->stop();
}
