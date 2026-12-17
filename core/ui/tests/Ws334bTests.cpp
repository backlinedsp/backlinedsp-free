// WS-334 (1b): la interfaz compone el texto de un aviso del motor con su `code` + `args` (ADR-0019 §9, enmienda del
// 2026-12-10). Lógica pura, sin ventanas. Los casos de función (motor antiguo, `args` ilegible, clave desconocida,
// marcador sin valor, reserva de la interfaz, paridad en español) NO son tests de idioma: corren en español. El único
// test de idioma es el último, con una muestra en inglés (regla del proyecto, 2026-12-10). Nombres de TEST_CASE sólo
// ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp::ui;

namespace
{
struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests();
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

const std::string kLoadFailedEs = "No se pudo cargar EQ voz: no acepta 2 canales a 96000 Hz. Suena en seco.";
const std::string kLoadFailedArgs =
    R"({"plugin":"EQ voz","cause":{"code":"plugin.rejected","args":{"count":2,"rate":96000}}})";
} // namespace

TEST_CASE("ws334b compose: the Spanish catalog rebuilds the message the engine sent", "[ws334b][engine-text]")
{
    LanguageGuard guard;
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed", kLoadFailedArgs, kLoadFailedEs) ==
          kLoadFailedEs);
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.latencyDiffers",
                            R"({"plugin":"Comp","count":64,"expected":32})",
                            "Comp: la latencia real es de 64 muestras y el catálogo anunciaba 32.") ==
          "Comp: la latencia real es de 64 muestras y el catálogo anunciaba 32.");
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.exception",
                            R"({"plugin":"Comp","form":"valueToText.recallWhole"})",
                            "Comp dio un error interno al mostrar un valor. El recall se aplicó entero.") ==
          "Comp dio un error interno al mostrar un valor. El recall se aplicó entero.");
}

TEST_CASE("ws334b compose: anything missing shows the engine message as is", "[ws334b][engine-text]")
{
    LanguageGuard guard;
    // Un motor antiguo no manda `args`.
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed", {}, "texto del motor") == "texto del motor");
    // `args` que no se puede leer, que no es un objeto o con un marcador sin valor.
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed", "{no es json", "texto del motor") ==
          "texto del motor");
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed", "[1,2]", "texto del motor") ==
          "texto del motor");
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed", R"({"cause":{"code":"plugin.duplicate"}})",
                            "texto del motor") == "texto del motor"); // falta {plugin}
    // Un código sin clave en el catálogo (un módulo, o un motor más nuevo) y una causa desconocida.
    CHECK(composeEngineText(EngineTextKind::Notice, "modulo.algo", R"({"x":1})", "texto del motor") ==
          "texto del motor");
    CHECK(composeEngineText(EngineTextKind::Notice, "plugin.loadFailed",
                            R"({"plugin":"EQ","cause":{"code":"causa.nueva","args":{}}})",
                            "texto del motor") == "texto del motor");
    // Un código vacío tampoco rompe nada.
    CHECK(composeEngineText(EngineTextKind::Notice, "", R"({"a":1})", "texto del motor") == "texto del motor");
}

TEST_CASE("ws334b compose: text from a plugin or a driver goes through untouched", "[ws334b][engine-text]")
{
    LanguageGuard guard;
    const std::string text = composeEngineText(
        EngineTextKind::Notice, "plugin.loadFailed",
        R"({"plugin":"{count} \"A\\B\" ñ","cause":{"code":"plugin.createThrew","args":{"exception":"fallo {rate} del plugin"}}})",
        "respaldo");
    CHECK(text ==
          "No se pudo cargar {count} \"A\\B\" ñ: el plugin lanzó una excepción al crearse: fallo {rate} del plugin. "
          "Suena en seco.");
}

TEST_CASE("ws334b alerts: the plan composes from args and the identity keeps using the message", "[ws334b][alerts]")
{
    LanguageGuard guard;
    const auto withArgs = planEngineAlert("plugin.loadFailed", "error", kLoadFailedEs, "pl3", {}, kLoadFailedArgs);
    const auto without = planEngineAlert("plugin.loadFailed", "error", kLoadFailedEs, "pl3");
    CHECK(withArgs.show);
    CHECK(withArgs.text == kLoadFailedEs);
    CHECK(without.text == kLoadFailedEs);
    CHECK(withArgs.key == without.key);
    CHECK(engineAlertKey("plugin.loadFailed", kLoadFailedEs, "pl3") == withArgs.key);
}

TEST_CASE("ws334b alerts: with no message and no args the interface reserve says it (Spanish unchanged)",
          "[ws334b][alerts]")
{
    LanguageGuard guard;
    CHECK(planEngineAlert("plugin.loadFailed", "error", "", "pl3").text ==
          "Un plugin no se pudo cargar. Suena en seco.");
    CHECK(planEngineAlert("engine.internalError", "warning", "").text ==
          "El motor tuvo un error interno y sigue funcionando.");
    CHECK(planEngineAlert("channel.listenExpired", "warning", "", "ch2").text ==
          "«Escuchar entrada» se soltó: la interfaz dejó de confirmarlo.");
    CHECK(planEngineAlert("listen.unavailable", "warning", "").text == "La escucha no está disponible.");
}

TEST_CASE("ws334 engine alert composes from code and args", "[ws334b][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    const auto composed = planEngineAlert("plugin.loadFailed", "error", kLoadFailedEs, "pl3", {}, kLoadFailedArgs);
    CHECK(composed.text == "Couldn't load EQ voz: doesn't accept 2 channels at 96000 Hz. Signal passes through dry.");
    // El mismo aviso sin `args` (un motor antiguo) enseña el `message` tal cual, en español, aunque la interfaz esté en
    // inglés.
    CHECK(planEngineAlert("plugin.loadFailed", "error", kLoadFailedEs, "pl3").text == kLoadFailedEs);
}

// WS-334 (2b): el texto de un error de orden (`errorTextOf`) se compone con `error.args` y las claves `engine.error.*`.
// Los casos de función corren en español (respaldo sin `args`, sin clave, JSON ilegible, error de un módulo); el único
// test de idioma de la 2b es el último.
namespace
{
CommandOutcome failed(const std::string& code, const std::string& message, const std::string& args)
{
    CommandOutcome outcome;
    outcome.type = "routing.connect";
    outcome.result = CommandResult::Invalid;
    outcome.errorCode = code;
    outcome.message = message;
    outcome.args = args;
    return outcome;
}

const std::string kCycleOutputEs = "La salida a ch2 crearía un ciclo en el grafo";
const std::string kCycleOutputArgs = R"({"channel":"ch2","form":"output"})";
} // namespace

TEST_CASE("ws334e error text: the Spanish catalog rebuilds the message and the fallbacks keep it",
          "[ws334e][engine-text]")
{
    LanguageGuard guard;
    // Con `args`, en español, sale lo mismo que mandó el motor.
    CHECK(errorTextOf(failed("routing.cycle", kCycleOutputEs, kCycleOutputArgs)) == kCycleOutputEs);
    CHECK(errorTextOf(failed("routing.cycle", "La conexión crearía un ciclo en el grafo del canal", "{}")) ==
          "La conexión crearía un ciclo en el grafo del canal");
    // Sin `args`, con `args` ilegibles o que no son un objeto, sin clave en el catálogo o sin código: `message`.
    CHECK(errorTextOf(failed("routing.cycle", "texto del motor", "")) == "texto del motor");
    CHECK(errorTextOf(failed("routing.cycle", "texto del motor", "{no es json")) == "texto del motor");
    CHECK(errorTextOf(failed("routing.cycle", "texto del motor", "[1,2]")) == "texto del motor");
    CHECK(errorTextOf(failed("no.such.code", "texto del motor", "{}")) == "texto del motor");
    CHECK(errorTextOf(failed("", "texto del motor", "{}")) == "texto del motor");
    // Un marcador sin valor (el motor y la interfaz no coinciden): `message`.
    CHECK(errorTextOf(failed("routing.cycle", "texto del motor", R"({"form":"output"})")) == "texto del motor");
    // El error de un módulo (`license.required`) no tiene clave `engine.error.*`: conserva su texto.
    CHECK(errorTextOf(failed("license.required", "Esta función es de la edición Pro", "{}")) ==
          "Esta función es de la edición Pro");
    // Lo que da el usuario o el sistema entra como texto y no se interpreta (llaves y comillas).
    const std::string pathArgs = R"({"path":"C:\\a\\{b}\"c\".vst3"})";
    const std::string pathText = R"(El archivo no está en la lista negra: C:\a\{b}"c".vst3)";
    CHECK(errorTextOf(failed("notFound.blacklist", "x", pathArgs)) == pathText);
}

TEST_CASE("ws334 engine error composes from code and args", "[ws334e][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    const auto outcome = failed("routing.cycle", kCycleOutputEs, kCycleOutputArgs);
    CHECK(errorTextOf(outcome) == "Routing to ch2 would create a loop in the graph");
    // La identidad no cambia: `message` y `errorCode` siguen siendo los del motor.
    CHECK(outcome.message == kCycleOutputEs);
    CHECK(outcome.errorCode == "routing.cycle");
    // Sin `args` (un motor anterior) se enseña el `message` en español, aunque la interfaz esté en inglés.
    CHECK(errorTextOf(failed("routing.cycle", kCycleOutputEs, "")) == kCycleOutputEs);
}
