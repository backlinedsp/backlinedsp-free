// WS-099: chain.exportRfx con includeState escribe el estado vivo de los plugins del canal (getState() en main, como al
// guardar), no el que quedó en el modelo. AudioHost con dispositivo simulado en modo manual y el TestPlugin (WS-056).
// Sin dispositivos reales ni ventanas. Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "TestTmp.h" // WS-250
#include "Ws056Support.h"

#include "backlinedsp/session/RfxChain.h"
#include "engine/RfxCommands.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
namespace fs = std::filesystem;

namespace
{
fs::path tempFile(const char* name)
{
    static const backlinedsp::testing::ScratchDir dir("ws099"); // WS-250: única por proceso, dentro de build/
    return dir.path() / name;
}

std::string pathText(const fs::path& path)
{
    const auto utf8 = path.generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

/// Como un VST3 real: el estado sale con el códec "juce.vst3".
RigOptions vst3Options()
{
    RigOptions options;
    options.testPlugin.stateCodec = "juce.vst3";
    return options;
}

void twoChannels(HostRig& rig)
{
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId = {1, 3, 1, 1};
}

const PluginModel& lastPlugin(const SessionModel& session)
{
    return session.plugins.back();
}
} // namespace

TEST_CASE("ws099 live: export right after plugin.load and param.set carries the live state", "[ws099][host][rfx]")
{
    HostRig rig(vst3Options());
    twoChannels(rig);
    REQUIRE(rig.start());
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    const auto id = lastPlugin(rig.session).id;
    REQUIRE(rig.apply(ParamSet{id, ParamId{1001}, testGainNormalized(-9.0f)}).ok());
    // Recién montado: el modelo aún no tiene blob de estado (el fallo que veía WS-083).
    REQUIRE_FALSE(lastPlugin(rig.session).state.has_value());

    const auto file = tempFile("live.RfxChain");
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                           ChainExportRfx{ChannelId{1}, pathText(file), true});
    REQUIRE(out.ok());
    CHECK(nlohmann::json::parse(out.data)["warnings"].empty());

    const auto parsed = parseRfxChain(readAll(file));
    REQUIRE(parsed.chain.has_value());
    REQUIRE(parsed.chain->plugins.size() == 1);
    CHECK(parsed.chain->plugins[0].stateUnderstood);
    CHECK_FALSE(parsed.chain->plugins[0].state.empty());

    // Importar en el canal 2 restaura exactamente ese estado.
    REQUIRE(runChainImportRfx(rig.session, &rig.catalog, kReferenceLimits,
                              ChainImportRfx{ChannelId{2}, pathText(file), std::nullopt})
                .ok());
    const auto& imported = lastPlugin(rig.session);
    REQUIRE(imported.state.has_value());
    CHECK(imported.state->codec == "juce.vst3");
    CHECK(imported.state->data == parsed.chain->plugins[0].state);
}

TEST_CASE("ws099 live: the state follows later parameter changes", "[ws099][host][rfx]")
{
    HostRig rig(vst3Options());
    twoChannels(rig);
    REQUIRE(rig.start());
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    const auto id = lastPlugin(rig.session).id;
    const auto file = tempFile("live2.RfxChain");
    const ChainExportRfx command{ChannelId{1}, pathText(file), true};

    REQUIRE(rig.apply(ParamSet{id, ParamId{1001}, testGainNormalized(-3.0f)}).ok());
    REQUIRE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).ok());
    const auto first = parseRfxChain(readAll(file)).chain->plugins[0].state;

    REQUIRE(rig.apply(ParamSet{id, ParamId{1001}, testGainNormalized(-18.0f)}).ok());
    REQUIRE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).ok());
    const auto second = parseRfxChain(readAll(file)).chain->plugins[0].state;

    CHECK_FALSE(first.empty());
    CHECK(first != second);
}

TEST_CASE("ws099 live: only the exported channel is captured and includeState false captures nothing",
          "[ws099][host][rfx]")
{
    HostRig rig(vst3Options());
    twoChannels(rig);
    REQUIRE(rig.start());
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    REQUIRE(rig.apply(PluginLoad{ChannelId{2}, std::nullopt, testPluginRef()}).ok());
    const auto file = tempFile("live3.RfxChain");

    REQUIRE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                  ChainExportRfx{ChannelId{1}, pathText(file), false})
                .ok());
    CHECK_FALSE(rig.session.plugins[0].state.has_value());

    REQUIRE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                  ChainExportRfx{ChannelId{1}, pathText(file), true})
                .ok());
    CHECK(rig.session.plugins[0].state.has_value());
    CHECK_FALSE(rig.session.plugins[1].state.has_value()); // el del canal 2 no se tocó
}

TEST_CASE("ws099 live: a plugin without an instance exports without state and warns", "[ws099][host][rfx]")
{
    HostRig rig(vst3Options());
    twoChannels(rig);
    REQUIRE(rig.start());
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    // Un fantasma en la cadena: existe en el modelo pero no tiene instancia que pueda dar estado.
    PluginModel ghost = pluginModel(rig.session.nextId.pl++, testPluginRef());
    ghost.missing = true;
    rig.session.channels[0].chain.push_back(ghost.id);
    rig.session.plugins.push_back(ghost);

    const auto file = tempFile("live4.RfxChain");
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                           ChainExportRfx{ChannelId{1}, pathText(file), true});
    REQUIRE(out.ok());
    const auto warnings = nlohmann::json::parse(out.data)["warnings"];
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0].get<std::string>().rfind("plugin.noState:", 0) == 0);
    const auto parsed = parseRfxChain(readAll(file));
    REQUIRE(parsed.chain->plugins.size() == 2);
    CHECK(parsed.chain->plugins[0].stateUnderstood);
    CHECK_FALSE(parsed.chain->plugins[1].stateUnderstood);
}

TEST_CASE("ws099 live: capturing 20 plugins stays under the slow-state threshold per plugin",
          "[ws099][host][rfx][cost]")
{
    HostRig rig(vst3Options());
    twoChannels(rig);
    EditionLimits unlimited;
    REQUIRE(rig.start(std::chrono::seconds(10), unlimited));
    constexpr int kPlugins = 20;
    for (int i = 0; i < kPlugins; ++i)
        REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    const auto file = tempFile("live5.RfxChain");

    const auto t0 = Clock::now();
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                           ChainExportRfx{ChannelId{1}, pathText(file), true});
    const auto totalMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    REQUIRE(out.ok());
    CHECK(nlohmann::json::parse(out.data)["exported"] == kPlugins);
    CHECK(totalMs / kPlugins < kSlowStateCallWarnMs);
    std::cout << "ws099 coste: exportar " << kPlugins << " plugins con estado vivo = " << totalMs << " ms ("
              << totalMs / kPlugins << " ms por plugin)\n";
    for (const auto& notice : rig.pump().notices)
        CHECK(notice.code != "plugin.slowState");
}
