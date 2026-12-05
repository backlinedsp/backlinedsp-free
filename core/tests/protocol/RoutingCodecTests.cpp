// Tests de WS-025 del codec: forma JSON de los comandos de routing, show, control y lista negra; sus errores tipados y
// la coherencia entre docs/protocol.md y Commands.h/Protocol.h. ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <regex>
#include <set>
#include <sstream>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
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

template <typename T> T parseAs(const std::string& text)
{
    ErrorInfo error;
    const auto envelope = parseCommand(text, error);
    INFO(text);
    REQUIRE(envelope.has_value());
    const auto* command = std::get_if<T>(&envelope->command);
    REQUIRE(command != nullptr);
    return *command;
}

ErrorCode parseFails(const std::string& text)
{
    ErrorInfo error;
    const auto envelope = parseCommand(text, error);
    INFO(text);
    REQUIRE_FALSE(envelope.has_value());
    return error.code;
}

template <std::size_t... I> std::set<std::string_view> commandTypesOf(std::index_sequence<I...>)
{
    return {std::string_view(std::variant_alternative_t<I, Command>::type)...};
}

std::string readDocs()
{
    std::ifstream in(WS_PROTOCOL_DOC, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws025 codec: routing.connect and routing.disconnect read endpoints and port", "[protocol][codec][routing]")
{
    const auto connect = parseAs<RoutingConnect>(
        R"({"type":"routing.connect","id":5,"data":{"channelId":"ch1","from":"ch2.in","to":"pl7","port":"sidechain"}})");
    CHECK(connect.channelId == ChannelId{1});
    CHECK(connect.from == Endpoint{EndpointKind::OtherIn, 2});
    CHECK(connect.to == Endpoint{EndpointKind::Plugin, 7});
    CHECK(connect.port == InputPort::Sidechain);

    const auto implicitPort = parseAs<RoutingDisconnect>(
        R"({"type":"routing.disconnect","id":6,"data":{"channelId":"ch3","from":"in","to":"nd4"}})");
    CHECK(implicitPort.from == Endpoint{EndpointKind::In, 0});
    CHECK(implicitPort.to == Endpoint{EndpointKind::Node, 4});
    CHECK(implicitPort.port == InputPort::Main);

    const auto toPre = parseAs<RoutingConnect>(
        R"({"type":"routing.connect","id":7,"data":{"channelId":"ch1","from":"pl1","to":"pre"}})");
    CHECK(toPre.to == Endpoint{EndpointKind::Pre, 0});
}

TEST_CASE("ws025 codec: send.add takes a bus or a key and send.set is partial", "[protocol][codec][routing]")
{
    const auto toBus =
        parseAs<SendAdd>(R"({"type":"send.add","id":1,"data":{"channelId":"ch1","to":{"bus":"ch5"},"pre":true}})");
    CHECK(toBus.toBus == ChannelId{5});
    CHECK_FALSE(toBus.toSidechain.isValid());
    CHECK(toBus.pre);

    const auto toKey =
        parseAs<SendAdd>(R"({"type":"send.add","id":2,"data":{"channelId":"ch2","to":{"sidechain":"pl3"}}})");
    CHECK(toKey.toSidechain == PluginId{3});
    CHECK_FALSE(toKey.toBus.isValid());
    CHECK_FALSE(toKey.pre);

    const auto partial =
        parseAs<SendSet>(R"({"type":"send.set","id":3,"data":{"channelId":"ch1","nodeId":"nd7","gainDb":-6.5}})");
    CHECK(partial.nodeId == makeNodeId(NodeSpace::Host, 7));
    REQUIRE(partial.gainDb.has_value());
    CHECK(*partial.gainDb == -6.5f);
    CHECK_FALSE(partial.mute.has_value());
    CHECK_FALSE(partial.pre.has_value());

    const auto bus = parseAs<ChannelAddBus>(R"({"type":"channel.addBus","id":4,"data":{"name":"FX","width":1}})");
    CHECK(bus.name == "FX");
    CHECK(bus.width == 1);
    CHECK(bus.out.empty());
}

TEST_CASE("ws025 codec: control commands read sources, actions and ports", "[protocol][codec][control]")
{
    const auto add = parseAs<ControlBindingAdd>(
        R"({"type":"control.binding.add","id":1,"data":{"source":"pc:1:5:b129","action":{"kind":"recallSnapshot","snapshot":"sn2"},"label":"Cancion 2"}})");
    CHECK(toString(add.source) == "pc:1:5:b129");
    CHECK(add.action.kind == ControlActionKind::RecallSnapshot);
    CHECK(add.action.snapshot == SnapshotId{2});
    CHECK(add.label == "Cancion 2");

    const auto learn = parseAs<ControlLearnStart>(
        R"({"type":"control.learn.start","id":2,"data":{"action":{"kind":"setParam","node":"pl2","param":"1001","min":0.2,"max":0.8,"inverted":true}}})");
    CHECK(learn.action.kind == ControlActionKind::SetParam);
    CHECK(learn.action.param.plugin == PluginId{2});
    CHECK(learn.action.inverted);
    CHECK(learn.label.empty());

    const auto update = parseAs<ControlBindingUpdate>(
        R"({"type":"control.binding.update","id":3,"data":{"bindingId":"bd4","label":"Otro"}})");
    CHECK(update.bindingId == 4);
    CHECK_FALSE(update.source.has_value());
    CHECK_FALSE(update.action.has_value());
    CHECK(update.label == "Otro");

    const auto osc = parseAs<ControlSetOsc>(
        R"({"type":"control.setOsc","id":4,"data":{"enabled":true,"inPort":9000,"outHost":"192.168.1.20","outPort":9001}})");
    CHECK(osc.osc.enabled);
    CHECK(osc.osc.inPort == 9000);
    CHECK(osc.osc.outHost == "192.168.1.20");

    CHECK(
        parseAs<ScannerUnblacklist>(R"({"type":"scanner.unblacklist","id":5,"data":{"path":"C:/P/malo.vst3"}})").path ==
        "C:/P/malo.vst3");
    CHECK(parseAs<ShowSet>(R"({"type":"show.set","id":6,"data":{"on":true}})").on);
}

TEST_CASE("ws025 codec: malformed new commands give typed errors", "[protocol][codec]")
{
    CHECK(parseFails(R"({"type":"routing.connect","id":1,"data":{"channelId":"ch1","from":"zz","to":"pl1"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(
              R"({"type":"routing.connect","id":1,"data":{"channelId":"ch1","from":"in","to":"pl1","port":"x"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"routing.connect","id":1,"data":{"channelId":"ch1","from":"in"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"routing.addNode","id":1,"data":{"channelId":"ch1","kind":"send"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"routing.removeNode","id":1,"data":{"channelId":"ch1","nodeId":"pl3"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"send.add","id":1,"data":{"channelId":"ch1","to":{"bus":"ch5","sidechain":"pl1"}}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"send.add","id":1,"data":{"channelId":"ch1","to":{}}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"control.setOsc","id":1,"data":{"enabled":true,"outPort":0}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"control.setOsc","id":1,"data":{"enabled":true,"inPort":70000}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"control.binding.remove","id":1,"data":{"bindingId":"sn1"}})") ==
          ErrorCode::ProtocolBadMessage);
    CHECK(parseFails(R"({"type":"control.learn.start","id":1,"data":{"action":{"kind":"nope"}}})") ==
          ErrorCode::ProtocolBadMessage);
    // Un origen MIDI ilegible tiene su propio codigo.
    CHECK(
        parseFails(
            R"({"type":"control.binding.add","id":1,"data":{"source":"pc:99:1","action":{"kind":"stepSnapshot","step":1}}})") ==
        ErrorCode::ControlInvalidSource);
}

TEST_CASE("ws025 codec: new error codes keep their stable names", "[protocol][codec]")
{
    CHECK(toString(ErrorCode::NotFoundEndpoint) == "notFound.endpoint");
    CHECK(toString(ErrorCode::NotFoundConnection) == "notFound.connection");
    CHECK(toString(ErrorCode::RoutingCycle) == "routing.cycle");
    CHECK(toString(ErrorCode::RoutingNoSidechain) == "routing.noSidechain");
    CHECK(toString(ErrorCode::RoutingNotLinear) == "routing.notLinear");
    CHECK(toString(ErrorCode::RoutingBadEndpoint) == "routing.badEndpoint");
    CHECK(toString(ErrorCode::ControlInvalidSource) == "control.invalidSource");
    CHECK(toString(ErrorCode::ControlNotFoundBinding) == "control.notFoundBinding");
    CHECK(toString(ErrorCode::ControlDeviceNotFound) == "control.deviceNotFound");
    CHECK(toString(ErrorCode::ControlOscPortBusy) == "control.oscPortBusy");
    CHECK(toString(ErrorCode::ShowLocked) == "show.locked");

    Result result;
    result.requestId = 9;
    result.error = ErrorInfo{ErrorCode::RoutingCycle, "ciclo", {}};
    const auto text = serialize(ServerMessage{result});
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    REQUIRE(parsed.has_value());
    CHECK(std::get<Result>(*parsed).error->code == ErrorCode::RoutingCycle);
}

TEST_CASE("ws025 docs/protocol.md lists every command type and error code, and only real ones", "[protocol][docs]")
{
    const auto docs = readDocs();
    const auto types = commandTypesOf(std::make_index_sequence<std::variant_size_v<Command>>{});

    for (const auto type : types)
    {
        INFO("comando sin documentar: " << type);
        CHECK(docs.find("`" + std::string(type) + "`") != std::string::npos);
    }
    for (const auto code : kErrorCodeNames)
    {
        INFO("codigo de error sin documentar: " << code);
        CHECK(docs.find("`" + std::string(code) + "`") != std::string::npos);
    }

    // Todo `{"type": "x"` de los ejemplos es un mensaje conocido o un comando real.
    const std::set<std::string> messages{"hello",  "welcome", "state.full", "delta", "result", "error",
                                         "notice", "meters",  "ping",       "pong",  "bye"};
    const std::regex example(R"re(\{"type": "([A-Za-z]+\.[A-Za-z.]+)")re"); // todo comando lleva un punto
    for (std::sregex_iterator it(docs.begin(), docs.end(), example), end; it != end; ++it)
    {
        const auto type = (*it)[1].str();
        INFO("ejemplo con un type desconocido: " << type);
        CHECK((messages.count(type) != 0 || types.count(type) != 0));
    }
}
