// WS-101: captureStates devuelve los plugins cuyo getState() falla (con aviso una sola vez) y sólo marca la sesión
// como modificada si algún blob cambió. AudioHost con dispositivo simulado y el TestPlugin (WS-056).
// Sin dispositivos reales ni ventanas. Nombres de TEST_CASE en ASCII (ctest en Windows).

#include "TestTmp.h" // WS-250
#include "Ws056Support.h"
#include "backlinedsp/i18n/I18n.h"

#include "engine/RfxCommands.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
namespace fs = std::filesystem;

namespace
{
/// Restaura el TestPlugin al salir del test aunque falle una comprobación.
struct StateFailureGuard
{
    StateFailureGuard() = default;
    StateFailureGuard(const StateFailureGuard&) = delete;
    StateFailureGuard& operator=(const StateFailureGuard&) = delete;
    ~StateFailureGuard()
    {
        test::TestPlugin::setStateFailure(false);
    }
};

std::string exportPath()
{
    static const backlinedsp::testing::ScratchDir dir("ws101"); // WS-250: única por proceso, dentro de build/
    const auto utf8 = (dir.path() / "chain.RfxChain").generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}

RigOptions vst3Options()
{
    RigOptions options;
    options.testPlugin.stateCodec = "juce.vst3";
    return options;
}

PluginId loadOne(HostRig& rig)
{
    rig.session.channels = {channel(1, {1}, {1})};
    rig.session.nextId = {1, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    return rig.session.plugins.back().id;
}

std::size_t countNotices(const HostRig& rig, const std::string& code)
{
    return static_cast<std::size_t>(
        std::count_if(rig.notices.begin(), rig.notices.end(), [&](const Notice& n) { return n.code == code; }));
}
} // namespace

TEST_CASE("ws101 capture: a failing getState is returned and the previous blob is kept", "[ws101][host]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    const auto id = loadOne(rig);

    const auto first = rig.host->captureAllStates(rig.session);
    CHECK(first.failed.empty());
    CHECK(first.changed);
    const auto before = rig.session.plugins.back().state;
    REQUIRE(before.has_value());

    test::TestPlugin::setStateFailure(true);
    const auto second = rig.host->captureAllStates(rig.session);
    REQUIRE(second.failed.size() == 1);
    CHECK(second.failed[0] == id);
    CHECK_FALSE(second.changed);
    CHECK(rig.session.plugins.back().state->data == before->data);
}

TEST_CASE("ws101 export: a plugin that fails live is listed in warnings", "[ws101][host][rfx]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    loadOne(rig);
    const ChainExportRfx command{ChannelId{1}, exportPath(), true};

    auto ok = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command);
    REQUIRE(ok.ok());
    CHECK(nlohmann::json::parse(ok.data)["warnings"].empty());

    test::TestPlugin::setStateFailure(true);
    auto failed = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command);
    REQUIRE(failed.ok());
    const auto warnings = nlohmann::json::parse(failed.data)["warnings"];
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0].get<std::string>().rfind("plugin.noState:", 0) == 0);
}

TEST_CASE("ws101 export: a plugin that never delivered state warns only once", "[ws101][host][rfx]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    loadOne(rig);
    test::TestPlugin::setStateFailure(true);
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                           ChainExportRfx{ChannelId{1}, exportPath(), true});
    REQUIRE(out.ok());
    CHECK(nlohmann::json::parse(out.data)["warnings"].size() == 1);
}

TEST_CASE("ws101 notice: one plugin.noState per instance, again after it recovers", "[ws101][host]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    loadOne(rig);
    test::TestPlugin::setStateFailure(true);

    for (int i = 0; i < 3; ++i) // guardados y autoguardados repetidos
    {
        rig.host->captureAllStates(rig.session);
        rig.pump();
    }
    CHECK(countNotices(rig, "plugin.noState") == 1);

    test::TestPlugin::setStateFailure(false);
    CHECK(rig.host->captureAllStates(rig.session).failed.empty());
    test::TestPlugin::setStateFailure(true);
    rig.host->captureAllStates(rig.session);
    rig.pump();
    CHECK(countNotices(rig, "plugin.noState") == 2);
}

TEST_CASE("ws101 dirty: exporting twice does not modify the session, a parameter change does", "[ws101][host][rfx]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    const auto id = loadOne(rig);
    const ChainExportRfx command{ChannelId{1}, exportPath(), true};

    // El primer blob sí es un cambio (el modelo no tenía estado); después, nada cambia.
    CHECK(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).modifiesSession);
    CHECK_FALSE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).modifiesSession);
    CHECK_FALSE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).modifiesSession);

    REQUIRE(rig.apply(ParamSet{id, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    CHECK(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).modifiesSession);
    CHECK_FALSE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).modifiesSession);
}

TEST_CASE("ws101 dirty: includeState false never modifies the session", "[ws101][host][rfx]")
{
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    loadOne(rig);
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog,
                                           ChainExportRfx{ChannelId{1}, exportPath(), false});
    REQUIRE(out.ok());
    CHECK_FALSE(out.modifiesSession);
}

TEST_CASE("ws101 export: the live warning keeps warningCauses parallel to warnings (WS-334 L3)",
          "[ws101][host][rfx][ws334]")
{
    backlinedsp::i18n::resetForTests();
    StateFailureGuard guard;
    HostRig rig(vst3Options());
    loadOne(rig);
    const ChainExportRfx command{ChannelId{1}, exportPath(), true};
    REQUIRE(runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command).ok()); // deja un estado anterior
    test::TestPlugin::setStateFailure(true);
    const auto out = runChainExportRfxLive(rig.session, rig.host.get(), &rig.catalog, command);
    REQUIRE(out.ok());
    const auto json = nlohmann::json::parse(out.data);
    const auto& warnings = json.at("warnings");
    REQUIRE(warnings.size() == 1);
    REQUIRE(json.contains("warningCauses"));
    const auto& causes = json.at("warningCauses");
    REQUIRE(causes.size() == warnings.size());
    REQUIRE(causes[0].is_object());
    CHECK(causes[0].at("code") == "chain.exportLiveState");
    const auto rebuilt =
        backlinedsp::i18n::trJson("engine.status.chain.warning", nlohmann::json{{"cause", causes[0]}}.dump());
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == warnings[0].get<std::string>());
}
