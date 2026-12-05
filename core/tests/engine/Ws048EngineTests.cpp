// WS-048 (a): plugin.load devuelve la latencia real de la instancia y avisa si difiere de la del catálogo. AudioHost
// con dispositivo simulado (sin hardware), TestPlugin con latencia conocida. Nombres en ASCII (ctest/Windows).

#include "Ws056Support.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using json = nlohmann::json;

namespace
{
/// Rig con un canal mono vacío, el TestPlugin con `real` muestras de latencia y `catalog48k` anunciado por el catálogo.
struct LoadRig
{
    LoadRig(int real, int catalog48k) : rig(options(real))
    {
        rig.catalog.entries[0].latencySamples48k = catalog48k;
        rig.session.channels = {channel(1, {1}, {1})};
        rig.session.nextId = {2, 1, 1, 1};
        REQUIRE(rig.start());
        rig.notices.clear();
    }

    static RigOptions options(int real)
    {
        RigOptions o;
        o.testPlugin.latencyAfterPrepare = real;
        return o;
    }

    json load()
    {
        const auto outcome = rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()});
        REQUIRE(outcome.ok());
        rig.pump();
        return json::parse(outcome.data);
    }

    const Notice* latencyNotice() const
    {
        for (const auto& n : rig.notices)
            if (n.code == "plugin.latencyDiffers")
                return &n;
        return nullptr;
    }

    HostRig rig;
};
} // namespace

TEST_CASE("ws048 load: plugin.load answers with the real latency and stays quiet when the catalog agrees",
          "[ws048][engine]")
{
    LoadRig r(37, 37);
    const auto data = r.load();
    CHECK(data.at("nodeId") == "pl1");
    CHECK(data.at("latencySamples") == 37);
    CHECK(r.latencyNotice() == nullptr);
}

TEST_CASE("ws048 load: a catalog latency far from the real one raises plugin.latencyDiffers", "[ws048][engine]")
{
    LoadRig r(37, 500);
    const auto data = r.load();
    CHECK(data.at("latencySamples") == 37); // el result lleva la real, no la del catalogo
    const auto* notice = r.latencyNotice();
    REQUIRE(notice != nullptr);
    CHECK(notice->level == NoticeLevel::Warning);
    CHECK(notice->message.find("37") != std::string::npos);
    CHECK(notice->message.find("500") != std::string::npos);
}

TEST_CASE("ws048 load: the tolerance is one block of the session buffer", "[ws048][engine]")
{
    {
        LoadRig inside(37, 37 + 64); // diferencia de exactamente un bloque (64): no avisa
        inside.load();
        CHECK(inside.latencyNotice() == nullptr);
    }
    {
        LoadRig outside(37, 37 + 65);
        outside.load();
        CHECK(outside.latencyNotice() != nullptr);
    }
}

TEST_CASE("ws048 load: a catalog entry without measurement never raises the notice", "[ws048][engine]")
{
    LoadRig r(37, -1);
    const auto data = r.load();
    CHECK(data.at("latencySamples") == 37);
    CHECK(r.latencyNotice() == nullptr);
}

TEST_CASE("ws048 load: a plugin that is not in the catalog answers latencySamples null", "[ws048][engine]")
{
    LoadRig r(0, 0);
    const PluginRef ghost{PluginFormatId::Vst3, "ws.not.installed", "Fantasma", "Nadie", "1.0", ""};
    const auto outcome = r.rig.apply(PluginLoad{ChannelId{1}, std::nullopt, ghost});
    REQUIRE(outcome.ok());
    const auto data = json::parse(outcome.data);
    CHECK(data.at("nodeId") == "pl1");
    REQUIRE(data.contains("latencySamples"));
    CHECK(data.at("latencySamples").is_null());
    CHECK(r.latencyNotice() == nullptr);
}

TEST_CASE("ws048 load: plugin.copy and other edits keep their plain result", "[ws048][engine]")
{
    LoadRig r(37, 37);
    r.load();
    const auto copied = r.rig.apply(PluginCopy{PluginId{1}, ChannelId{1}, std::nullopt});
    REQUIRE(copied.ok());
    const auto data = json::parse(copied.data);
    CHECK(data.at("nodeId") == "pl2");
    CHECK_FALSE(data.contains("latencySamples")); // sólo plugin.load la lleva
}
