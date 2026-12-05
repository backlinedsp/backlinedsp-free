// WS-253 (b): lógica pura de la reclasificación de avisos. Tabla de los códigos de aviso del motor
// (`planEngineAlert`: qué se enseña, en rojo o ámbar, de qué sesión es y qué apaga), el texto neutro de «solos
// quitados» y el vaciado de la lista al abrir otra sesión cuando un aviso del motor se adelanta al estado. Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
const std::vector<std::string> kRed = {"audio.deviceLost",      "audio.deviceFailed",   "plugin.loadFailed",
                                       "audio.channelRejected", "plugin.notInCatalog",  "session.pluginMissing",
                                       "audio.deviceMissing",   "plugin.stateRejected", "plugin.nonFinite",
                                       "license.overLimit"};
const std::vector<std::string> kAmber = {
    "plugin.latencyDiffers", "plugin.noState",     "channel.listenExpired",      "plugin.listenExpired",
    "network.lanFailed",     "listen.unavailable", "session.originalCopyFailed", "channel.chainOutGainRetired"};
const std::vector<std::string> kOut = {"plugin.slowState", "thumbnail.unavailable", "audio.reopening", "panic.on",
                                       "panic.off",        "audio.loopback"};
} // namespace

TEST_CASE("ws253b engine alerts: every failure that affects the sound goes to the list as red", "[ws253b][alerts]")
{
    for (const auto& code : kRed)
    {
        INFO(code);
        const auto plan = planEngineAlert(code, "error", "texto del motor");
        REQUIRE(plan.show);
        CHECK(plan.affectsSound);
        CHECK(plan.warning);
        CHECK(plan.text == "texto del motor");
        CHECK(plan.key.rfind("engine.notice." + code, 0) == 0);
        CHECK(isForwardedEngineCode(code));
    }
}

TEST_CASE("ws253b engine alerts: events that do not touch the sound are amber and never red", "[ws253b][alerts]")
{
    for (const auto& code : kAmber)
    {
        INFO(code);
        const auto plan = planEngineAlert(code, "warning", "texto");
        REQUIRE(plan.show);
        CHECK_FALSE(plan.affectsSound);
        CHECK(isForwardedEngineCode(code));
    }
}

TEST_CASE("ws253b engine alerts: the codes left out are neither forwarded nor shown", "[ws253b][alerts]")
{
    for (const auto& code : kOut)
    {
        INFO(code);
        CHECK_FALSE(isForwardedEngineCode(code));
        const auto plan = planEngineAlert(code, "info", "x");
        CHECK_FALSE(plan.show);
        CHECK(plan.resolves.empty());
    }
    CHECK_FALSE(isForwardedEngineCode("no.such.code"));
}

TEST_CASE("ws253b engine alerts: audio.deviceRestored shows nothing and switches off the device failures",
          "[ws253b][alerts]")
{
    CHECK(isForwardedEngineCode("audio.deviceRestored"));
    const auto plan = planEngineAlert("audio.deviceRestored", "info", "El dispositivo de audio volvió");
    CHECK_FALSE(plan.show);
    const std::set<std::string> resolves(plan.resolves.begin(), plan.resolves.end());
    CHECK(resolves.count(kKeyDeviceLost) == 1);
    CHECK(resolves.count(kKeyDeviceFailed) == 1);
    CHECK(resolves.count(kKeyDeviceMissing) == 1); // ronda 5, C-b4: el rojo de «no existe» también tiene apagado
    // ... y esas claves son las de las filas de los fallos que apaga.
    CHECK(planEngineAlert("audio.deviceLost", "warning", "x").key == kKeyDeviceLost);
    CHECK(planEngineAlert("audio.deviceFailed", "error", "x").key == kKeyDeviceFailed);
    CHECK(planEngineAlert("audio.deviceMissing", "warning", "x").key == kKeyDeviceMissing);
}

TEST_CASE("ws253b engine alerts: session.recoveryKept reaches the interface although the shell treats it apart",
          "[ws253b][alerts]")
{
    // Antes la fuente lo descartaba (sin `loadId`): el aviso existía en `AppShell` pero no podía llegar de un motor
    // real.
    CHECK(isForwardedEngineCode("session.recoveryKept"));
    CHECK_FALSE(planEngineAlert("session.recoveryKept", "warning", "x").show); // lo pinta `AppShell::showOutcome`
}

TEST_CASE("ws253b engine alerts: one entry per instance for plugin and channel failures, one per cause for the device",
          "[ws253b][alerts]")
{
    const auto a = planEngineAlert("plugin.loadFailed", "error", "Plugin A no se pudo cargar. Suena en seco.");
    const auto b = planEngineAlert("plugin.loadFailed", "error", "Plugin B no se pudo cargar. Suena en seco.");
    CHECK(a.key != b.key); // dos plugins que fallan son dos filas
    CHECK(a.key == planEngineAlert("plugin.loadFailed", "error", "Plugin A no se pudo cargar. Suena en seco.").key);
    // El dispositivo es uno solo: un segundo aviso sustituye al primero.
    CHECK(planEngineAlert("audio.deviceLost", "warning", "uno").key ==
          planEngineAlert("audio.deviceLost", "warning", "otro").key);
}

TEST_CASE("ws253b engine alerts: a missing text falls back to a short Spanish one", "[ws253b][alerts]")
{
    for (const auto& code : kRed)
    {
        const auto plan = planEngineAlert(code, "error", "");
        INFO(code);
        CHECK_FALSE(plan.text.empty());
    }
}

TEST_CASE("ws253b engine alerts: the failures of the session leave with it, those of the engine do not",
          "[ws253b][alerts]")
{
    CHECK_FALSE(planEngineAlert("audio.deviceLost", "warning", "x").sessionScoped);
    CHECK_FALSE(planEngineAlert("audio.deviceFailed", "error", "x").sessionScoped);
    CHECK_FALSE(planEngineAlert("audio.deviceMissing", "warning", "x").sessionScoped); // C2: el motor, no la sesión
    for (const char* code : {"plugin.loadFailed", "plugin.notInCatalog", "session.pluginMissing",
                             "audio.channelRejected", "plugin.stateRejected", "plugin.nonFinite"})
    {
        INFO(code);
        CHECK(planEngineAlert(code, "warning", "x").sessionScoped);
    }
}

TEST_CASE("ws253b solo cleared: the text names no cause because the engine reports one reason for all of them",
          "[ws253b][alerts]")
{
    const auto text = listen::soloClearedText();
    CHECK(text.find("ya no est") == std::string::npos); // no afirma que la escucha dejó de estar disponible
    CHECK(text.find("Se han quitado los solos") == 0);
    CHECK(text.find("por d") != std::string::npos); // dice qué cambió: por dónde suenan
}

TEST_CASE("ws253b center: a session change keeps the engine alerts that arrived after the previous refresh",
          "[ws253b][center]")
{
    NoticeCenter center;
    const auto put = [&](const std::string& key, std::int64_t at)
    {
        CenterNotice n;
        n.key = key;
        n.text = key;
        n.sessionScoped = true;
        center.upsert(n, at);
    };
    put("engine.notice.plugin.loadFailed|A", 100); // llegó antes del último refresco: de la sesión anterior
    put("engine.notice.plugin.loadFailed|B", 300); // llegó después: ya es de la sesión nueva
    put("session.problem", 300);                   // no es del motor: se va siempre
    CHECK(center.clearSession(200));
    CHECK_FALSE(center.contains("engine.notice.plugin.loadFailed|A"));
    CHECK(center.contains("engine.notice.plugin.loadFailed|B"));
    CHECK_FALSE(center.contains("session.problem"));
    // Sin referencia (la de antes) se va todo lo de la sesión.
    CHECK(center.clearSession());
    CHECK(center.size() == 0);
}
