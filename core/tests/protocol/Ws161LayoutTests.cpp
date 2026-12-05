// Tests de WS-161: `channel.addBus` compuesto cuando el plugin rechaza el layout (`plugin.layoutUnsupported`), con un
// AudioHost real y el plugin de pruebas (TestPlugin, sin plugins de fabricante). Nombres en ASCII (ctest/Windows).

#include "../engine/Ws056Support.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using json = nlohmann::json;

TEST_CASE("routing: add bus with plugin that rejects the layout leaves no trace and retries cleanly",
          "[ws161][host][routing]")
{
    ws056::RigOptions options;
    options.testPlugin.stereoOnly = true; // el plugin de pruebas rechaza un bus mono
    ws056::HostRig rig(options);
    rig.session.channels = {ws056::channel(1, {1}, {1})};
    rig.session.nextId.ch = 2;
    REQUIRE(rig.start());
    const auto before = rig.session.channels;
    const auto nextBefore = rig.session.nextId;
    const auto generation = rig.generation();

    ChannelAddBus mono;
    mono.name = "Reverb";
    mono.width = 1;
    mono.plugin = ws056::testPluginRef();
    BusSendFrom from;
    from.channelId = ChannelId{1};
    from.gainDb = -60.0f;
    mono.sendFrom = from;

    const auto expectNoTrace = [&]
    {
        CHECK(rig.session.channels == before);
        CHECK(rig.session.plugins.empty());
        CHECK(rig.session.nextId.ch == nextBefore.ch);
        CHECK(rig.session.nextId.pl == nextBefore.pl);
        CHECK(rig.session.nextId.nd == nextBefore.nd);
        CHECK(rig.generation() == generation);
        CHECK(test::TestPlugin::liveInstances() == 0);
        CHECK(rig.host->instanceStatus(PluginId{1}) != InstanceStatus::Ready);
    };

    const auto first = rig.apply(mono);
    REQUIRE_FALSE(first.ok());
    CHECK(first.error->code == ErrorCode::PluginLayoutUnsupported);
    expectNoTrace();

    // El mismo pedido invalido vuelve a fallar con el mismo error (no se acepta en silencio por «ya fallo asi»).
    const auto again = rig.apply(mono);
    REQUIRE_FALSE(again.ok());
    CHECK(again.error->code == ErrorCode::PluginLayoutUnsupported);
    expectNoTrace();

    // Un reintento valido (bus estereo) funciona, con los ids que habria recibido el primero.
    ChannelAddBus stereo = mono;
    stereo.width = 2;
    const auto ok = rig.apply(stereo);
    REQUIRE(ok.ok());
    const auto data = json::parse(ok.data);
    CHECK(data.at("channelId") == "ch2");
    CHECK(data.at("pluginId") == "pl1");
    CHECK(data.at("nodeId") == "nd1");
    CHECK(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    CHECK(test::TestPlugin::liveInstances() == 1);
}
