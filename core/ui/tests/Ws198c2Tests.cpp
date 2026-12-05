// WS-198 (c2): lógica pura de los avisos de «cuando la interfaz se cierra sola» (V1–V4). Sin JUCE. Tabla de casos con
// el texto exacto de la maqueta aprobada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/EngineNotices.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
EngineNoticeInputs inputs()
{
    EngineNoticeInputs in;
    in.connected = true;
    in.engineVersion = "0.10.0-beta.21";
    in.appVersion = "0.10.0-beta.21";
    in.clockText = [](std::int64_t) { return std::string("19:53"); };
    return in;
}

UiLossInfo loss(std::uint64_t id, bool gaveUp = false, int relaunches = 1)
{
    UiLossInfo l;
    l.id = id;
    l.wallTimeMs = 1'700'000'000'000;
    l.cause = "crash";
    l.relaunches = relaunches;
    l.gaveUp = gaveUp;
    return l;
}
} // namespace

TEST_CASE("ws198c2 texts: the four notices say exactly what the approved mockup says", "[ws198c2][notices]")
{
    CHECK(textUiLost("19:53") == "La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.");
    CHECK(textAdoptedLive("19:53") ==
          "BacklineDSP ya estaba sonando sin ventana desde las 19:53. Esta ventana se ha conectado a él.");
    CHECK(textUiLostGaveUp(3) ==
          "La interfaz se cerró 3 veces seguidas; el audio siguió sonando. Si vuelve a pasar, guarda "
          "el informe de diagnóstico.");
    CHECK(textVersionMismatch("0.10.0-beta.20", "0.10.0-beta.21") ==
          "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21.");
    CHECK(textRestartConfirm() == "Reiniciar el motor corta el audio unos segundos.");
    CHECK(textRestarting() == "Reiniciando el motor…");
    CHECK(textRestartFailed() == "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.");
    CHECK(std::string(kActionSaveReport) == "Guardar informe");
    CHECK(std::string(kActionRestartEngine) == "Reiniciar el motor");
}

TEST_CASE("ws198c2 V1: one notice per uiLoss.id, also when the app opens hours later, never without uiLoss",
          "[ws198c2][notices]")
{
    EngineNoticeMemory memory; // ventana recién abierta
    auto in = inputs();
    CHECK(planEngineNotices(in, memory).empty()); // sin uiLoss no sale nada

    in.lifecycle.uiLoss = loss(1);
    auto plans = planEngineNotices(in, memory);
    REQUIRE(plans.size() == 1);
    CHECK(plans[0].kind == EngineNoticeKind::UiLost);
    CHECK(plans[0].key == "ui.loss");
    CHECK(plans[0].warning);
    CHECK(plans[0].text == "La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.");
    CHECK(plans[0].action.empty());

    // El mismo id no vuelve a salir (ni en la vuelta siguiente ni tras reconectar).
    CHECK(planEngineNotices(in, memory).empty());
    in.connected = false;
    CHECK(planEngineNotices(in, memory).empty());
    in.connected = true;
    CHECK(planEngineNotices(in, memory).empty());

    // Otra pérdida (otro id) sí.
    in.lifecycle.uiLoss = loss(2);
    CHECK(planEngineNotices(in, memory).size() == 1);

    // Una ventana nueva (memoria vacía) abierta horas después de la caída lo enseña igual.
    EngineNoticeMemory later;
    in.lifecycle.uiLoss = loss(2);
    CHECK(planEngineNotices(in, later).size() == 1);
}

TEST_CASE("ws198c2 connection: nothing is decided without the engine state", "[ws198c2][notices]")
{
    EngineNoticeMemory memory;
    auto in = inputs();
    in.connected = false;
    in.lifecycle.uiLoss = loss(1);
    in.adopted = true;
    in.engineVersion = "0.10.0-beta.20";
    CHECK(planEngineNotices(in, memory).empty());
    // Y no se gasta la memoria: al conectar sale todo.
    in.connected = true;
    CHECK(planEngineNotices(in, memory).size() == 2); // V1 y V4 (V2 no sale junto a V1)
}

TEST_CASE("ws198c2 V3: when the engine gave up the notice is V3 with the report button, instead of V1",
          "[ws198c2][notices]")
{
    EngineNoticeMemory memory;
    auto in = inputs();
    in.lifecycle.uiLoss = loss(4, true, 3);
    const auto plans = planEngineNotices(in, memory);
    REQUIRE(plans.size() == 1);
    CHECK(plans[0].kind == EngineNoticeKind::UiLostGaveUp);
    CHECK(plans[0].key == "ui.loss"); // sustituye a un V1 anterior en pantalla
    CHECK(plans[0].warning);
    CHECK(plans[0].text ==
          "La interfaz se cerró 3 veces seguidas; el audio siguió sonando. Si vuelve a pasar, guarda el "
          "informe de diagnóstico.");
    CHECK(plans[0].action == "Guardar informe");
    CHECK(planEngineNotices(in, memory).empty());
}

TEST_CASE("ws198c2 V2: only when this window adopted the engine, once, and only with a known time or a headless engine",
          "[ws198c2][notices]")
{
    {
        EngineNoticeMemory memory;
        auto in = inputs();
        in.lifecycle.uiLoss = loss(1);
        in.adopted = false; // la lanzó esta ventana: no hay nada que contar
        const auto plans = planEngineNotices(in, memory);
        REQUIRE(plans.size() == 1);
        CHECK(plans[0].kind == EngineNoticeKind::UiLost); // sólo V1
    }
    {
        // Adoptado con una caída registrada: sale V1 y NO V2 (dicen lo mismo: la ventana relanzada adopta el motor).
        EngineNoticeMemory memory;
        auto in = inputs();
        in.lifecycle.uiLoss = loss(1);
        in.adopted = true;
        const auto plans = planEngineNotices(in, memory);
        REQUIRE(plans.size() == 1);
        CHECK(plans[0].kind == EngineNoticeKind::UiLost);
        CHECK(planEngineNotices(in, memory).empty()); // y V2 tampoco sale después: la adopción ya se evaluó
    }
    {
        // Con V3 tampoco.
        EngineNoticeMemory memory;
        auto in = inputs();
        in.lifecycle.uiLoss = loss(4, true, 3);
        in.adopted = true;
        const auto plans = planEngineNotices(in, memory);
        REQUIRE(plans.size() == 1);
        CHECK(plans[0].kind == EngineNoticeKind::UiLostGaveUp);
    }
    {
        // Si la caída ya se había enseñado (misma ventana), el motor adoptado con hora conocida sí lleva V2,
        // informativo.
        EngineNoticeMemory memory;
        memory.lossShown = 1;
        auto in = inputs();
        in.lifecycle.uiLoss = loss(1);
        in.adopted = true;
        const auto plans = planEngineNotices(in, memory);
        REQUIRE(plans.size() == 1);
        CHECK(plans[0].kind == EngineNoticeKind::AdoptedLive);
        CHECK(plans[0].key == "ui.adopted");
        CHECK_FALSE(plans[0].warning);
        CHECK(plans[0].text ==
              "BacklineDSP ya estaba sonando sin ventana desde las 19:53. Esta ventana se ha conectado a él.");
        CHECK(plans[0].action.empty());
        CHECK(planEngineNotices(in, memory).empty()); // una vez
    }
    {
        // Motor `engine` adoptado sin caídas registradas: no hay nada que decir.
        EngineNoticeMemory memory;
        auto in = inputs();
        in.lifecycle.role = "engine";
        in.adopted = true;
        CHECK(planEngineNotices(in, memory).empty());
    }
    {
        // Motor independiente (`--headless`) adoptado: otro texto.
        EngineNoticeMemory memory;
        auto in = inputs();
        in.lifecycle.role = "headless";
        in.adopted = true;
        const auto plans = planEngineNotices(in, memory);
        REQUIRE(plans.size() == 1);
        CHECK(plans[0].kind == EngineNoticeKind::AdoptedLive);
        CHECK(plans[0].text == "Conectado a un motor independiente: no se cerrará al salir.");
    }
}

TEST_CASE("ws198c2 V4: only with two known and different versions, once per pair", "[ws198c2][notices]")
{
    EngineNoticeMemory memory;
    auto in = inputs();
    CHECK(planEngineNotices(in, memory).empty()); // iguales

    in.engineVersion.clear(); // aún sin saber la del motor
    CHECK(planEngineNotices(in, memory).empty());
    in.engineVersion = "0.10.0-beta.21";
    in.appVersion.clear();
    CHECK(planEngineNotices(in, memory).empty());

    in.appVersion = "0.10.0-beta.21";
    in.engineVersion = "0.10.0-beta.20";
    auto plans = planEngineNotices(in, memory);
    REQUIRE(plans.size() == 1);
    CHECK(plans[0].kind == EngineNoticeKind::VersionMismatch);
    CHECK(plans[0].key == "engine.version");
    CHECK(plans[0].warning);
    CHECK(plans[0].text == "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21.");
    CHECK(plans[0].action == "Reiniciar el motor");
    CHECK(planEngineNotices(in, memory).empty()); // la misma pareja no vuelve a salir

    // Otro motor con otra versión distinta sí.
    in.engineVersion = "0.10.0-beta.19";
    CHECK(planEngineNotices(in, memory).size() == 1);
}

TEST_CASE("ws198c2 confirmation: the restart asks with the approved text and the confirm button", "[ws198c2][notices]")
{
    CHECK(textRestartConfirm() == "Reiniciar el motor corta el audio unos segundos.");
    CHECK(std::string(kActionConfirmRestart) == "Confirmar reinicio");
}

TEST_CASE("ws198c2r versions: build metadata after + does not make two versions different", "[ws198c2][notices]")
{
    CHECK(sameVersion("0.10.0-beta.20", "0.10.0-beta.20"));
    CHECK(sameVersion("0.10.0-beta.20", "0.10.0-beta.20+local"));
    CHECK(sameVersion("0.10.0-beta.20+abc", "0.10.0-beta.20+def"));
    CHECK_FALSE(sameVersion("0.10.0-beta.20", "0.10.0-beta.21"));
    CHECK_FALSE(sameVersion("0.10.0-beta.20+local", "0.10.0-beta.21+local"));
    EngineNoticeMemory memory;
    auto in = inputs();
    in.engineVersion = "0.10.0-beta.20";
    in.appVersion = "0.10.0-beta.20+local";
    CHECK(planEngineNotices(in, memory).empty()); // misma versión: sin V4
    in.appVersion = "0.10.0-beta.21+local";
    const auto plans = planEngineNotices(in, memory);
    REQUIRE(plans.size() == 1);
    CHECK(plans[0].text ==
          "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21+local."); // las enteras
}

TEST_CASE("ws198c2r V4: an engine that is not the application's gets no button and ends with where to restart it; SHOW "
          "dims the button",
          "[ws198c2][notices]")
{
    auto in = inputs();
    in.engineVersion = "0.10.0-beta.20";
    in.restartable = false;
    const auto foreign = planVersionNotice(in);
    REQUIRE(foreign.has_value());
    CHECK(foreign->text == "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21. Reinícialo "
                           "desde donde lo lanzaste.");
    CHECK(foreign->action.empty());

    in.restartable = true;
    in.showMode = true;
    const auto show = planVersionNotice(in);
    REQUIRE(show.has_value());
    CHECK(show->text == "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21. Sal de SHOW para "
                        "reiniciar el motor.");
    CHECK(show->action == "Reiniciar el motor");
    CHECK_FALSE(show->actionEnabled);

    in.showMode = false;
    const auto normal = planVersionNotice(in);
    REQUIRE(normal.has_value());
    CHECK(normal->action == "Reiniciar el motor");
    CHECK(normal->actionEnabled);
    // SHOW tiene prioridad sobre la propiedad sólo si el motor es de la aplicación: uno ajeno nunca ofrece reiniciar.
    in.restartable = false;
    in.showMode = true;
    CHECK(planVersionNotice(in)->action.empty());
    CHECK(textOtherWindow() == "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo.");
    CHECK(textUnsavedChanges() == "Hay cambios sin guardar que no se pueden guardar aquí. Guarda la sesión con otro "
                                  "nombre y vuelve a intentarlo.");
    CHECK(textLeaveShow() == "Sal de SHOW para reiniciar el motor.");
}

TEST_CASE("ws198c2r combinations: V2 next to V4, V4 with an independent engine", "[ws198c2][notices]")
{
    // Motor independiente adoptado sin caídas, con versiones distintas: sale V2 (independiente) y V4 sin botón.
    EngineNoticeMemory memory;
    auto in = inputs();
    in.engineVersion = "0.10.0-beta.20";
    in.lifecycle.role = "headless";
    in.adopted = true;
    in.restartable = false;
    const auto plans = planEngineNotices(in, memory);
    REQUIRE(plans.size() == 2);
    CHECK(plans[0].kind == EngineNoticeKind::AdoptedLive);
    CHECK(plans[0].text == "Conectado a un motor independiente: no se cerrará al salir.");
    CHECK(plans[1].kind == EngineNoticeKind::VersionMismatch);
    CHECK(plans[1].action.empty());
    // Motor de la aplicación adoptado con una caída (V1) y versiones distintas: V1 y V4 con botón (sin V2).
    EngineNoticeMemory memory2;
    auto in2 = inputs();
    in2.engineVersion = "0.10.0-beta.20";
    in2.lifecycle.role = "engine";
    in2.lifecycle.uiLoss = loss(1);
    in2.adopted = true;
    const auto plans2 = planEngineNotices(in2, memory2);
    REQUIRE(plans2.size() == 2);
    CHECK(plans2[0].kind == EngineNoticeKind::UiLost);
    CHECK(plans2[1].kind == EngineNoticeKind::VersionMismatch);
    CHECK(plans2[1].action == "Reiniciar el motor");
}
