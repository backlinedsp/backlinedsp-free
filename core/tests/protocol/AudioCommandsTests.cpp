// WS-022: audio.listDevices (forma nueva) y audio.describeDevice por el protocolo, con el motor real en un hilo y un
// AudioEngine simulado inyectado por EngineOptions::audioEngineFactory (sin hardware). Más el codec y el bloque
// engine.audio del estado. Nombres de TEST_CASE en ASCII.

#include "../audio/FakeAudioEngine.h"
#include "Ws025Support.h"
#include "engine/StateDocument.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <atomic>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

namespace
{
/// Motor con el AudioEngine simulado; `fake` apunta a él cuando el motor lo crea (con el primer comando de audio).
struct AudioTestEngine
{
    AudioTestEngine()
        : engine(routingSession(),
                 [this](EngineOptions& options)
                 {
                     options.audioEngineFactory = [this]
                     {
                         auto created = std::make_unique<FakeAudioEngine>();
                         fake = created.get();
                         return created;
                     };
                 })
    {
    }

    std::atomic<FakeAudioEngine*> fake{nullptr}; ///< lo escribe el hilo de pump del motor
    TestEngine engine;
};

AudioDescribeDevice describe(std::string backend, std::string input, std::string output)
{
    AudioDescribeDevice c;
    c.setup.backend = std::move(backend);
    c.setup.inputDevice = std::move(input);
    c.setup.outputDevice = std::move(output);
    return c;
}

std::optional<CommandEnvelope> parseCommand(const std::string& text, ErrorInfo& error)
{
    const auto parsed = parseClientMessage(text, error);
    if (!parsed)
        return std::nullopt;
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    if (!envelope)
        return std::nullopt;
    return *envelope;
}
} // namespace

TEST_CASE("ws022 protocol: audio.listDevices answers names per backend without describing devices",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    const auto r = t.engine.call(AudioListDevices{});
    REQUIRE(r.ok);
    const auto data = json::parse(r.data);
    REQUIRE(data["backends"].size() == 2);

    const auto& wasapi = data["backends"][0];
    CHECK(wasapi["name"] == "Windows Audio");
    CHECK(wasapi["separateInputsAndOutputs"] == true);
    CHECK(wasapi["inputs"] == json::array({"Mic"}));
    CHECK(wasapi["outputs"] == json::array({"Speakers"}));
    CHECK(wasapi["defaultInput"] == "Mic");
    CHECK(wasapi["defaultOutput"] == "Speakers");
    REQUIRE(wasapi["devices"].size() == 2);
    CHECK(wasapi["devices"][0] == json{{"name", "Speakers"}, {"isInput", false}, {"isOutput", true}});
    CHECK(wasapi["devices"][1] == json{{"name", "Mic"}, {"isInput", true}, {"isOutput", false}});

    const auto& asio = data["backends"][1];
    CHECK(asio["name"] == "ASIO");
    CHECK(asio["separateInputsAndOutputs"] == false);
    CHECK(asio["defaultInput"].is_null());
    CHECK(asio["devices"][0] == json{{"name", "Volt"}, {"isInput", true}, {"isOutput", true}});

    REQUIRE(t.fake.load() != nullptr);
    CHECK(t.fake.load()->describes.load() == 0);
    CHECK(t.fake.load()->probesStarted.load() == 0);

    AudioListDevices onlyAsio;
    onlyAsio.backend = "ASIO";
    const auto filtered = json::parse(t.engine.call(onlyAsio).data);
    REQUIRE(filtered["backends"].size() == 1);
    CHECK(filtered["backends"][0]["name"] == "ASIO");
}

TEST_CASE("ws022 protocol: audio.listDevices with detail describes every device and answers when all finish",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    AudioListDevices detailed;
    detailed.detail = true;
    const auto r = t.engine.call(detailed);
    REQUIRE(r.ok);
    const auto data = json::parse(r.data);
    const auto& speakers = data["backends"][0]["devices"][0];
    CHECK(speakers["name"] == "Speakers");
    CHECK(speakers["outputNames"] == json::array({"L", "R"}));
    CHECK(speakers["inputNames"] == json::array());
    CHECK(speakers["error"].is_null());
    const auto& mic = data["backends"][0]["devices"][1];
    CHECK(mic["inputNames"] == json::array({"Mic 1"}));
    const auto& volt = data["backends"][1]["devices"][0];
    CHECK(volt["inputNames"] == json::array({"In 1", "In 2"}));
    CHECK(volt["outputNames"] == json::array({"Out 1", "Out 2"}));
    CHECK(volt["sampleRates"] == json::array({44100.0, 48000.0}));
    CHECK(volt["defaultBufferSize"] == 64);
    REQUIRE(t.fake.load() != nullptr);
    CHECK(t.fake.load()->probesStarted.load() == 3); // una sonda por dispositivo, en el hilo de dispositivos
}

TEST_CASE("ws022 protocol: audio.describeDevice answers after the probe with the description",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    const auto r = t.engine.call(describe("Windows Audio", "Mic", "Speakers"));
    REQUIRE(r.ok);
    const auto d = json::parse(r.data);
    CHECK(d["backend"] == "Windows Audio");
    CHECK(d["inputDevice"] == "Mic");
    CHECK(d["outputDevice"] == "Speakers");
    CHECK(d["inputNames"] == json::array({"Mic 1"}));
    CHECK(d["outputNames"] == json::array({"L", "R"}));
    CHECK(d["defaultOutputChannels"] == json::array({1, 2}));
    CHECK(d["method"] == "deviceObject");
    CHECK(d["warnings"] == json::array());
    CHECK(d["error"].is_null());
    REQUIRE(t.fake.load() != nullptr);
    CHECK(t.fake.load()->probesStarted.load() == 1);

    const auto fallback = json::parse(t.engine.call(describe("Windows Audio", "", "Gone")).data);
    CHECK(fallback["outputDevice"] == "Speakers");
    REQUIRE(fallback["warnings"].size() == 1);
    CHECK(fallback["warnings"][0].get<std::string>().find("Gone") != std::string::npos);
}

TEST_CASE("ws022 protocol: a failed or timed out describe answers audio.deviceFailed with the partial description",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    const auto broken = t.engine.call(describe("ASIO", "Broken", "Broken"));
    CHECK_FALSE(broken.ok);
    REQUIRE(broken.error.has_value());
    CHECK(broken.error->code == ErrorCode::AudioDeviceFailed);
    CHECK(broken.error->message.find("no se inicializa") != std::string::npos);
    const auto details = json::parse(broken.error->details);
    CHECK(details["backend"] == "ASIO");
    CHECK(details["error"].is_string());

    const auto hung = t.engine.call(describe("Windows Audio", "", "Hang"));
    CHECK_FALSE(hung.ok);
    REQUIRE(hung.error.has_value());
    CHECK(hung.error->code == ErrorCode::AudioDeviceFailed);
    CHECK(hung.error->message.find("no respondi") != std::string::npos);
}

TEST_CASE("ws022 protocol: state carries inputDevice outputDevice and a null device until the engine opens one",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    const auto state = t.engine.state();
    const auto& audio = state["engine"]["audio"];
    CHECK(audio["state"] == "closed");
    CHECK(audio["deviceName"] == "");
    CHECK(audio["inputDevice"] == "");
    CHECK(audio["outputDevice"] == "");
    CHECK(audio["device"].is_null());
    CHECK(t.fake.load() == nullptr); // el estado no crea el motor de audio
}

TEST_CASE("ws022 protocol: SHOW mode lets clients read devices but still blocks audio.setDevice",
          "[protocol][ws022][audio]")
{
    AudioTestEngine t;
    REQUIRE(t.engine.call(ShowSet{true}).ok);
    CHECK(t.engine.call(AudioListDevices{}).ok);
    CHECK(t.engine.call(describe("ASIO", "Volt", "Volt")).ok);
    AudioSetDevice set;
    set.setup.backend = "ASIO";
    set.setup.inputDevice = set.setup.outputDevice = "Volt";
    const auto blocked = t.engine.call(set);
    CHECK_FALSE(blocked.ok);
    REQUIRE(blocked.error.has_value());
    CHECK(blocked.error->code == ErrorCode::ShowLocked);
}

TEST_CASE("ws022 state: engine.audio.device carries the description when the engine has one", "[protocol][ws022]")
{
    const auto session = routingSession();
    AudioDeviceDescription d;
    d.backend = "ASIO";
    d.inputDevice = "Volt";
    d.outputDevice = "Volt";
    d.inputNames = {"In 1", "In 2"};
    d.outputNames = {"Out 1", "Out 2"};
    d.sampleRates = {48000.0};
    d.bufferSizes = {64};
    d.defaultInputChannels = {1, 2};
    d.defaultOutputChannels = {1, 2};
    d.method = DescribeMethod::OpenDevice;
    StateInputs inputs{session, EditionLimits{}};
    inputs.audioDevice = &d;
    const auto state = buildStateDocument(inputs);
    const auto& audio = state["engine"]["audio"];
    CHECK(audio["inputDevice"] == "Volt");
    CHECK(audio["outputDevice"] == "Volt");
    CHECK(audio["device"]["inputNames"] == json::array({"In 1", "In 2"}));
    CHECK(audio["device"]["method"] == "openDevice");
    CHECK(audio["device"]["defaultInputChannels"] == json::array({1, 2}));
    CHECK(audio["device"]["error"].is_null());
}

TEST_CASE("ws022 codec: audio.listDevices and audio.describeDevice round trip and an empty object stays valid",
          "[protocol][ws022][codec]")
{
    ErrorInfo error;
    const auto old = parseCommand(R"({"type":"audio.listDevices","id":1,"data":{}})", error);
    REQUIRE(old.has_value());
    const auto& plain = std::get<AudioListDevices>(old->command);
    CHECK(plain.backend.empty());
    CHECK_FALSE(plain.detail);
    CHECK(serialize(ClientMessage{*old}).find(R"("data":{})") != std::string::npos);

    const auto withDetail =
        parseCommand(R"({"type":"audio.listDevices","id":2,"data":{"backend":"ASIO","detail":true}})", error);
    REQUIRE(withDetail.has_value());
    const auto& detailed = std::get<AudioListDevices>(withDetail->command);
    CHECK(detailed.backend == "ASIO");
    CHECK(detailed.detail);
    const auto again = parseCommand(serialize(ClientMessage{*withDetail}), error);
    REQUIRE(again.has_value());
    CHECK(std::get<AudioListDevices>(again->command).detail);

    const auto described = parseCommand(
        R"({"type":"audio.describeDevice","id":3,"data":{"backend":"Windows Audio","inputDevice":"Mic","outputDevice":"Speakers"}})",
        error);
    REQUIRE(described.has_value());
    const auto& c = std::get<AudioDescribeDevice>(described->command);
    CHECK(c.setup.backend == "Windows Audio");
    CHECK(c.setup.inputDevice == "Mic");
    CHECK(c.setup.outputDevice == "Speakers");
    const auto roundTrip = parseCommand(serialize(ClientMessage{*described}), error);
    REQUIRE(roundTrip.has_value());
    CHECK(std::get<AudioDescribeDevice>(roundTrip->command).setup.outputDevice == "Speakers");

    // backend es obligatorio en audio.describeDevice; audio.setDevice sigue aceptando inputDevice/outputDevice.
    CHECK_FALSE(
        parseCommand(R"({"type":"audio.describeDevice","id":4,"data":{"outputDevice":"x"}})", error).has_value());
    const auto set = parseCommand(
        R"({"type":"audio.setDevice","id":5,"data":{"backend":"Windows Audio","inputDevice":"Mic","outputDevice":"Speakers"}})",
        error);
    REQUIRE(set.has_value());
    CHECK(std::get<AudioSetDevice>(set->command).setup.inputDevice == "Mic");
    CHECK(std::get<AudioSetDevice>(set->command).setup.inputChannels.empty());
}
