// WS-125: guardián del primer plano del motor sin ventanas. La decisión (foregroundGuardianActs) con un caso por
// excepción; EngineOptions::foregroundGuardian y BACKLINEDSP_NO_FOREGROUND_GUARDIAN=1 (applyLaunch) lo apagan; el
// AudioHost lo fija con su opción y pasa el registro de devoluciones a AudioPumpResult::log (sólo al informe de
// diagnóstico, sin difundir). Las pruebas con ventanas están en plugins/Ws125ForegroundTests.cpp. Nombres de TEST_CASE
// en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/engine/Engine.h"
#include "plugins/JucePluginEditorHost.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using plugins_detail::ForegroundActivation;
using plugins_detail::foregroundGuardianActs;
using plugins_detail::JucePluginEditorHost;

namespace
{
/// Una activación que el guardián debe frenar: primer plano de otra aplicación, sin petición ni gesto.
ForegroundActivation unrequested()
{
    ForegroundActivation activation;
    activation.enabled = true;
    activation.foreignForeground = true;
    activation.clientAsked = false;
    activation.msSinceInput = 5000;
    activation.buttonDownOverOurs = false;
    return activation;
}

/// Deja el guardián como estaba al salir (es del proceso).
struct KeeperRestore
{
    bool prevent = JucePluginEditorHost::foregroundPreventionEnabled();
    bool giveBack = JucePluginEditorHost::foregroundReturnEnabled();
    ~KeeperRestore()
    {
        JucePluginEditorHost::setForegroundKeeper(prevent, giveBack);
    }
};
} // namespace

TEST_CASE("ws125 guardian: it acts on an activation nobody asked for", "[ws125][guardian]")
{
    CHECK(foregroundGuardianActs(unrequested()));
}

TEST_CASE("ws125 guardian: each exception lets the activation through", "[ws125][guardian]")
{
    auto activation = unrequested();
    SECTION("the layer is off (EngineOptions::foregroundGuardian or a test)")
    {
        activation.enabled = false;
    }
    SECTION("the foreground was not another application (ours or nobody)")
    {
        activation.foreignForeground = false;
    }
    SECTION("the client asked for it (bringToFront, kForegroundClientAskMs)")
    {
        activation.clientAsked = true;
    }
    SECTION("recent user input, mouse or keyboard (taskbar and Alt+Tab included)")
    {
        activation.msSinceInput = plugins_detail::kForegroundUserInputMs - 1;
    }
    SECTION("a mouse button held over a window of ours (long press)")
    {
        activation.buttonDownOverOurs = true;
    }
    CHECK_FALSE(foregroundGuardianActs(activation));
}

TEST_CASE("ws125 guardian: input older than the threshold is not a gesture", "[ws125][guardian]")
{
    auto activation = unrequested();
    activation.msSinceInput = plugins_detail::kForegroundUserInputMs;
    CHECK(foregroundGuardianActs(activation));
    CHECK(plugins_detail::kForegroundUserInputMs == 500);
    CHECK(plugins_detail::kForegroundClientAskMs == 2000);
}

TEST_CASE("ws125 guardian: on by default and BACKLINEDSP_NO_FOREGROUND_GUARDIAN turns it off", "[ws125][launch]")
{
    EngineLaunch launch;
    launch.role = EngineRole::Engine;
    unsetEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN");
    EngineOptions defaults;
    applyLaunch(launch, defaults);
    CHECK(defaults.foregroundGuardian);

    setEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN", "1");
    EngineOptions off;
    applyLaunch(launch, off);
    unsetEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN");
    CHECK_FALSE(off.foregroundGuardian);

    setEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN", "0");
    EngineOptions zero;
    applyLaunch(launch, zero);
    unsetEnv("BACKLINEDSP_NO_FOREGROUND_GUARDIAN");
    CHECK(zero.foregroundGuardian);
}

TEST_CASE("ws125 guardian: the audio host sets it from its option", "[ws125][host]")
{
    KeeperRestore restore;
    {
        RigOptions options;
        options.openDevice = false;
        options.foregroundGuardian = false;
        HostRig rig(options);
        rig.create();
        CHECK_FALSE(JucePluginEditorHost::foregroundPreventionEnabled());
        CHECK_FALSE(JucePluginEditorHost::foregroundReturnEnabled());
    }
    {
        RigOptions options;
        options.openDevice = false;
        HostRig rig(options);
        rig.create();
        CHECK(JucePluginEditorHost::foregroundPreventionEnabled());
        CHECK(JucePluginEditorHost::foregroundReturnEnabled());
    }
}

TEST_CASE("ws125 guardian: each give-back goes to the pump log, not to the clients", "[ws125][host]")
{
    RigOptions options;
    options.openDevice = false;
    HostRig rig(options);
    rig.create();
    rig.host->begin(rig.session);
    (void)rig.pump();
    (void)JucePluginEditorHost::takeForegroundLog(); // lo que hubiera de antes
    JucePluginEditorHost::appendForegroundLog("prueba ws125: devuelto a code.exe");
    const auto pumped = rig.pump();
    REQUIRE(pumped.log.size() == 1);
    CHECK(pumped.log[0].level == NoticeLevel::Info);
    CHECK(pumped.log[0].code == "editor.foregroundReturned");
    CHECK(pumped.log[0].message == "prueba ws125: devuelto a code.exe");
    CHECK(std::none_of(pumped.notices.begin(), pumped.notices.end(),
                       [](const Notice& n) { return n.code == "editor.foregroundReturned"; }));
    CHECK(rig.pump().log.empty()); // se vacía en cada pump

    for (int i = 0; i < 70; ++i) // como mucho 64 sin recoger: caen las más antiguas
        JucePluginEditorHost::appendForegroundLog("línea " + std::to_string(i));
    const auto many = rig.pump();
    REQUIRE(many.log.size() == 64);
    CHECK(many.log.front().message == "línea 6");
    CHECK(many.log.back().message == "línea 69");
}
