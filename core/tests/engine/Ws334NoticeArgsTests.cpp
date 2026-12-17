// WS-334 (a6): el único test de idioma de la fase 1a. Avisos REALES del motor (AudioHost directo, hilo del test = main,
// dispositivo simulado en modo manual, sin ventanas ni plugins reales): para cada aviso que sale con `args`, componer
// `engine.notice.<code>` con esos `args` en español da exactamente el `message` que sigue saliendo como respaldo. No
// comprueba nada en inglés (regla del proyecto, 2026-12-10). Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "Ws056Support.h"
#include "audio/JuceRuntime.h"
#include "audio/SimulatedAudioEngine.h"
#include "engine/AudioHost.h"
#include "plugins/ParamProjection.h"

#include "FaultyPluginFormat.h" // tras los anteriores: usa PluginModel y ParamProjection sin incluirlos

#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace backlinedsp;

namespace
{
/// HostRig con ch1 (1 -> 1) con pl1 («Faulty», el plugin de prueba de WS-264) a 48 kHz. @thread main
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

/// Compara cada aviso con `args` contra el catálogo en español y anota qué códigos se comprobaron.
void checkParity(const std::vector<Notice>& notices, std::set<std::string>& seen, std::size_t& checked)
{
    for (const auto& notice : notices)
    {
        if (notice.args.empty())
            continue;
        INFO(notice.code << " | " << notice.args << " | " << notice.message);
        REQUIRE(nlohmann::json::parse(notice.args).is_object());
        const auto text = i18n::trJson("engine.notice." + notice.code, notice.args);
        REQUIRE(text.has_value());
        CHECK(*text == notice.message);
        seen.insert(notice.code);
        ++checked;
    }
}
} // namespace

TEST_CASE("ws334 engine notices: the es catalog rebuilds the message", "[ws334][audio]")
{
    i18n::resetForTests();
    std::set<std::string> seen;
    std::size_t checked = 0;

    SECTION("plugin.loadFailed: rejected, rejected with an exception, created with an exception, loader text")
    {
        {
            auto plan = std::make_shared<testing::FaultPlan>();
            plan->prepareRejects = true;
            FaultyRig e(plan);
            REQUIRE(e.rig.start());
            e.cycle();
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 1);
        }
        {
            auto plan = std::make_shared<testing::FaultPlan>();
            plan->prepare = 1; // prepare() lanza: «(excepción del plugin: …)»
            FaultyRig e(plan);
            REQUIRE(e.rig.start());
            e.cycle();
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 2);
        }
        {
            auto plan = std::make_shared<testing::FaultPlan>();
            plan->instantiate = 1; // el constructor del plugin lanza
            FaultyRig e(plan);
            REQUIRE(e.rig.start());
            e.cycle();
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 3);
        }
        {
            auto plan = std::make_shared<testing::FaultPlan>();
            plan->asyncInstantiate = true; // llega sin instancia y con el texto del cargador
            plan->asyncWithoutInstance = true;
            FaultyRig e(plan);
            REQUIRE(e.rig.start());
            REQUIRE(e.format->deliverArrivals() == 1u);
            e.cycle();
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 4);
        }
        CHECK(seen == std::set<std::string>{"plugin.loadFailed"});
    }

    SECTION("plugin.exception")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        plan->valueToText = 1; // el texto de un valor lanza al proyectar los parámetros de la instancia nueva
        FaultyRig e(plan);
        REQUIRE(e.rig.start());
        e.cycle();
        checkParity(e.rig.notices, seen, checked);
        CHECK(seen.count("plugin.exception") == 1);
    }

    SECTION("plugin.stateRejected: without and with an exception of the plugin")
    {
        {
            auto plan = std::make_shared<testing::FaultPlan>();
            FaultyRig e(plan);
            PluginState other;
            other.codec = "otro-codec"; // el plugin no lo reconoce: setState devuelve false sin lanzar
            e.rig.session.plugins.front().state = other;
            REQUIRE(e.rig.start());
            e.cycle();
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 1);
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
            checkParity(e.rig.notices, seen, checked);
            CHECK(checked == 2);
        }
        CHECK(seen == std::set<std::string>{"plugin.stateRejected"});
    }

    SECTION("plugin.notInCatalog")
    {
        auto plan = std::make_shared<testing::FaultPlan>();
        FaultyRig e(plan);
        auto other = testing::faultyDescription();
        other.ref.uid = "ws334.other"; // el catálogo no está vacío: se sabe que el plugin de la sesión falta
        other.ref.name = "Otro";
        e.rig.catalog.entries = {other};
        REQUIRE(e.rig.start());
        e.cycle();
        checkParity(e.rig.notices, seen, checked);
        CHECK(seen.count("plugin.notInCatalog") == 1);
    }

    SECTION("plugin.nonFinite")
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
        checkParity(rig.notices, seen, checked);
        CHECK(seen.count("plugin.nonFinite") == 1);
    }

    SECTION("plugin.latencyDiffers")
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
        checkParity(rig.notices, seen, checked);
        CHECK(seen.count("plugin.latencyDiffers") == 1);
    }

    SECTION("audio.channelRejected: with a name it carries args, without one it does not")
    {
        using namespace backlinedsp::ws056;
        HostRig rig;
        rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2}), channel(3, {1, 2, 2}, {2})};
        rig.session.channels[1].name = "Voz"; // ch2 con tres entradas: no compila
        // ch3 también: el aviso dice «Canal 3» y manda su número como dato (WS-348)
        rig.session.channels[2].name.clear();
        rig.session.nextId.ch = 4;
        REQUIRE(rig.start());
        checkParity(rig.notices, seen, checked);
        CHECK(seen.count("audio.channelRejected") == 1);
        const auto unnamed = std::find_if(rig.notices.begin(), rig.notices.end(), [](const Notice& n)
                                          { return n.code == "audio.channelRejected" && n.channelId == ChannelId{3}; });
        REQUIRE(unnamed != rig.notices.end());
        CHECK(unnamed->message == "Canal 3 no suena: no se pudo montar en el motor.");
        REQUIRE_FALSE(unnamed->args.empty());
        CHECK(nlohmann::json::parse(unnamed->args).at("channel") ==
              nlohmann::json{{"code", "session.label.channel"}, {"args", {{"number", 3}}}});
    }

    CHECK(checked >= 1);
}
