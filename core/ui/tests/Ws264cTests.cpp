// WS-264 (c2): lógica pura de las dos filas ámbar nuevas (`plugin.exception`, `engine.internalError`) y de la función
// que lee el plugin de un aviso `plugin.loadFailed`. Los textos del motor que se fijan aquí están copiados literales de
// `core/src/engine/AudioHost.cpp` y `EngineImpl.cpp` (c1): los dos lados fijan los mismos bytes (CA-c14). Nombres de
// TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
// Los siete avisos `plugin.exception` de c1 (nombre del catálogo, sin `plN`, formato ni detalle).
const std::vector<std::string> kExceptionTexts = {
    "Valhalla Room dio un error interno al mostrar un valor. El recall se aplicó entero.",
    "Valhalla Room dio un error interno al mostrar un valor. Se muestra el valor sin formato.",
    "Valhalla Room dio un error interno al fijar un parámetro. El parámetro conserva su valor.",
    "Valhalla Room dio un error interno al fijar un parámetro. Ese parámetro conserva su valor; el resto del recall se "
    "aplicó.",
    "Valhalla Room dio un error interno al empezar o terminar un gesto. El gesto no se le comunica.",
    "Valhalla Room dio un error interno al decir si tiene editor. Se trata como un plugin sin editor.",
    "Valhalla Room dio un error interno al medir su editor. Su editor se abrirá sin tamaño guardado.",
    "Valhalla Room dio un error interno al atender sus avisos. Sigue sonando."};
const std::string kInternalErrorText = "El motor tuvo un error interno y sigue funcionando.";
} // namespace

TEST_CASE("ws264c rows: the two new codes are forwarded and shown as amber", "[ws264c][alerts]")
{
    for (const char* code : {"plugin.exception", "engine.internalError"})
    {
        INFO(code);
        CHECK(isForwardedEngineCode(code));
        const auto plan = planEngineAlert(code, "warning", "texto");
        REQUIRE(plan.show);
        CHECK_FALSE(plan.affectsSound); // ámbar, nunca rojo
        CHECK(plan.warning);
        CHECK(plan.text == "texto");
        CHECK(plan.resolves.empty());
    }
    CHECK(planEngineAlert("plugin.exception", "warning", "x").sessionScoped);
    CHECK_FALSE(planEngineAlert("engine.internalError", "warning", "x").sessionScoped);
}

TEST_CASE("ws264c rows: the engine texts are shown as they come and an empty one falls back to the short text",
          "[ws264c][alerts]")
{
    for (const auto& text : kExceptionTexts)
    {
        INFO(text);
        const auto plan = planEngineAlert("plugin.exception", "warning", text);
        REQUIRE(plan.show);
        CHECK(plan.text == text);
    }
    CHECK(planEngineAlert("engine.internalError", "warning", kInternalErrorText).text == kInternalErrorText);
    CHECK(planEngineAlert("plugin.exception", "warning", "").text == "Un plugin dio un error interno: el motor sigue.");
    CHECK(planEngineAlert("engine.internalError", "warning", "").text == kInternalErrorText);
}

TEST_CASE("ws264c rows: keys, one per plugin and operation (N5) and one fixed for the engine", "[ws264c][alerts]")
{
    const auto a = kExceptionTexts[0];
    const auto b = kExceptionTexts[2]; // el mismo plugin, otra operación
    const std::string other = "Reverb sala dio un error interno al mostrar un valor. El recall se aplicó entero.";
    CHECK(engineAlertKey("plugin.exception", a) == engineAlertKey("plugin.exception", a)); // el mismo texto: una
    CHECK(engineAlertKey("plugin.exception", a) != engineAlertKey("plugin.exception", other));
    CHECK(engineAlertKey("plugin.exception", a) != engineAlertKey("plugin.exception", b)); // N5: dos operaciones
    std::set<std::string> keys{engineAlertKey("plugin.exception", a), engineAlertKey("plugin.exception", a),
                               engineAlertKey("plugin.exception", b), engineAlertKey("plugin.exception", other)};
    CHECK(keys.size() == 3);
    // `engine.internalError`: una clave fija, diga lo que diga el texto.
    CHECK(engineAlertKey("engine.internalError", kInternalErrorText) == "engine.notice.engine.internalError");
    CHECK(engineAlertKey("engine.internalError", "otro") == engineAlertKey("engine.internalError", kInternalErrorText));
    CHECK(planEngineAlert("engine.internalError", "warning", kInternalErrorText).key ==
          "engine.notice.engine.internalError");
}

TEST_CASE("ws264c session scope: plugin.exception leaves with the session and engine.internalError stays",
          "[ws264c][alerts]")
{
    NoticeCenter center;
    const auto put = [&](const std::string& code, const std::string& text, std::int64_t at)
    {
        const auto plan = planEngineAlert(code, "warning", text);
        REQUIRE(plan.show);
        center.upsert(
            {plan.key, NoticeRank::Engine, plan.warning, plan.text, {}, true, plan.affectsSound, plan.sessionScoped},
            at);
    };
    put("plugin.exception", kExceptionTexts[0], 100);
    put("engine.internalError", kInternalErrorText, 100);
    REQUIRE(center.size() == 2);
    CHECK(center.clearSession(INT64_MAX)); // abrir otra sesión
    REQUIRE(center.size() == 1);
    CHECK(center.contains("engine.notice.engine.internalError"));
    // Un aviso que llegó después del último refresco (antes del estado de la sesión nueva) se conserva.
    put("plugin.exception", kExceptionTexts[1], 500);
    CHECK_FALSE(center.clearSession(400));
    CHECK(center.size() == 2);
}

TEST_CASE("ws264c pure helper: pluginIdOfLoadFailedText with the three real texts of the engine", "[ws264c][alerts]")
{
    // AudioHost.cpp, sesión que carga (`loadError` + «. Suena en seco.»).
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl3: pl3 (Valhalla Room, vst3) no acepta 2 canales a 48000 Hz. "
                                   "Suena en seco.") == "pl3");
    // AudioHost.cpp, `prepare` falló al abrir el dispositivo (WS-268), con la excepción del plugin.
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl12: pl12 (Valhalla Room, vst3) no acepta 1 canal a 44100 Hz "
                                   "(excepción del plugin: boom). Suena en seco.") == "pl12");
    // AudioHost.cpp, llegada asíncrona fallida (`loadError` sin sufijo).
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl7: el plugin no devolvió ninguna instancia") == "pl7");
    // `loadError` sin detalle.
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl9") == "pl9");
}

TEST_CASE("ws264c pure helper: pluginIdOfLoadFailedText without an id", "[ws264c][alerts]")
{
    CHECK(pluginIdOfLoadFailedText("").empty());
    CHECK(pluginIdOfLoadFailedText("EQ voz no se pudo cargar: falta un archivo. Suena en seco.").empty()); // WS-253
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar EQ voz: falta un archivo.").empty());
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl: sin número").empty());
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar plugin3: x").empty()); // «pl» seguido de letras
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar pl3x: x").empty());
    CHECK(pluginIdOfLoadFailedText("No se pudo cargar ").empty());
    CHECK(pluginIdOfLoadFailedText("Valhalla: No se pudo cargar pl3").empty()); // sólo al principio del texto
}
