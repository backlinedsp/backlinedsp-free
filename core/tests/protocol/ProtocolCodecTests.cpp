// Tests del codec JSON del protocolo (WS-017): docs/protocol.md <-> mensajes tipados.

#include "Ws025Support.h"
#include "backlinedsp/protocol/Codec.h"
#include "protocol/ClientOutbox.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <set>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
std::vector<Command> oneOfEachCommand()
{
    PluginRef ref;
    ref.format = PluginFormatId::Clap;
    ref.uid = "com.fabfilter.pro-q.4";

    ChannelSet channelSet;
    channelSet.channelId = ChannelId{1};
    channelSet.gainDb = -1.5f;
    channelSet.mute = true;
    channelSet.name = "Voz";

    EditorOpen editorOpen;
    editorOpen.nodeId = PluginId{2};
    editorOpen.placement = {1920, 0, 1280, 800, 1, false};
    editorOpen.focus = {true, 11872};

    AudioSetDevice setDevice;
    setDevice.setup.backend = "ASIO";
    setDevice.setup.inputDevice = "Volt";
    setDevice.setup.outputDevice = "Volt";
    setDevice.setup.inputChannels = {1, 2};

    PluginLoad load;
    load.channelId = ChannelId{2};
    load.slot = 0;
    load.ref = ref;

    SnapshotSetTrigger trigger;
    trigger.snapshotId = SnapshotId{2};
    trigger.midi = MidiProgramChange{1, 1};

    MetersSubscribe subscribe;
    subscribe.rateHz = 30;
    subscribe.points = {MeterPoint::PhysicalInput, MeterPoint::ChannelPost};

    std::vector<Command> all = {ParamSet{PluginId{2}, ParamId{1001}, 0.55f},
                                ParamGesture{PluginId{2}, ParamId{1001}, GesturePhase::Begin},
                                load,
                                PluginRemove{PluginId{3}},
                                PluginMove{PluginId{3}, ChannelId{1}, 1},
                                PluginBypass{PluginId{2}, true},
                                PluginReplace{PluginId{1}, ref},
                                PluginRename{PluginId{1}, "EQ voz"},
                                editorOpen,
                                EditorShow{PluginId{2}, {false, 11872}},
                                EditorHide{PluginId{2}},
                                EditorClose{PluginId{2}},
                                SnapshotSave{"Cancion 2"},
                                SnapshotUpdate{SnapshotId{1}},
                                SnapshotRecall{SnapshotId{2}},
                                SnapshotDelete{SnapshotId{2}},
                                SnapshotRename{SnapshotId{1}, "Balada"},
                                SnapshotMove{SnapshotId{2}, 0},
                                trigger,
                                ChannelAdd{"Teclado", {7, 8}, {7, 8}},
                                ChannelRemove{ChannelId{4}},
                                channelSet,
                                SessionNew{},
                                SessionLoad{"C:/Users/tecnico/bar.wstage"},
                                SessionSave{std::nullopt},
                                AudioListDevices{},
                                setDevice,
                                PluginsList{},
                                PluginsScan{true},
                                ScannerStart{{PluginFormatId::Vst3, PluginFormatId::Clap}, {"C:/Plugins extra"}, true},
                                ScannerCancel{},
                                PluginsCatalog{},
                                subscribe,
                                MetersUnsubscribe{},
                                StateGet{},
                                EngineShutdown{false}};
    for (const auto& command : testing::ws025Commands()) // WS-025: routing, show, control y lista negra
        all.push_back(command);
    // --- WS-038 ---
    all.push_back(ChainExportRfx{ChannelId{1}, "C:/Users/tecnico/voz.RfxChain", true});
    all.push_back(ChainImportRfx{ChannelId{2}, "C:/Users/tecnico/voz.RfxChain"});
    // --- fin WS-038 ---
    all.push_back(NetworkSet{true}); // WS-037
    // --- WS-025 (b) ---
    all.push_back(ChannelSolo{ChannelId{2}, true});
    all.push_back(AudioResetXruns{});
    all.push_back(SnapshotSetColour{SnapshotId{1}, 0xFFE5534Bu});
    all.push_back(SnapshotSetKeyTrigger{SnapshotId{1}, "ctrl+1"});
    all.push_back(PluginCopy{PluginId{2}, ChannelId{3}, 1});
    all.push_back(PluginCopy{PluginId{2}, ChannelId{3}, std::nullopt});
    // --- fin WS-025 (b) ---
    all.push_back(SessionSet{5.0f});                                                      // WS-048 (a)
    all.push_back(PanicSet{true});                                                        // WS-050 (a)
    all.push_back(DiagnosticsReport{"json", false});                                      // WS-051 (a)
    all.push_back(DiagnosticsSave{std::string("C:/Informes/diag.md"), "markdown", true}); // WS-051 (a)
    all.push_back(AudioLoopbackStart{2, 1, -12.0f});                                      // WS-054
    all.push_back(AudioLoopbackCancel{});                                                 // WS-054
    all.push_back(PluginThumbnail{PluginId{2}, std::nullopt, 320, true});                 // WS-086 (b)
    all.push_back(ChannelMove{ChannelId{3}, 0});                                          // WS-135
    all.push_back(SessionRevert{});                                                       // WS-249 (a)
    all.push_back(SessionRecentRemove{"C:/Sesiones/Gira norte.backline"});                // WS-249 (a)
    all.push_back(SessionRecentClear{});                                                  // WS-249 (a)
    all.push_back(AudioXrunLog{7});                                                       // WS-153
    all.push_back(SystemProcesses{20, "memory"});                                         // WS-159
    all.push_back(ChannelListenInput{ChannelId{2}, true});                                // WS-219 (b2)
    all.push_back(PluginListenBypass{PluginId{2}, true});                                 // WS-220 (a)
    all.push_back(ListenSet{std::vector<int>{3, 4}, std::string("afl"), -12.0f});         // WS-252 (b)
    all.push_back(ListenClear{});                                                         // WS-252 (b)
    all.push_back(SessionNew{"Untitled"});                                                // WS-348
    // --- WS-022 ---
    AudioListDevices detailed;
    detailed.backend = "ASIO";
    detailed.detail = true;
    all.push_back(detailed);
    AudioDescribeDevice describe;
    describe.setup.backend = "Windows Audio";
    describe.setup.inputDevice = "Mic";
    describe.setup.outputDevice = "Speakers";
    all.push_back(describe);
    // --- fin WS-022 ---
    all.push_back(ExtensionCommand{"test.probe.echo", R"({"a":1})"}); // WS-260 (e1)
    return all;
}
} // namespace

TEST_CASE("Codec: every command round-trips through JSON", "[protocol][codec]")
{
    const auto commands = oneOfEachCommand();
    std::set<std::string_view> types;
    for (const auto& command : commands)
        types.insert(commandType(command));
    REQUIRE(types.size() == std::variant_size_v<Command>);
    std::uint64_t id = 1;
    for (const auto& command : commands)
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{id, command}});
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        INFO(text);
        REQUIRE(parsed.has_value());
        const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
        REQUIRE(envelope != nullptr);
        CHECK(envelope->requestId == id);
        CHECK(commandType(envelope->command) == commandType(command));
        CHECK(serialize(*parsed) == text);
        ++id;
    }
}

TEST_CASE("Codec: a delta that replaces a value with null keeps the null", "[protocol][codec]")
{
    const std::string text =
        R"({"type":"delta","data":{"revision":7,"ops":[{"op":"replace","path":"/scanner/currentFile","value":null},)"
        R"({"op":"remove","path":"/x"}]}})";
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    const auto& delta = std::get<Delta>(*parsed);
    REQUIRE(delta.ops.size() == 2);
    CHECK(delta.ops[0].value == "null");
    CHECK(delta.ops[1].value.empty());
    CHECK(serialize(*parsed).find(R"("value":null)") != std::string::npos);
}

TEST_CASE("Codec: param.set example from docs/protocol.md is parsed", "[protocol][codec]")
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(
        R"({"type": "param.set", "id": 42, "data": {"nodeId": "pl2", "paramId": "1001", "value": 0.55}})", error);
    REQUIRE(parsed.has_value());
    const auto& envelope = std::get<CommandEnvelope>(*parsed);
    const auto& set = std::get<ParamSet>(envelope.command);
    CHECK(envelope.requestId == 42);
    CHECK(set.nodeId == PluginId{2});
    CHECK(set.paramId == ParamId{1001});
    CHECK(set.value == 0.55f);
}

TEST_CASE("Codec: hello and welcome keep versions, token and unlimited limits", "[protocol][codec]")
{
    Hello hello;
    hello.clientKind = ClientKind::Remote;
    hello.clientName = "iPad de FOH";
    hello.token = "q8Zr1v0kQ2yWm7Xc";
    ErrorInfo error;
    const auto parsedHello = parseClientMessage(serialize(ClientMessage{hello}), error);
    REQUIRE(parsedHello.has_value());
    const auto& back = std::get<Hello>(*parsedHello);
    CHECK(back.clientKind == ClientKind::Remote);
    CHECK(back.token == "q8Zr1v0kQ2yWm7Xc");
    CHECK(back.protocolVersion == kProtocolVersion);

    Welcome welcome;
    welcome.engineVersion = "0.1.0";
    welcome.product = "BacklineDSP Pro";
    welcome.instanceId = "7c1e4a52";
    welcome.clientId = 7;
    welcome.modules = {"pro.uno"};
    welcome.limits = EditionLimits::unlimited();
    const auto text = serialize(ServerMessage{welcome});
    CHECK(json::parse(text).at("data").at("limits").at("channels").is_null());
    const auto parsedWelcome = parseServerMessage(text, error);
    REQUIRE(parsedWelcome.has_value());
    const auto& w = std::get<Welcome>(*parsedWelcome);
    CHECK(isUnlimited(w.limits.channels));
    CHECK(w.modules == std::vector<std::string>{"pro.uno"});
    CHECK(w.clientId == 7);
}

TEST_CASE("Codec: server messages round-trip", "[protocol][codec]")
{
    Delta delta;
    delta.revision = 1235;
    delta.cause = DeltaCause{7, 42};
    delta.ops.push_back({DeltaOpKind::Replace, "/plugins/pl2/params/1001/value", "0.55"});
    delta.ops.push_back({DeltaOpKind::Remove, "/plugins/pl3", {}});

    Result failure;
    failure.requestId = 51;
    failure.ok = false;
    failure.revision = 1240;
    failure.error = ErrorInfo{ErrorCode::LimitPluginInstances, "Free admite 5", R"({"max":5,"used":5})"};

    MetersFrame meters;
    meters.seq = 3;
    meters.readings.push_back({{MeterPoint::PhysicalInput, 2, 0}, 0.5f, 0.25f});
    meters.readings.push_back({{MeterPoint::ChannelPost, 1, 0}, 0.75f, 0.5f});

    const std::vector<ServerMessage> messages{
        StateFull{12, R"({"a":1})"},
        delta,
        failure,
        ErrorMessage{ErrorInfo{ErrorCode::AuthInvalidToken, "Token no valido", {}}},
        Notice{NoticeLevel::Warning, "session.pluginMissing", "Falta TDR Nova"},
        meters,
        Pong{3021, 1241, 880411}};
    for (const auto& message : messages)
    {
        const auto text = serialize(message);
        ErrorInfo error;
        const auto parsed = parseServerMessage(text, error);
        INFO(text);
        REQUIRE(parsed.has_value());
        CHECK(serialize(*parsed) == text);
    }
}

TEST_CASE("Codec: unreadable and unknown messages give typed errors", "[protocol][codec]")
{
    ErrorInfo error;
    CHECK_FALSE(parseClientMessage("not json", error).has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);

    CHECK_FALSE(parseClientMessage(R"({"type":"nope","id":1,"data":{}})", error).has_value());
    CHECK(error.code == ErrorCode::ProtocolUnknownType);

    CHECK_FALSE(parseClientMessage(R"({"type":"param.set","data":{"nodeId":"pl1","paramId":"1","value":0.1}})", error)
                    .has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);

    CHECK_FALSE(
        parseClientMessage(R"({"type":"param.set","id":2,"data":{"nodeId":"zz","paramId":"1","value":0.1}})", error)
            .has_value());
    CHECK(error.code == ErrorCode::ProtocolBadMessage);
    CHECK(error.message.find("nodeId") != std::string::npos);
}

TEST_CASE("Outbox: a full queue drops deltas, asks for state.full and never drops results", "[protocol][outbox]")
{
    ClientOutbox outbox(3);
    CHECK(outbox.pushDroppable("d1"));
    CHECK(outbox.pushDroppable("d2"));
    outbox.pushReliable("result-1");
    CHECK(outbox.size() == 3);

    // La cola está llena: el delta se descarta, se vacían los deltas pendientes y se pide state.full.
    CHECK_FALSE(outbox.pushDroppable("d3"));
    CHECK(outbox.size() == 1);
    CHECK_FALSE(outbox.pushDroppable("d4")); // mientras la necesidad siga pendiente, los deltas se descartan
    CHECK(outbox.takeResyncRequest());
    CHECK_FALSE(outbox.takeResyncRequest()); // se consume una sola vez
    CHECK(outbox.pushDroppable("d5"));       // tras el state.full los deltas vuelven a fluir

    ClientOutbox::Item item;
    REQUIRE(outbox.pop(item, std::chrono::milliseconds(10)));
    CHECK(item.text == "result-1");
    REQUIRE(outbox.pop(item, std::chrono::milliseconds(10)));
    CHECK(item.text == "d5");
}
