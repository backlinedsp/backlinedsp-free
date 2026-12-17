// WS-334 (fase 2a1 y 2a2): errores de órdenes provocados de verdad (editor de sesión) y avisos del motor de pruebas con
// el plugin de fallos de WS-264. (1) Cada error con `args` es un objeto y el catálogo `es` reconstruye su `message`;
// los sitios excluidos por la regla de clasificación salen sin `args`. (2) Instantánea de los textos en español: con la
// variable de entorno WS334_DUMP_DIR apuntando a una carpeta (dentro de `build/`) escribe `mensajes.txt` (una línea por
// aviso o error) y `args.txt`; sirve para demostrar que la migración a EngineTexts no cambia ni un carácter. Sin la
// variable, el segundo caso se omite (SKIP). No comprueba inglés. 2a2 añade los errores `notFound.*`, `session.*`,
// `control.*`, `show.locked`, `plugin.noEditor`/`noThumbnail` y los de un motor real (TestEngine).
// Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "../control/PortBlocker.h"
#include "../protocol/Ws025Support.h"
#include "../session/Ws334SessionCorpus.h" // WS-334 (fase 4ab): corpus de sesiones dañadas
#include "TestTmp.h"
#include "Ws056Support.h"
#include "audio/AsioProbe.h"
#include "audio/DeviceCatalog.h"
#include "audio/DeviceProber.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/session/PluginPlacement.h"
#include "control/ControlService.h"
#include "engine/AudioCommands.h" // audioDeviceDescriptionJson
#include "engine/AudioHost.h"
#include "engine/AudioState.h"
#include "engine/SessionEditor.h"
#include "plugins/ParamProjection.h"
#include "protocol/Env.h"

#include "FaultyPluginFormat.h" // tras los anteriores: usa PluginModel y ParamProjection sin incluirlos

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;

namespace
{
struct Dump
{
    std::vector<std::string> lines;
    std::vector<std::string> argsLines;
    std::size_t withArgs = 0;
    std::size_t withoutArgs = 0;

    /// WS-334 (2a1): un error con `args` tiene que ser un objeto y el catálogo `es` tiene que reconstruir su `message`.
    void checkArgs(const std::string& label, ErrorCode code, const std::string& message, const std::string& args)
    {
        if (args.empty())
        {
            ++withoutArgs;
            argsLines.push_back(label + " | " + std::string(toString(code)) + " | (sin args)");
            return;
        }
        ++withArgs;
        argsLines.push_back(label + " | " + std::string(toString(code)) + " | " + args);
        INFO(label << " | " << args << " | " << message);
        REQUIRE(nlohmann::json::parse(args).is_object());
        const auto text = i18n::trJson("engine.error." + std::string(toString(code)), args);
        REQUIRE(text.has_value());
        CHECK(*text == message);
    }

    void error(const std::string& label, const EditOutcome& outcome)
    {
        if (!outcome.error)
        {
            lines.push_back(label + " | OK (sin error)");
            return;
        }
        lines.push_back(label + " | " + std::string(toString(outcome.error->code)) + " | " + outcome.error->message +
                        " | details=" + outcome.error->details);
        checkArgs(label, outcome.error->code, outcome.error->message, outcome.error->args);
    }

    void errorInfo(const std::string& label, const std::optional<ErrorInfo>& info)
    {
        if (!info)
        {
            lines.push_back(label + " | sin error");
            return;
        }
        lines.push_back(label + " | " + std::string(toString(info->code)) + " | " + info->message +
                        " | details=" + info->details);
        checkArgs(label, info->code, info->message, info->args);
    }

    void limit(const std::string& label, const std::optional<LimitError>& error)
    {
        if (!error)
        {
            lines.push_back(label + " | sin error");
            return;
        }
        lines.push_back(label + " | " + std::string(toString(error->code)) + " | " + error->message +
                        " | used=" + std::to_string(error->used) + " max=" + std::to_string(error->max));
        checkArgs(label, error->code, error->message, error->args);
    }

    /// WS-334 (3a): un texto de estado con causa: publica `<campo>Code` y `<campo>Args`, y el catálogo `es` los
    /// recompone en el mismo texto. Sin causa (texto de un driver o sin forma) no hay nada que componer.
    void status(const std::string& label, const std::string& text, const std::string& causeText,
                engine_texts::StatusField field)
    {
        const auto published = engine_texts::statusPublish(field, causeText);
        if (published.code.empty())
        {
            ++withoutArgs;
            argsLines.push_back(label + " | (sin forma)");
            return;
        }
        ++withArgs;
        argsLines.push_back(label + " | " + published.code + " | " + published.args);
        INFO(label << " | " << published.args << " | " << text);
        REQUIRE(nlohmann::json::parse(published.args).is_object());
        const auto composed = i18n::trJson("engine.status." + published.code, published.args);
        REQUIRE(composed.has_value());
        CHECK(*composed == text);
        CHECK(engine_texts::statusMessage(causeText) == text);
    }

    /// WS-334 (3a): un aviso del estado del dispositivo con `args` se recompone con el catálogo `es`.
    void noticeArgs(const std::string& label, const Notice& notice)
    {
        if (notice.args.empty())
        {
            ++withoutArgs;
            argsLines.push_back(label + " | " + notice.code + " | (sin args)");
            return;
        }
        ++withArgs;
        argsLines.push_back(label + " | " + notice.code + " | " + notice.args);
        INFO(label << " | " << notice.args << " | " << notice.message);
        REQUIRE(nlohmann::json::parse(notice.args).is_object());
        const auto text = i18n::trJson("engine.notice." + notice.code, notice.args);
        REQUIRE(text.has_value());
        CHECK(*text == notice.message);
    }

    /// WS-334 (3a): una línea de texto sin más (textos de estado y de dispositivo).
    void text(const std::string& label, const std::string& text)
    {
        lines.push_back(label + " | " + text);
    }

    void notices(const std::string& label, const std::vector<Notice>& notices)
    {
        for (const auto& notice : notices)
            lines.push_back(label + " | " + notice.code + " | " + notice.message);
    }

    /// WS-334 (2a3): un aviso con `args` se recompone con el catálogo `es` y da su `message`.
    void noticesChecked(const std::string& label, const std::vector<Notice>& notices)
    {
        for (const auto& notice : notices)
        {
            lines.push_back(label + " | " + notice.code + " | " + notice.message);
            if (notice.args.empty())
            {
                ++withoutArgs;
                argsLines.push_back(label + " | " + notice.code + " | (sin args)");
                continue;
            }
            ++withArgs;
            argsLines.push_back(label + " | " + notice.code + " | " + notice.args);
            INFO(label << " | " << notice.args << " | " << notice.message);
            REQUIRE(nlohmann::json::parse(notice.args).is_object());
            const auto text = i18n::trJson("engine.notice." + notice.code, notice.args);
            REQUIRE(text.has_value());
            CHECK(*text == notice.message);
        }
    }
};

struct Fixture
{
    explicit Fixture(EditionLimits l = {}) : limits(l), editor(session, limits)
    {
    }

    EditOutcome run(const Command& command)
    {
        return editor.apply(command);
    }

    ChannelModel& channel(std::uint32_t id)
    {
        for (auto& c : session.channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente");
        return session.channels.front();
    }

    SessionModel session = routingSession();
    EditionLimits limits;
    SessionEditor editor;
};

const Endpoint kIn{EndpointKind::In, 0};
const Endpoint kPre{EndpointKind::Pre, 0};
const Endpoint kTrim{EndpointKind::Trim, 0};

Endpoint pl(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
Endpoint nd(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}
Endpoint otherIn(std::uint32_t n)
{
    return {EndpointKind::OtherIn, n};
}

SendAdd sendTo(std::uint32_t from, std::uint32_t bus, std::uint32_t key = 0, std::optional<Endpoint> tap = {})
{
    SendAdd c;
    c.channelId = ChannelId{from};
    c.toBus = ChannelId{bus};
    c.toSidechain = PluginId{key};
    c.from = tap;
    return c;
}

ChannelSet setOutBus(std::uint32_t channel, std::uint32_t bus)
{
    ChannelSet c;
    c.channelId = ChannelId{channel};
    c.outBus = ChannelId{bus};
    return c;
}

EditOutcome load(Fixture& f, const PluginPlace& place, std::uint32_t channelId = 1)
{
    PluginLoad command;
    command.channelId = ChannelId{channelId};
    command.ref.format = PluginFormatId::Vst3;
    command.ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    command.ref.name = "Nuevo";
    command.place = place;
    return f.run(command);
}

void dumpEditorErrors(Dump& d)
{
    const auto connect = [](Fixture& f, std::uint32_t ch, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
    { return f.run(RoutingConnect{ChannelId{ch}, from, to, port}); };
    {
        Fixture f;
        d.error("routing.cycle connect pl2->pl1", connect(f, 1, pl(2), pl(1)));
        d.error("routing.badEndpoint source pre", connect(f, 1, kPre, pl(1)));
        d.error("routing.badEndpoint source trim", connect(f, 1, kTrim, kPre));
        d.error("routing.badEndpoint target in", connect(f, 1, pl(1), kIn));
        d.error("routing.badEndpoint target otherIn", connect(f, 1, pl(1), otherIn(2)));
        d.error("routing.badEndpoint plugin not in chain", connect(f, 2, kIn, pl(2)));
        d.error("routing.badEndpoint sidechain to pre", connect(f, 1, otherIn(2), kPre, InputPort::Sidechain));
        f.session.plugins[1].sidechainChannels = 0;
        d.error("routing.noSidechain connect", connect(f, 1, otherIn(2), pl(2), InputPort::Sidechain));
        d.error("routing.noSidechain send", f.run(sendTo(3, 0, 2)));
    }
    {
        Fixture f;
        d.error("routing.badEndpoint last connection", f.run(RoutingDisconnect{ChannelId{2}, kIn, kPre}));
        d.error("routing.badEndpoint send to non bus", f.run(sendTo(1, 3)));
        d.error("routing.cycle bus to itself (send)", f.run(sendTo(5, 5)));
        d.error("routing.badEndpoint outBus not a bus", f.run(setOutBus(1, 2)));
        d.error("routing.cycle outBus self", f.run(setOutBus(5, 5)));
        d.error("routing.badEndpoint tap otherIn", f.run(sendTo(1, 5, 0, otherIn(2))));
        REQUIRE(f.run(RoutingAddNode{ChannelId{2}, HostNodeKind::Sum}).ok());
        const auto otherNode = nodeNumber(f.channel(2).nodes.back().id);
        d.error("routing.badEndpoint tap node of another channel", f.run(sendTo(1, 5, 0, nd(otherNode))));
        REQUIRE(f.run(sendTo(2, 5)).ok());
        const auto otherSend = nodeNumber(f.channel(2).sends.back().id);
        d.error("routing.badEndpoint tap send of another channel", f.run(sendTo(1, 5, 0, nd(otherSend))));
        const auto own = makeNodeId(NodeSpace::Host, f.session.nextId.nd++);
        f.channel(1).nodes.push_back({own, HostNodeKind::Send});
        d.error("routing.badEndpoint tap own send node", f.run(sendTo(1, 5, 0, nd(nodeNumber(own)))));
        REQUIRE(f.run(sendTo(1, 5)).ok());
        SendSet set;
        set.channelId = ChannelId{1};
        set.nodeId = f.channel(1).sends.back().id;
        set.from = otherIn(3);
        d.error("routing.badEndpoint send.set tap otherIn", f.run(set));
    }
    {
        Fixture f;
        REQUIRE(f.run(RoutingConnect{ChannelId{1}, kIn, pl(2), InputPort::Main}).ok());
        d.error("routing.notLinear", f.run(RoutingToLinear{ChannelId{1}}));
    }
    {
        Fixture f;
        REQUIRE(f.run(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum}).ok());
        const auto node = f.channel(1).nodes.back().id;
        const auto number = nodeNumber(node);
        REQUIRE(connect(f, 1, kIn, nd(number)).ok());
        REQUIRE(connect(f, 1, pl(1), nd(number)).ok());
        d.error("routing.badEndpoint node has branches", f.run(RoutingRemoveNode{ChannelId{1}, node}));
    }
    {
        Fixture f;
        d.error("placement parallelWith pl3 (other channel)", load(f, {PluginPlace::Kind::ParallelWith, pl(3)}));
        d.error("placement after pl3 (other channel)", load(f, {PluginPlace::Kind::After, pl(3)}));
        d.error("placement after pre", load(f, {PluginPlace::Kind::After, kPre}));
        d.error("placement after trim", load(f, {PluginPlace::Kind::After, kTrim}));
        d.error("placement after otherIn", load(f, {PluginPlace::Kind::After, otherIn(2)}));
        d.error("placement parallelWith in", load(f, {PluginPlace::Kind::ParallelWith, kIn}));
        REQUIRE(f.run(RoutingAddNode{ChannelId{1}, HostNodeKind::Sum}).ok());
        d.error("placement parallelWith node",
                load(f, {PluginPlace::Kind::ParallelWith, nd(nodeNumber(f.channel(1).nodes.back().id))}));
    }
    {
        Fixture f;
        REQUIRE(connect(f, 1, kIn, pl(2)).ok());
        REQUIRE(f.run(RoutingDisconnect{ChannelId{1}, pl(2), kPre}).ok());
        d.error("placement parallelWith without ports", load(f, {PluginPlace::Kind::ParallelWith, pl(2)}));
    }
    {
        // Sin forma, por la regla de clasificación: un cliente mal hecho (protocol.*).
        Fixture f;
        d.error("excluded protocol.badMessage (width)", f.run(ChannelAddBus{"x", 3, {}}));
        d.error("notFound.channel (send.add)", f.run(sendTo(99, 5)));
    }
    {
        Fixture f;
        ListenSet listen;
        listen.out = std::vector<int>{1, 2};
        d.error("routing.listenOverlap listen.set", f.run(listen));
        d.errorInfo("routing.listenOverlap checkOutAgainstListen",
                    [&]
                    {
                        Fixture g;
                        g.session.listen.outputs = {7, 8};
                        return checkOutAgainstListen(g.session, {8});
                    }());
    }
}

void dumpLimits(Dump& d)
{
    {
        Fixture f(kReferenceLimits);
        d.error("limit.channels addBus", f.run(ChannelAddBus{"Bus", 2, {}}));
        PluginLoad plain;
        plain.channelId = ChannelId{5};
        plain.ref.format = PluginFormatId::Vst3;
        plain.ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
        plain.ref.name = "Nuevo";
        d.error("limit.channels inactive plugin.load", f.run(plain));
        d.error("limit.channels inactive routing.connect", f.run(RoutingConnect{ChannelId{5}, kIn, kPre}));
        d.error("limit.channels inactive routing.toLinear", f.run(RoutingToLinear{ChannelId{5}}));

        d.limit("checkCanAddChannel", checkCanAddChannel(f.session, kReferenceLimits));
        d.limit("checkCanAddPlugin", checkCanAddPlugin(f.session, EditionLimits{EditionLimits::kUnlimited, 2, 1}));
        d.limit("checkCanAddRemoteClient", checkCanAddRemoteClient(1, kReferenceLimits));
    }
    {
        Fixture f(EditionLimits{EditionLimits::kUnlimited, 2, EditionLimits::kUnlimited});
        d.error("limit.pluginInstances plugin.load", load(f, {PluginPlace::Kind::After, pl(1)}));
    }
}

// --- WS-334 (2a2): el resto de errores de órdenes, en el editor y en un motor real ---
void dumpMoreEditorErrors(Dump& d)
{
    const auto connect = [](Fixture& f, std::uint32_t ch, Endpoint from, Endpoint to, InputPort port = InputPort::Main)
    { return f.run(RoutingConnect{ChannelId{ch}, from, to, port}); };
    {
        Fixture f;
        d.error("notFound.channel routing.connect", connect(f, 99, kIn, kPre));
        d.error("notFound.endpoint channel", connect(f, 1, otherIn(99), pl(1)));
        d.error("notFound.endpoint plugin", connect(f, 1, kIn, pl(99)));
        d.error("notFound.endpoint node in channel", connect(f, 1, kIn, nd(99)));
        d.error("notFound.connection", f.run(RoutingDisconnect{ChannelId{1}, kIn, pl(2)}));
        d.error("notFound.node routing.removeNode",
                f.run(RoutingRemoveNode{ChannelId{1}, makeNodeId(NodeSpace::Host, 99)}));
        d.error("notFound.node send.add key", f.run(sendTo(1, 0, 99)));
        auto stray = f.session.plugins.front();
        stray.id = PluginId{9};
        f.session.plugins.push_back(stray);
        d.error("notFound.endpoint plugin not in any chain", f.run(sendTo(1, 0, 9)));
        d.error("notFound.node plugin.load after pl99", load(f, {PluginPlace::Kind::After, pl(99)}));
        d.error("notFound.node plugin.load after nd99", load(f, {PluginPlace::Kind::After, nd(99)}));
    }
    {
        Fixture f;
        d.error("notFound.node param.set", f.run(ParamSet{PluginId{99}, ParamId{1}, 0.5f}));
        d.error("notFound.param param.set", f.run(ParamSet{PluginId{1}, ParamId{999999}, 0.5f}));
        d.error("notFound.snapshot snapshot.recall", f.run(SnapshotRecall{SnapshotId{99}}));
        d.error("control.notFoundBinding binding.remove", f.run(ControlBindingRemove{99}));
        d.error("control.invalidSource binding.add",
                f.run(ControlBindingAdd{MidiSource{MidiSourceKind::ControlChange, 20, 7, std::nullopt}, ControlAction{},
                                        "x"}));
        const MidiSource good{MidiSourceKind::ControlChange, 1, 7, std::nullopt};
        ControlAction recall;
        recall.snapshot = SnapshotId{99};
        d.error("notFound.snapshot binding.add", f.run(ControlBindingAdd{good, recall, "x"}));
        ControlAction param;
        param.kind = ControlActionKind::SetParam;
        param.param = {PluginId{99}, ParamId{1}};
        d.error("notFound.node binding.add param", f.run(ControlBindingAdd{good, param, "x"}));
        param.param = {PluginId{1}, ParamId{999999}};
        d.error("notFound.param binding.add", f.run(ControlBindingAdd{good, param, "x"}));
        ControlAction bypass;
        bypass.kind = ControlActionKind::SetBypass;
        bypass.plugin = PluginId{99};
        d.error("notFound.node binding.add bypass", f.run(ControlBindingAdd{good, bypass, "x"}));
        ControlAction mute;
        mute.kind = ControlActionKind::SetMute;
        mute.channel = ChannelId{99};
        d.error("notFound.channel binding.add mute", f.run(ControlBindingAdd{good, mute, "x"}));
        ListenSet pointOnly;
        pointOnly.point = "pfl";
        d.error("protocol.badMessage listen.set without listen", f.run(pointOnly));
        SessionSet budget;
        budget.latencyBudgetMs = 5000.0f;
        d.error("protocol.badMessage session.set latencyBudgetMs", f.run(budget));
    }
}

void dumpEngineErrors(Dump& d)
{
    testing::TestEngine e(routingSession());
    const auto fixed = (std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "no-existe.backline").generic_string();
    d.errorInfo("notFound.channel channel.solo", e.call(ChannelSolo{ChannelId{99}, true}).error);
    d.errorInfo("notFound.channel channel.listenInput", e.call(ChannelListenInput{ChannelId{99}, true}).error);
    d.errorInfo("notFound.node plugin.listenBypass", e.call(PluginListenBypass{PluginId{99}, true}).error);
    d.errorInfo("notFound.node param.gesture",
                e.call(ParamGesture{PluginId{99}, ParamId{1}, GesturePhase::Begin}).error);
    d.errorInfo("notFound.param param.gesture",
                e.call(ParamGesture{PluginId{1}, ParamId{999999}, GesturePhase::Begin}).error);
    PluginThumbnail byNode;
    byNode.nodeId = PluginId{99};
    d.errorInfo("notFound.node plugin.thumbnail", e.call(byNode).error);
    byNode.nodeId = PluginId{1};
    d.errorInfo("plugin.noThumbnail plugin.thumbnail", e.call(byNode).error);
    PluginThumbnail byRef;
    byRef.ref = PluginRef{};
    byRef.ref->format = PluginFormatId::Vst3;
    byRef.ref->uid = "SIN-CATALOGO";
    d.errorInfo("notFound.plugin plugin.thumbnail", e.call(byRef).error);
    d.errorInfo("plugin.noEditor editor.open", e.call(EditorOpen{PluginId{1}, {}, {}}).error);
    d.errorInfo("notFound.node editor.open", e.call(EditorOpen{PluginId{99}, {}, {}}).error);
    d.errorInfo("notFound.blacklist scanner.unblacklist", e.call(ScannerUnblacklist{fixed}).error);
    d.errorInfo("control.deviceNotFound control.setDevice", e.call(ControlSetDevice{"Controlador inexistente"}).error);
    d.errorInfo("session.io session.load", e.call(SessionLoad{fixed}).error);
    d.errorInfo("session.nothingToRevert session.revert", e.call(SessionRevert{}).error);
    d.errorInfo("notFound.channel chain.exportRfx", e.call(ChainExportRfx{ChannelId{99}, fixed, false}).error);
    d.errorInfo("session.io chain.importRfx", e.call(ChainImportRfx{ChannelId{1}, fixed, std::nullopt}).error);
    REQUIRE(e.call(ShowSet{true}).ok);
    d.errorInfo("show.locked routing.toLinear", e.call(RoutingToLinear{ChannelId{1}}).error);
    REQUIRE(e.call(ShowSet{false}).ok);
}

// --- Avisos del motor (motor de pruebas con el plugin de fallos de WS-264) ---
struct FaultyRig
{
    explicit FaultyRig(std::shared_ptr<testing::FaultPlan> planIn)
        : plan(std::move(planIn)), rig(ws056::RigOptions{.foregroundGuardian = false})
    {
        rig.catalog.entries.push_back(testing::faultyDescription());
        auto owned = std::make_unique<testing::FaultyFormat>(plan);
        format = owned.get();
        rig.extraFormats.push_back(std::move(owned));
        rig.session.audio.sampleRate = 48000.0;
        rig.session.channels = {ws056::channel(1, {1}, {1}, {1})};
        rig.session.plugins = {testing::faultyPluginModel(1)};
        rig.session.nextId = {2, 2, 1, 1};
    }

    void cycle(int times = 3)
    {
        for (int i = 0; i < times; ++i)
        {
            rig.render(4);
            rig.tick();
        }
    }

    std::shared_ptr<testing::FaultPlan> plan;
    ws056::HostRig rig;
    testing::FaultyFormat* format = nullptr;
};

void dumpNotices(Dump& d)
{
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepareRejects = true;
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("loadFailed rejected", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->prepare = 1;
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("loadFailed prepare threw", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->instantiate = 1;
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("loadFailed instantiate threw", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->asyncInstantiate = true;
        plan->asyncWithoutInstance = true;
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        REQUIRE(e.format->deliverArrivals() == 1u);
        e.cycle();
        d.notices("loadFailed loader text", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->valueToText = 1;
        plan->setValue = 1;
        plan->hasEditor = 1;
        plan->events = 1;
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        e.cycle(6);
        d.notices("exception valueToText/setValue/hasEditor/events", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        FaultyRig e(plan);
        PluginState other;
        other.codec = "otro-codec";
        e.rig.session.plugins.front().state = other;
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("stateRejected", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->setState = 1;
        FaultyRig e(plan);
        PluginState blob;
        blob.codec = "ws264";
        blob.data.push_back(static_cast<std::byte>('0'));
        e.rig.session.plugins.front().state = blob;
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("stateRejected threw", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        FaultyRig e(plan);
        auto other = testing::faultyDescription();
        other.ref.uid = "ws334.other";
        other.ref.name = "Otro";
        e.rig.catalog.entries = {other};
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("notInCatalog", e.rig.notices);
    }
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        FaultyRig e(plan);
        e.rig.catalog.entries.clear();
        REQUIRE(e.rig.start());
        e.cycle();
        d.notices("notInCatalog empty catalog", e.rig.notices);
    }
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1}, {1})};
        rig.session.plugins = {pluginModel(1, fakeRef(kFakeNaN))};
        rig.session.nextId = {2, 2, 1, 1};
        REQUIRE(rig.start());
        rig.render(20);
        rig.tick();
        rig.tick();
        d.notices("nonFinite", rig.notices);
    }
    {
        using namespace backlinedsp::ws056;
        RigOptions options;
        options.testPlugin.latencyAfterPrepare = 37;
        HostRig rig(options);
        rig.catalog.entries[0].latencySamples48k = 500;
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId = {2, 1, 1, 1};
        REQUIRE(rig.start());
        rig.notices.clear();
        REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
        rig.pump();
        d.notices("latencyDiffers", rig.notices);
    }
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2}), channel(3, {1, 2, 2}, {2})};
        rig.session.channels[1].name = "Voz";
        rig.session.channels[2].name.clear();
        rig.session.nextId.ch = 4;
        REQUIRE(rig.start());
        d.notices("channelRejected", rig.notices);
    }
}
// --- Fase 2a3: motivos con forma (OSC, escrituras a disco, apertura de sesión), slot/index y loopback ---
std::vector<Notice> startupNotices(testing::TestEngine& e)
{
    std::vector<ServerMessage> seen;
    e.call(StateGet{}, &seen);
    std::vector<Notice> found;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message))
            found.push_back(*notice);
    return found;
}

void writeText(const std::filesystem::path& file, const std::string& text)
{
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << text;
}

void dumpPhase2a3(Dump& d)
{
    namespace fs = std::filesystem;
    testing::ScratchDir scratch("ws334f"); // dentro del repositorio (build/<preset>/t/): se borra sólo ella
    const fs::path root = scratch.path();
    std::uint16_t busyPort = 0;
    const auto firstLine = d.lines.size();
    const auto firstArgs = d.argsLines.size();
    {
        Fixture f;
        PluginLoad slot;
        slot.channelId = ChannelId{1};
        slot.slot = 99;
        slot.ref.format = PluginFormatId::Vst3;
        slot.ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
        slot.ref.name = "Nuevo";
        d.error("protocol.badMessage slot plugin.load", f.run(slot));
        d.error("protocol.badMessage slot plugin.copy", f.run(PluginCopy{PluginId{1}, ChannelId{1}, 99}));
        d.error("protocol.badMessage slot plugin.move", f.run(PluginMove{PluginId{1}, ChannelId{1}, 99}));
        d.error("protocol.badMessage index channel.move", f.run(ChannelMove{ChannelId{1}, 99}));
        d.error("protocol.badMessage index channel.move negative", f.run(ChannelMove{ChannelId{1}, -1}));
        d.error("protocol.badMessage index snapshot.move", f.run(SnapshotMove{SnapshotId{1}, 99}));
    }
    {
        using namespace backlinedsp::ws056;
        RigOptions options;
        options.loopback.enabled = true;
        options.loopback.output = 1;
        options.loopback.input = 1;
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {2}), channel(2, {2}, {1})};
        rig.session.nextId = {3, 1, 1, 1};
        REQUIRE(rig.start());
        AudioLoopbackStart request;
        request.output = 5;
        d.error("protocol.badMessage loopback output closed", rig.host->startLoopback(request));
        request = {};
        request.input = 3;
        d.error("protocol.badMessage loopback input closed", rig.host->startLoopback(request));
    }
    {
        testing::TestEngine e(routingSession());
        testing::UdpPortBlocker busy; // otro socket ocupa el puerto en exclusiva: el motor no puede abrirlo
        REQUIRE(busy.port() != 0);
        busyPort = busy.port();
        const auto refused = e.call(ControlSetOsc{OscSettings{true, busy.port(), "", 9001}}).error;
        d.errorInfo("control.oscPortBusy in port busy", refused);
        // El fallo se copia ANTES de restaurar la configuración anterior (que lo borra): sigue llegando con su forma.
        REQUIRE(refused.has_value());
        CHECK(refused->code == ErrorCode::ControlOscPortBusy);
        const auto refusedArgs = nlohmann::json::parse(refused->args);
        CHECK(refusedArgs.at("form") == "inPortBusy");
        CHECK(refusedArgs.at("port") == busy.port());
        // Escrituras a disco que fallan de verdad (carpeta temporal del repositorio).
        writeText(root / "archivo.txt", "no soy una carpeta");
        const auto underFile = (root / "archivo.txt" / "dentro.backline").generic_string();
        SessionSave save;
        save.path = underFile;
        d.errorInfo("session.io save folder", e.call(save).error);
        fs::create_directories(root / "tmp-dir.backline.tmp");
        save.path = (root / "tmp-dir.backline").generic_string();
        d.errorInfo("session.io save temp is a folder", e.call(save).error);
        writeText(root / "destino-carpeta.backline" / "x.txt", "x");
        save.path = (root / "destino-carpeta.backline").generic_string();
        d.errorInfo("session.io save target is a folder", e.call(save).error);
        DiagnosticsSave report;
        report.path = underFile;
        d.errorInfo("session.io report folder", e.call(report).error);
        fs::create_directories(root / "tmp-dir.md.tmp");
        report.path = (root / "tmp-dir.md").generic_string();
        d.errorInfo("session.io report temp is a folder", e.call(report).error);
        writeText(root / "informe-carpeta.md" / "x.txt", "x");
        report.path = (root / "informe-carpeta.md").generic_string();
        d.errorInfo("session.io report target is a folder", e.call(report).error);
        writeText(root / "cadena-carpeta.RfxChain" / "x.txt", "x");
        d.errorInfo(
            "session.io chain target is a folder",
            e.call(ChainExportRfx{ChannelId{1}, (root / "cadena-carpeta.RfxChain").generic_string(), false}).error);
        fs::create_directories(root / "cadena-tmp.RfxChain.tmp");
        d.errorInfo("session.io chain temp is a folder",
                    e.call(ChainExportRfx{ChannelId{1}, (root / "cadena-tmp.RfxChain").generic_string(), false}).error);
    }
    {
        const auto missing = root / "no-existe.backline";
        testing::TestEngine e(routingSession(), [&](EngineOptions& o) { o.sessionFile = missing; });
        d.noticesChecked("session.openFailed missing file", startupNotices(e));
    }
    {
        writeText(root / "rota.backline", "{ esto no es una sesion");
        const auto broken = root / "rota.backline";
        testing::TestEngine e(routingSession(), [&](EngineOptions& o) { o.sessionFile = broken; });
        d.noticesChecked("session.openFailed invalid file", startupNotices(e));
    }
    // La carpeta temporal lleva el pid: el volcado la nombra «<scratch>» para poder compararlo entre ejecuciones.
    const auto rootText = root.generic_string();
    const auto relabel = [&](std::string& line)
    {
        for (auto at = line.find(rootText); at != std::string::npos; at = line.find(rootText, at))
            line.replace(at, rootText.size(), "<scratch>");
        if (line.find("oscPortBusy") == std::string::npos) // el puerto ocupado es efímero: otro en cada ejecución
            return;
        const auto portText = std::to_string(busyPort);
        for (auto at = line.find(portText); at != std::string::npos; at = line.find(portText, at))
            line.replace(at, portText.size(), "<port>");
    };
    for (auto i = firstLine; i < d.lines.size(); ++i)
        relabel(d.lines[i]);
    for (auto i = firstArgs; i < d.argsLines.size(); ++i)
        relabel(d.argsLines[i]);
}

// --- WS-334 (3a): textos del estado y del dispositivo --------------------------------------------------------------

/// Backend de mentira para el catálogo: nombres fijos y una descripción que el caso decide.
class FakeBackend final : public audio_detail::DeviceBackend
{
public:
    FakeBackend(std::string name, bool separate)
    {
        names.backend = std::move(name);
        names.separateInputsAndOutputs = separate;
        names.inputs = {"Entrada A", "Entrada B"};
        names.outputs = separate ? std::vector<std::string>{"Salida A", "Salida B"} : names.inputs;
        names.defaultInput = "Entrada A";
        names.defaultOutput = separate ? "Salida A" : "";
        if (!separate)
            names.defaultInput.clear();
    }
    std::string name() const override
    {
        return names.backend;
    }
    AudioBackendDevices scan() override
    {
        return names;
    }
    AudioBackendDevices peek() const override
    {
        return names;
    }
    AudioDeviceDescription describe(const std::string&, const std::string&) override
    {
        if (onDescribe)
            return onDescribe();
        AudioDeviceDescription d;
        d.method = DescribeMethod::DeviceObject;
        return d;
    }
    AudioBackendDevices names;
    std::function<AudioDeviceDescription()> onDescribe;
};

std::string joined(const std::vector<std::string>& items)
{
    std::string text;
    for (const auto& item : items)
        text += (text.empty() ? "" : " / ") + item;
    return text;
}

AudioDeviceSetup simSetup(double rate = 48000.0, int buffer = 64)
{
    return AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                            std::string(audio_detail::kSimulatedDevice),
                            std::string(audio_detail::kSimulatedDevice),
                            rate,
                            buffer,
                            {},
                            {}};
}

/// Lo que publica el host tras un `requestDevice`: el error de la orden, el estado y los avisos de audio.
void dumpHostDevice(Dump& d, const std::string& label, backlinedsp::ws056::HostRig& rig, const AudioDeviceSetup& setup)
{
    rig.notices.clear();
    auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
    rig.host->requestDevice(setup, [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
    REQUIRE(rig.pumpUntil([&] { return answer->has_value(); }));
    rig.pump();
    const auto& error = answer->value();
    d.text(label + " result",
           error ? std::string(toString(error->code)) + " | " + error->message + " | details=" + error->details
                 : std::string("OK"));
    d.text(label + " lastError", rig.host->runtime().status.lastError);
    d.status(label + " lastError", rig.host->runtime().status.lastError, rig.host->runtime().status.lastErrorCause,
             engine_texts::StatusField::AudioLastError);
    if (error)
        d.checkArgs(label + " result", error->code, error->message, error->args);
    for (const auto& notice : rig.notices)
        if (notice.code.rfind("audio.", 0) == 0)
        {
            d.text(label + " notice " + notice.code, notice.message);
            d.noticeArgs(label + " notice", notice);
        }
}

void dumpPhase3a(Dump& d)
{
    using namespace backlinedsp::audio_detail;
    // 1) Motor simulado: validación de la apertura.
    {
        SimulatedAudioOptions options;
        options.realtime = false;
        SimulatedAudioEngine engine(options);
        const auto open = [&](const std::string& label, const AudioDeviceSetup& setup)
        {
            const auto r = engine.open(setup);
            d.text("sim.open " + label, r.error + " | lastError=" + r.status.lastError);
            d.status("sim.open " + label, r.error, r.errorCause, engine_texts::StatusField::AudioLastError);
            d.status("sim.open " + label + " (estado)", r.status.lastError, r.status.lastErrorCause,
                     engine_texts::StatusField::AudioLastError);
        };
        auto setup = simSetup();
        setup.backend = "Backend que no existe";
        open("backend", setup);
        setup = simSetup();
        setup.inputDevice.clear();
        setup.outputDevice.clear();
        open("sin dispositivo", setup);
        setup = simSetup();
        setup.outputDevice = "Salida que no existe";
        open("salida", setup);
        setup = simSetup();
        setup.inputDevice = "Entrada que no existe";
        open("entrada", setup);
        open("tasa", simSetup(22050.0));
        open("buffer", simSetup(48000.0, 100000));
        setup = simSetup();
        setup.inputChannels = {99};
        open("canal de entrada", setup);
        setup = simSetup();
        setup.outputChannels = {99};
        open("canal de salida", setup);
        engine.failNextOpens("fallo simulado del driver");
        open("inyectado", simSetup());
        engine.failNextOpens({});
        // Descripciones del motor simulado.
        const auto describe = [&](const std::string& label, const AudioDeviceSetup& wanted)
        {
            const auto desc = engine.describeDevice(wanted);
            d.text("sim.describe " + label, desc.error + " | warnings=" + joined(desc.warnings));
            if (!desc.error.empty())
                d.status("sim.describe " + label, desc.error, desc.errorCause,
                         engine_texts::StatusField::AudioDeviceError);
        };
        setup = simSetup();
        setup.inputDevice.clear();
        setup.outputDevice.clear();
        describe("sin dispositivo", setup);
        setup = simSetup();
        setup.outputDevice = "Salida que no existe";
        describe("salida inexistente", setup);
        setup = simSetup();
        setup.backend = "Backend que no existe";
        describe("backend inexistente", setup);
    }
    // 2) Catálogo de dispositivos: lo que escribe el catálogo y lo que viene del backend.
    {
        FakeBackend duplex("Duplex", false);
        FakeBackend separate("Separado", true);
        audio_detail::DeviceCatalog catalog([&]
                                            { return std::vector<audio_detail::DeviceBackend*>{&duplex, &separate}; });
        const auto describe = [&](const std::string& label, const AudioDeviceSetup& wanted)
        {
            const auto desc = catalog.describe(wanted);
            d.text("catalog.describe " + label, desc.error + " | warnings=" + joined(desc.warnings));
            if (!desc.error.empty())
                d.status("catalog.describe " + label, desc.error, desc.errorCause,
                         engine_texts::StatusField::AudioDeviceError);
        };
        AudioDeviceSetup setup{"Duplex", "Entrada A", "Entrada B", 48000.0, 64, {}, {}};
        describe("misma interfaz", setup);
        setup = AudioDeviceSetup{"Duplex", "", "", 48000.0, 64, {}, {}};
        describe("sin dispositivo", setup);
        duplex.onDescribe = []() -> AudioDeviceDescription { throw std::runtime_error("fallo del backend"); };
        setup = AudioDeviceSetup{"Duplex", "Entrada A", "Entrada A", 48000.0, 64, {}, {}};
        describe("excepcion", setup);
        duplex.onDescribe = []() -> AudioDeviceDescription { throw 7; };
        describe("excepcion desconocida", setup);
        duplex.onDescribe = nullptr;
        setup = AudioDeviceSetup{"Separado", "Entrada B", "Salida B", 48000.0, 64, {}, {}};
        describe("separado ok", setup);
        audio_detail::DeviceCatalog empty([] { return std::vector<audio_detail::DeviceBackend*>{}; });
        const auto none = empty.describe(setup);
        d.text("catalog.describe sin tipos", none.error);
        d.status("catalog.describe sin tipos", none.error, none.errorCause,
                 engine_texts::StatusField::AudioDeviceError);
    }
    // 3) Sondas con tiempo vencido o con un fallo dentro de la descripción.
    {
        audio_detail::DeviceProber prober(
            [](const AudioDeviceSetup& wanted) -> AudioDeviceDescription
            {
                if (wanted.backend == "lanza")
                    throw std::runtime_error("el driver lanzó");
                if (wanted.backend == "lanza algo")
                    throw 3;
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
                return {};
            },
            60, false);
        std::vector<std::tuple<std::string, std::string, std::string>> results;
        const auto start = [&](const std::string& label, const std::string& backend)
        {
            AudioDeviceSetup wanted;
            wanted.backend = backend;
            prober.start(wanted, [&results, label](const DeviceProbeResult& r)
                         { results.emplace_back(label, r.description.error, r.description.errorCause); });
        };
        start("lanza", "lanza");
        start("lanza algo", "lanza algo");
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (results.size() < 2 && std::chrono::steady_clock::now() < until)
        {
            prober.deliver();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        start("vence", "lento");
        start("espera", "lento2");
        while (results.size() < 4 && std::chrono::steady_clock::now() < until)
        {
            prober.deliver();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        for (const auto& [label, error, cause] : results)
        {
            d.text("prober " + label, error);
            d.status("prober " + label, error, cause, engine_texts::StatusField::AudioDeviceError);
        }
    }
    // 4) El driver ASIO: sólo mira el registro de Windows (un nombre que no existe); en otras plataformas, el texto
    // de «ASIO no está compilado».
    const auto asio = audio_detail::describeAsioDriver("Driver ASIO que no existe");
    d.text("asio.describe sin driver", asio.error);
    d.status("asio.describe sin driver", asio.error, asio.errorCause, engine_texts::StatusField::AudioDeviceError);
    // 5) El host: apertura que falla (con y sin dispositivo anterior), vuelta al anterior que falla y motor sin audio.
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId.ch = 2;
        REQUIRE(rig.start());
        auto setup = simSetup();
        setup.inputDevice = "Interfaz que no existe";
        setup.outputDevice = "Interfaz que no existe";
        dumpHostDevice(d, "host.setDevice salida inexistente", rig, setup);
        setup = simSetup();
        setup.backend = "ASIO";
        setup.inputDevice = "Universal Audio Volt";
        setup.outputDevice = "Universal Audio Volt";
        dumpHostDevice(d, "host.setDevice backend inexistente", rig, setup);
        dumpHostDevice(d, "host.setDevice tasa", rig, simSetup(12345.0, 128));
        rig.sim->failNextOpens("el driver se quedó colgado");
        dumpHostDevice(d, "host.setDevice sin vuelta", rig, simSetup(48000.0, 128));
        rig.sim->failNextOpens({});
    }
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId.ch = 2;
        rig.create();
        rig.sim->failNextOpens("fallo simulado del driver");
        rig.host->begin(rig.session);
        REQUIRE(rig.pumpUntil([&] { return rig.host->runtime().status.state == EngineState::Error; }));
        d.text("host.begin sin dispositivo lastError", rig.host->runtime().status.lastError);
        d.status("host.begin sin dispositivo lastError", rig.host->runtime().status.lastError,
                 rig.host->runtime().status.lastErrorCause, engine_texts::StatusField::AudioLastError);
        for (const auto& notice : rig.notices)
            if (notice.code.rfind("audio.", 0) == 0)
            {
                d.text("host.begin sin dispositivo notice " + notice.code, notice.message);
                d.noticeArgs("host.begin sin dispositivo notice", notice);
            }
    }
    {
        using namespace backlinedsp::ws056;
        RigOptions options;
        options.openDevice = false;
        HostRig rig(options);
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId.ch = 2;
        rig.create();
        rig.host->begin(rig.session);
        for (int i = 0; i < 5; ++i)
            rig.pump();
        dumpHostDevice(d, "host.setDevice motor sin audio", rig, simSetup());
        const auto loopback = rig.host->startLoopback(AudioLoopbackStart{});
        d.errorInfo("loopback sin dispositivo", loopback.error);
    }
    // 6) La medida de latencia: lo que publica `loopback.error` y los avisos `audio.loopback`.
    {
        using namespace backlinedsp::ws056;
        const auto loopbackRig = []
        {
            RigOptions options;
            options.loopback.enabled = true;
            options.loopback.output = 1;
            options.loopback.input = 1;
            options.loopback.extraDelaySamples = 37;
            options.loopback.reportedInputSamples = 10;
            options.loopback.reportedOutputSamples = 6;
            return options;
        };
        const auto session = [](HostRig& rig)
        {
            rig.session.channels = {channel(1, {1}, {2}), channel(2, {2}, {1})};
            rig.session.nextId = {3, 1, 1, 1};
        };
        const auto measure = [](HostRig& rig)
        {
            for (int b = 0; b < 2250; b += 8)
            {
                rig.sim->renderBlocks(8);
                rig.pump();
                if (rig.host->runtime().loopback.phase != LoopbackPhase::Measuring)
                    break;
            }
        };
        const auto noticesOf = [&](const std::string& label, HostRig& rig)
        {
            for (const auto& notice : rig.notices)
                if (notice.code == "audio.loopback")
                {
                    d.text(label + " notice", notice.message);
                    d.noticeArgs(label + " notice", notice);
                }
            rig.notices.clear();
        };
        {
            HostRig rig(loopbackRig());
            session(rig);
            REQUIRE(rig.start());
            REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
            rig.sim->renderBlocks(20);
            REQUIRE(rig.host->cancelLoopback());
            measure(rig);
            d.text("loopback cancelada error", rig.host->runtime().loopback.error);
            d.status("loopback cancelada", rig.host->runtime().loopback.error, rig.host->runtime().loopback.errorCause,
                     engine_texts::StatusField::AudioLoopbackError);
            AudioLoopbackStart other;
            other.output = 2;
            other.input = 2; // sin cable: no vuelve el impulso
            REQUIRE(rig.host->startLoopback(other).ok());
            measure(rig);
            noticesOf("loopback sin señal", rig);
            REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
            measure(rig);
            noticesOf("loopback medida", rig);
        }
        {
            HostRig rig(loopbackRig());
            session(rig);
            REQUIRE(rig.start());
            REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
            rig.sim->renderBlocks(20);
            auto setup = rig.sim->openedSetup();
            setup.bufferSize = 128;
            bool reopened = false;
            rig.host->requestDevice(setup, [&](std::optional<ErrorInfo> error) { reopened = !error.has_value(); });
            REQUIRE(rig.pumpUntil([&] { return reopened; }));
            rig.pump();
            d.text("loopback reabierta error", rig.host->runtime().loopback.error);
            d.status("loopback reabierta", rig.host->runtime().loopback.error, rig.host->runtime().loopback.errorCause,
                     engine_texts::StatusField::AudioLoopbackError);
        }
        {
            HostRig rig(loopbackRig());
            session(rig);
            REQUIRE(rig.start());
            REQUIRE(rig.host->startLoopback(AudioLoopbackStart{}).ok());
            rig.tick(kLoopbackWatchdogMs - 100);
            rig.tick(200);
            d.text("loopback parada error", rig.host->runtime().loopback.error);
            d.status("loopback parada", rig.host->runtime().loopback.error, rig.host->runtime().loopback.errorCause,
                     engine_texts::StatusField::AudioLoopbackError);
            noticesOf("loopback parada", rig);
        }
    }
    // 7) Control: MIDI inexistente y puerto OSC ocupado (los fallos que publica `control.lastError`).
    {
        ControlService service;
        ControlMap map;
        map.midiDevice = "Dispositivo MIDI que no existe";
        service.configure(map);
        d.text("control.lastError midi inexistente", service.lastError());
        d.status("control.lastError midi inexistente", service.lastError(), service.lastErrorCause(),
                 engine_texts::StatusField::ControlLastError);
        testing::UdpPortBlocker busy;
        REQUIRE(busy.port() != 0);
        ControlMap osc;
        osc.osc = OscSettings{true, busy.port(), "", 9001};
        service.configure(osc);
        d.status("control.lastError osc ocupado", service.lastError(), service.lastErrorCause(),
                 engine_texts::StatusField::ControlLastError);
        auto text = service.lastError();
        const auto portText = std::to_string(busy.port());
        for (auto at = text.find(portText); at != std::string::npos; at = text.find(portText, at))
            text.replace(at, portText.size(), "<port>");
        d.text("control.lastError osc ocupado", text);
    }
}
} // namespace

TEST_CASE("ws334 command errors: args are objects and the es catalog rebuilds the message", "[ws334][engine]")
{
    i18n::resetForTests();
    Dump dump;
    dumpEditorErrors(dump);
    dumpLimits(dump);
    dumpMoreEditorErrors(dump);
    dumpEngineErrors(dump);
    CHECK(dump.withArgs >= 75);
    CHECK(dump.withoutArgs == 1); // el único sitio excluido de arriba (protocol.badMessage, un cliente mal hecho)
}

// 2a3: los motivos que escribe el propio motor (puerto OSC, escrituras a disco, apertura de sesión), «slot/index fuera
// de rango» y el loopback con la salida o la entrada cerrada salen ya con forma: `args` es un objeto y el catálogo `es`
// reconstruye el `message` de siempre. Provoca los fallos de verdad (un socket propio ocupa el puerto, carpetas donde
// debería haber archivos).
TEST_CASE("ws334 command errors 2a3: the engine's own reasons carry args and rebuild the message", "[ws334][engine]")
{
    i18n::resetForTests();
    Dump dump;
    dumpPhase2a3(dump);
    CHECK(dump.withArgs >= 18);
    CHECK(dump.withoutArgs == 1); // el único que queda sin forma: la guarda de `diagnostics.save` (ruta que es carpeta)
}

// 3a: los textos libres del estado (`lastError`, `devices[].error`, `loopback.error`, `control.lastError`) y los avisos
// `audio.*` salen con su causa: se provocan de verdad (motor simulado, catálogo con un backend de mentira, sondas con
// excepciones y tiempo vencido, host con aperturas que fallan, medida de latencia, MIDI inexistente y puerto OSC
// ocupado) y el catálogo `es` reconstruye cada texto. Un fallo que es texto de un driver o va compuesto de dos motivos
// queda sin forma.
TEST_CASE("ws334 state texts 3a: the engine's own device and control reasons carry a cause", "[ws334][engine]")
{
    i18n::resetForTests();
    Dump dump;
    dumpPhase3a(dump);
    CHECK(dump.withArgs >= 40);
    CHECK(dump.withoutArgs <=
          8); // texto del driver o de un test, dos motivos juntos y el aviso de la medida con decimales
}

// 3a: el documento de estado. Los campos nuevos (`lastErrorCode`, `lastErrorArgs`, `errorCode`, `errorArgs`) son
// opcionales y sólo salen cuando el texto tiene forma; el texto de siempre (`lastError`, `error`) no cambia, así que un
// cliente anterior que no los conoce sigue leyendo lo mismo.
TEST_CASE("ws334 state document 3a: the cause fields are optional and the text does not change", "[ws334][engine]")
{
    i18n::resetForTests();
    const auto stateOf = [](const AudioRuntime& runtime)
    {
        nlohmann::json state = {{"engine", {{"audio", nlohmann::json::object()}}},
                                {"channels", nlohmann::json::object()},
                                {"plugins", nlohmann::json::object()}};
        applyAudioRuntime(state, runtime);
        return state["engine"]["audio"];
    };
    SECTION("with a cause: text, code and args")
    {
        AudioRuntime runtime;
        runtime.status.state = EngineState::Error;
        runtime.status.lastError = "el dispositivo no admite 22050 Hz";
        runtime.status.lastErrorCause = engine_texts::causeToText(engine_texts::causeDeviceRateUnsupported(22050));
        runtime.loopback.error = "medida cancelada";
        runtime.loopback.errorCause = engine_texts::causeToText(engine_texts::causeLoopbackCancelled());
        const auto audio = stateOf(runtime);
        CHECK(audio["lastError"] == "el dispositivo no admite 22050 Hz");
        CHECK(audio["lastErrorCode"] == "audio.lastError");
        const auto composed =
            i18n::trJson("engine.status." + audio["lastErrorCode"].get<std::string>(), audio["lastErrorArgs"].dump());
        REQUIRE(composed.has_value());
        CHECK(*composed == audio["lastError"].get<std::string>());
        CHECK(audio["loopback"]["error"] == "medida cancelada");
        CHECK(audio["loopback"]["errorCode"] == "audio.loopbackError");
        const auto loopback = i18n::trJson("engine.status.audio.loopbackError", audio["loopback"]["errorArgs"].dump());
        REQUIRE(loopback.has_value());
        CHECK(*loopback == "medida cancelada");
    }
    SECTION("without a cause (text from a driver, or no error): the document is the one of always")
    {
        AudioRuntime runtime;
        runtime.status.state = EngineState::Error;
        runtime.status.lastError = "el driver dijo algo";
        auto audio = stateOf(runtime);
        CHECK(audio["lastError"] == "el driver dijo algo");
        CHECK_FALSE(audio.contains("lastErrorCode"));
        CHECK_FALSE(audio.contains("lastErrorArgs"));
        CHECK_FALSE(audio["loopback"].contains("errorCode"));
        runtime.status.lastError.clear();
        audio = stateOf(runtime);
        CHECK(audio["lastError"].is_null());
        CHECK_FALSE(audio.contains("lastErrorCode"));
    }
    SECTION("the description of a device: a cause only when it has one")
    {
        AudioDeviceDescription description;
        description.error = "el driver no pudo crear el dispositivo";
        description.errorCause = engine_texts::causeToText(engine_texts::causeDeviceCreateFailed());
        const auto json = audioDeviceDescriptionJson(description);
        CHECK(json["error"] == "el driver no pudo crear el dispositivo");
        CHECK(json["errorCode"] == "audio.deviceError");
        description.errorCause.clear();
        CHECK_FALSE(audioDeviceDescriptionJson(description).contains("errorCode"));
    }
}

// --- Fase 4ab, continuación (R2 de la revisión del arquitecto): avisos que pasan por el motor real ---
// El pánico y las sesiones dañadas del corpus de C3 cargadas por el motor (`reportLoadIssues`): cada aviso con `args`
// se recompone con el catálogo `es` y da su `message`. Demuestra que el motor real emite estos avisos con esos `args`;
// NO es una línea base de HEAD (sale del mismo binario): los literales de HEAD se comprueban en
// `Ws334SessionIssuesTests.cpp` y `Ws334Phase4abTests.cpp`.
void dumpPhase4abEngine(Dump& d)
{
    namespace fs = std::filesystem;
    testing::ScratchDir scratch("ws334k");
    const fs::path root = scratch.path();
    {
        testing::TestEngine e(routingSession());
        std::vector<ServerMessage> seen;
        REQUIRE(e.call(PanicSet{true}, &seen).ok);
        REQUIRE(e.call(PanicSet{false}, &seen).ok);
        std::vector<Notice> notices;
        for (const auto& message : seen)
            if (const auto* notice = std::get_if<Notice>(&message))
                notices.push_back(*notice);
        d.noticesChecked("4ab panic", notices);
    }
    for (const char* id : {"s1-send-above", "s9-send-tap-plugin-outside-chain", "s12-cycle-out-bus",
                           "s16-control-bindings", "s17-foreign-all-three", "s18-newer-schema"})
    {
        std::string text;
        for (const auto& item : ws334corpus::corpus())
            if (item.id == id)
                text = item.text;
        REQUIRE_FALSE(text.empty());
        const auto file = root / (std::string(id) + ".backline");
        writeText(file, text);
        testing::TestEngine e(routingSession(), [&](EngineOptions& o) { o.sessionFile = file; });
        d.noticesChecked(std::string("4ab load ") + id, startupNotices(e));
    }
}

TEST_CASE("ws334 text snapshot: messages of the engine (only with WS334_DUMP_DIR)", "[ws334][snapshot]")
{
    const std::string dir = getEnv("WS334_DUMP_DIR");
    if (dir.empty())
        SKIP("WS334_DUMP_DIR no está definida: esta instantánea sólo se escribe a petición");
    i18n::resetForTests();
    Dump dump;
    dumpEditorErrors(dump);
    dumpLimits(dump);
    dumpMoreEditorErrors(dump);
    dumpEngineErrors(dump);
    dumpNotices(dump);
    dumpPhase2a3(dump);
    dumpPhase3a(dump);
    dumpPhase4abEngine(dump);
    std::filesystem::create_directories(dir);
    std::ofstream out(std::filesystem::path(dir) / "mensajes.txt", std::ios::binary | std::ios::trunc);
    for (const auto& line : dump.lines)
        out << line << '\n';
    REQUIRE(out.good());
    std::ofstream args(std::filesystem::path(dir) / "args.txt", std::ios::binary | std::ios::trunc);
    for (const auto& line : dump.argsLines)
        args << line << '\n';
    CHECK(dump.lines.size() > 30);
}
