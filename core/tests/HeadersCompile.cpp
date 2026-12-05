// WS-006: incluye todas las cabeceras públicas de core/ en una sola unidad de traducción y comprueba los contratos que
// se pueden expresar con tipos (interfaces abstractas, noexcept en el hilo de audio, datos triviales que cruzan al
// audio) y lo poco que es inline. Que cada cabecera compile sola lo comprueba backlinedsp-header-check
// (CMakeLists.txt).

#include "backlinedsp/Ids.h"
#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/audio/AudioDevice.h"
#include "backlinedsp/audio/AudioEngine.h"
#include "backlinedsp/audio/Meters.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/ControlRouter.h"
#include "backlinedsp/control/MidiInput.h"
#include "backlinedsp/control/MidiMessage.h"
#include "backlinedsp/control/Osc.h"
#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/edition/ModuleRegistry.h"
#include "backlinedsp/graph/AudioGraph.h"
#include "backlinedsp/graph/GraphExchange.h"
#include "backlinedsp/graph/Rack.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/plugins/EditorDisplay.h"
#include "backlinedsp/plugins/PluginEditor.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/plugins/PluginInstance.h"
#include "backlinedsp/plugins/PluginScanner.h"
#include "backlinedsp/plugins/PluginTypes.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/protocol/Commands.h"
#include "backlinedsp/protocol/Messages.h"
#include "backlinedsp/protocol/Protocol.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/Autosave.h"
#include "backlinedsp/session/PluginPlacement.h" // WS-202
#include "backlinedsp/session/RfxChain.h"        // WS-038
#include "backlinedsp/session/RoutingControls.h" // WS-164
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/snapshots/Snapshot.h"
#include "backlinedsp/snapshots/SnapshotEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace ws = backlinedsp;

namespace
{
// --- Interfaces: abstractas y destruibles por puntero a la base -------------------------------------------------
template <typename T> constexpr bool isInterface = std::is_abstract_v<T> && std::has_virtual_destructor_v<T>;

static_assert(isInterface<ws::AudioRenderer>);
static_assert(isInterface<ws::AudioEngine>);
static_assert(isInterface<ws::AudioEngineListener>);
static_assert(isInterface<ws::MeterSource>);
static_assert(isInterface<ws::ParameterModel>);
static_assert(isInterface<ws::PluginInstance>);
static_assert(isInterface<ws::PluginFormat>);
static_assert(isInterface<ws::PluginCatalog>);
static_assert(isInterface<ws::PluginScanner>);
static_assert(isInterface<ws::ScanListener>);
static_assert(isInterface<ws::PluginEditorHost>);
static_assert(isInterface<ws::EditorListener>);
static_assert(isInterface<ws::GraphExchange>);
static_assert(isInterface<ws::AudioGraph>);
static_assert(isInterface<ws::SnapshotEngine>);
static_assert(isInterface<ws::SessionSaveSource>);
static_assert(isInterface<ws::AutosaveService>);
static_assert(isInterface<ws::CommandHandler>);
static_assert(isInterface<ws::ProtocolServer>);
static_assert(isInterface<ws::EngineInstanceLock>);
static_assert(isInterface<ws::EngineModule>);
static_assert(std::is_base_of_v<ws::AudioRenderer, ws::AudioGraph>);

// --- Contrato del hilo de audio (ADR-0005): todo lo que se llama en audio es noexcept ------------------------------
static_assert(noexcept(std::declval<ws::AudioRenderer&>().render(std::declval<const ws::DeviceBlock&>())));
static_assert(noexcept(std::declval<ws::PluginInstance&>().process(std::declval<ws::AudioBlock&>(),
                                                                   std::span<const ws::ParamEvent>{})));
static_assert(noexcept(std::declval<const ws::PluginInstance&>().latencySamples()));
static_assert(noexcept(std::declval<ws::GraphExchange&>().acquire()));
static_assert(noexcept(std::declval<const ws::GraphExchange&>().liveGeneration()));
static_assert(noexcept(std::declval<const ws::ParameterModel&>().value(ws::ParamIndex{})));
static_assert(noexcept(std::declval<const ws::ParameterModel&>().layoutRevision()));

// --- Datos que cruzan al hilo de audio: copiables con memcpy, sin destructor ---------------------------------------
static_assert(std::is_trivially_copyable_v<ws::AudioBlock>);
static_assert(std::is_trivially_copyable_v<ws::DeviceBlock>);
static_assert(std::is_trivially_copyable_v<ws::ParamEvent>);
static_assert(std::is_trivially_copyable_v<ws::MeterReading>);
static_assert(std::is_trivially_copyable_v<ws::ChannelControl>);
static_assert(std::is_trivially_copyable_v<ws::MidiMessage>); // cruza del hilo midi a main por SPSC (WS-018)
static_assert(std::is_trivially_copyable_v<ws::OscMessage>);
static_assert(std::is_trivially_copyable_v<ws::PluginControl>);
static_assert(std::is_trivially_copyable_v<ws::ParamAddress>);
static_assert(std::is_trivially_copyable_v<ws::EditorFocus>);
static_assert(std::is_trivially_copyable_v<ws::SendControl>);  // WS-021 (ADR-0006)
static_assert(std::is_trivially_copyable_v<ws::Connection>);   // WS-021: viaja dentro del plan compilado
static_assert(std::is_trivially_copyable_v<ws::GraphFrame>);   // WS-021: lo devuelve acquire() en el audio
static_assert(std::is_trivially_copyable_v<ws::GraphWarning>); // WS-021
static_assert(sizeof(ws::ChannelId) == sizeof(std::uint32_t));

// --- Ids tipados: no se mezclan entre entidades ------------------------------------------------------------------
static_assert(!std::is_convertible_v<ws::ChannelId, ws::PluginId>);
static_assert(!std::is_convertible_v<ws::PluginId, ws::SnapshotId>);
static_assert(!std::is_same_v<ws::NodeId, ws::PluginId>);

template <std::size_t... I> std::set<std::string_view> commandTypes(std::index_sequence<I...>)
{
    return {std::variant_alternative_t<I, ws::Command>::type...};
}
} // namespace

TEST_CASE("EntityId: zero is unassigned and ids compare by value", "[headers][ids]")
{
    constexpr ws::ChannelId none{};
    constexpr ws::ChannelId ch3{3};
    STATIC_REQUIRE_FALSE(none.isValid());
    STATIC_REQUIRE(ch3.isValid());
    STATIC_REQUIRE(ch3 == ws::ChannelId{3});
    STATIC_REQUIRE(ws::ChannelId{2} < ch3);
    STATIC_REQUIRE(ws::ParamAddress{ws::PluginId{1}, ws::ParamId{0}} <
                   ws::ParamAddress{ws::PluginId{1}, ws::ParamId{7}});
}

TEST_CASE("EditionLimits: Free has no channel or plugin cap, reference limits are 4-5-1", "[headers][edition]")
{
    STATIC_REQUIRE(ws::isUnlimited(ws::kFreeEditionLimits.channels));
    STATIC_REQUIRE(ws::isUnlimited(ws::kFreeEditionLimits.pluginInstances));
    STATIC_REQUIRE(ws::canAddOne(ws::kFreeEditionLimits.pluginInstances, 100000));
    STATIC_REQUIRE_FALSE(ws::canAddOne(ws::kFreeEditionLimits.remoteClients, 1));
    STATIC_REQUIRE(ws::kReferenceLimits == ws::EditionLimits{4, 5, 1});
    STATIC_REQUIRE(ws::kReferenceLimits.channels == ws::kReferenceChannels);
    STATIC_REQUIRE(ws::canAddOne(ws::kReferenceLimits.pluginInstances, 4));
    STATIC_REQUIRE_FALSE(ws::canAddOne(ws::kReferenceLimits.pluginInstances, 5));

    constexpr auto pro = ws::EditionLimits::unlimited();
    STATIC_REQUIRE(ws::isUnlimited(pro.channels));
    STATIC_REQUIRE(ws::canAddOne(pro.pluginInstances, 100000));
}

TEST_CASE("ParamFlags: union and membership", "[headers][params]")
{
    constexpr auto flags = ws::ParamFlags::Automatable | ws::ParamFlags::Discrete;
    STATIC_REQUIRE(ws::hasFlag(flags, ws::ParamFlags::Automatable));
    STATIC_REQUIRE(ws::hasFlag(flags, ws::ParamFlags::Discrete));
    STATIC_REQUIRE_FALSE(ws::hasFlag(flags, ws::ParamFlags::ReadOnly));
}

TEST_CASE("PluginFormatId: session names round-trip", "[headers][plugins]")
{
    for (auto format :
         {ws::PluginFormatId::Vst3, ws::PluginFormatId::AudioUnit, ws::PluginFormatId::Clap, ws::PluginFormatId::Lv2})
        REQUIRE(ws::parsePluginFormat(ws::toString(format)) == format);
    STATIC_REQUIRE(ws::toString(ws::PluginFormatId::Vst3) == "VST3");
    STATIC_REQUIRE(ws::toString(ws::PluginFormatId::Clap) == "CLAP");
    REQUIRE_FALSE(ws::parsePluginFormat("VST2").has_value());
}

TEST_CASE("Protocol: constants follow ADR-0003", "[headers][protocol]")
{
    STATIC_REQUIRE(ws::kDefaultPort == 9470);
    STATIC_REQUIRE(ws::kLastPort == 9479);
    STATIC_REQUIRE(ws::kProtocolVersion == ws::ProtocolVersion{1, 0});
    // 3 pings perdidos ~ 1 s
    STATIC_REQUIRE(ws::kPingIntervalMs * ws::kMissedPingsBeforeDrop <= 1000);
    STATIC_REQUIRE(ws::toString(ws::ClientKind::DesktopUi) == "desktop");
    STATIC_REQUIRE(ws::toString(ws::ClientKind::Remote) == "remote");
}

TEST_CASE("Protocol: error codes are unique and round-trip", "[headers][protocol]")
{
    std::set<std::string_view> names(ws::kErrorCodeNames.begin(), ws::kErrorCodeNames.end());
    REQUIRE(names.size() == ws::kErrorCodeNames.size());
    for (std::size_t i = 0; i < ws::kErrorCodeNames.size(); ++i)
    {
        const auto code = static_cast<ws::ErrorCode>(i);
        REQUIRE(ws::parseErrorCode(ws::toString(code)) == code);
    }
    STATIC_REQUIRE(ws::toString(ws::ErrorCode::LimitPluginInstances) == "limit.pluginInstances");
}

TEST_CASE("Protocol: every command has a unique JSON type", "[headers][protocol]")
{
    const auto types = commandTypes(std::make_index_sequence<std::variant_size_v<ws::Command>>{});
    REQUIRE(types.size() == std::variant_size_v<ws::Command>);
    REQUIRE(ws::commandType(ws::Command{ws::ParamSet{}}) == "param.set");
    REQUIRE(ws::commandType(ws::Command{ws::SnapshotRecall{}}) == "snapshot.recall");
    REQUIRE(ws::commandType(ws::Command{ws::EngineShutdown{}}) == "engine.shutdown");
    REQUIRE(types.count("editor.show") == 1);
    REQUIRE(types.count("editor.hide") == 1);
}

TEST_CASE("Protocol: message types match docs/protocol.md", "[headers][protocol]")
{
    STATIC_REQUIRE(ws::Hello::type == "hello");
    STATIC_REQUIRE(ws::Welcome::type == "welcome");
    STATIC_REQUIRE(ws::StateFull::type == "state.full");
    STATIC_REQUIRE(ws::Delta::type == "delta");
    STATIC_REQUIRE(ws::Result::type == "result");
    STATIC_REQUIRE(ws::ErrorMessage::type == "error");
    STATIC_REQUIRE(ws::Notice::type == "notice");
    STATIC_REQUIRE(ws::MetersFrame::type == "meters");
    STATIC_REQUIRE(ws::Bye::type == "bye");
    STATIC_REQUIRE(ws::Ping::type == "ping");
    STATIC_REQUIRE(ws::Pong::type == "pong");
}

TEST_CASE("Graph: CommitResult reports success only without error", "[headers][graph]")
{
    ws::CommitResult result;
    REQUIRE(result.ok());
    result.warnings.push_back({ws::GraphWarningKind::OrphanNode, ws::NodeId{1}, 0});
    REQUIRE(result.ok()); // los avisos no impiden publicar (ADR-0006)
    result.error = ws::CommitError::UnknownPlugin;
    REQUIRE_FALSE(result.ok());
}

TEST_CASE("Graph: node ids encode space and number (ADR-0006)", "[headers][graph]")
{
    constexpr auto pl12 = ws::makeNodeId(ws::NodeSpace::Plugin, 12);
    STATIC_REQUIRE(ws::nodeSpace(pl12) == ws::NodeSpace::Plugin);
    STATIC_REQUIRE(ws::nodeNumber(pl12) == 12);
    STATIC_REQUIRE(pl12 != ws::makeNodeId(ws::NodeSpace::ChannelTrim, 12));
    STATIC_REQUIRE(ws::nodeNumber(ws::makeNodeId(ws::NodeSpace::Host, ws::kNodeNumberMask + 5)) == 4);
    STATIC_REQUIRE(ws::nodeSpace(ws::NodeId{}) == ws::NodeSpace::Invalid);
    STATIC_REQUIRE(ws::Connection{pl12, pl12, ws::InputPort::Main} !=
                   ws::Connection{pl12, pl12, ws::InputPort::Sidechain});
    STATIC_REQUIRE(ws::GraphCompileOptions{} == ws::GraphCompileOptions{ws::OutputAlignment::PerGroup, 0});
    STATIC_REQUIRE(ws::kMaxCompensationSamples >= 48000); // al menos 1 s a 48 kHz
}

TEST_CASE("Graph: rack layout compares by value and defaults to linear input channels", "[headers][graph]")
{
    ws::ChannelStrip strip;
    REQUIRE(strip.kind == ws::ChannelKind::Input);
    REQUIRE(strip.routing.empty());
    REQUIRE(strip.sends.empty());
    ws::RackLayout a{{strip}};
    ws::RackLayout b = a;
    REQUIRE(a == b);
    b.channels[0].sends.push_back({ws::makeNodeId(ws::NodeSpace::Host, 1), ws::ChannelId{4}, {}, false, -6.0f, false});
    REQUIRE_FALSE(a == b);
}

TEST_CASE("Session and snapshots: defaults follow ADR-0004", "[headers][session]")
{
    STATIC_REQUIRE(ws::kSessionSchemaVersion == 1);
    STATIC_REQUIRE(ws::kSessionFormat == "backlinedsp.session");
    const ws::SessionModel session;
    REQUIRE(session.nextId.ch == 1);
    REQUIRE(session.snapshots.empty());
    STATIC_REQUIRE(ws::MidiProgramChange{1, 0} == ws::MidiProgramChange{});
}
