// WS-334 (4c, escritorio): la interfaz de escritorio compone los textos que el motor de la ronda 4ab dejó con `args` y
// causas: detalles de la carga de sesión (`LoadNotice::args`), avisos de migración de datos, `warningCauses` de la
// descripción del dispositivo y de las plantillas, `reasonCause` del historial de cortes, «la medida falló» y la
// causa `asio.initFailed` de «desconectado» (R7 de la 3b). Lógica pura, sin ventanas ni red. Los casos de función
// corren en español y NO son tests de idioma: el texto compuesto es igual al `message` del motor, y con `args`
// ausentes, ilegibles, de otro tamaño o de un código sin clave se enseña el texto del motor. La identidad
// (deduplicación por `code` + `message`, `dataShown` por código, `deviceErrorIsDisconnected` por texto) no usa el texto
// compuesto. El único test de idioma es el último (regla del proyecto, 2026-12-10). Nombres de TEST_CASE sólo ASCII.

#include "Ws060aFixtures.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/EngineNotices.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/LoadSummary.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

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

/// Avisos de carga reales de la ronda 4ab (`4ab-38-funcionamiento.log` y `4ab-35-r2-*.txt`): código, `args` y el texto
/// en español que manda el motor.
struct LoadRow
{
    const char* name;
    const char* code;
    const char* args;
    const char* message;
};

const LoadRow kLoadRows[] = {
    {"gainFader", "session.gainOutOfRange",
     R"j({"form":"above","loadedDb":{"decimals":1,"number":6.0,"sign":"always"},"maxDb":{"decimals":1,"number":6.0,"sign":"always"},"savedDb":{"decimals":1,"number":12.0,"sign":"always"},"what":{"args":{},"code":"session.part.faderLevel"},"where":{"args":{"form":"named","name":"Voz","number":1},"code":"session.label.channel"}})j",
     "Canal 1 · Voz: el nivel del fader guardado (+12,0 dB) pasa del máximo permitido (+6,0 dB); se carga en +6,0 dB."},
    {"chainOut", "session.chainOutGainRetired",
     R"j({"a":{"args":{"amountDb":{"decimals":1,"number":-3.0,"sign":"always"},"channel":"Guitarra"},"code":"session.part.channelAmount"},"b":{"args":{"amountDb":{"decimals":1,"number":2.0,"sign":"always"},"channel":"ch3"},"code":"session.part.channelAmount"},"form":"two"})j",
     "Guitarra (−3,0 dB), ch3 (+2,0 dB): la ganancia de salida de la cadena ya no existe y no se aplica. Ajusta el "
     "fader si hace falta; al guardar la sesión, este aviso desaparece."},
    {"gainCue", "session.gainOutOfRange",
     R"j({"form":"above","loadedDb":{"decimals":1,"number":6.0,"sign":"always"},"maxDb":{"decimals":1,"number":6.0,"sign":"always"},"savedDb":{"decimals":1,"number":12.0,"sign":"always"},"what":{"args":{"channel":{"args":{"form":"named","name":"Voz","number":1},"code":"session.label.channel"}},"code":"session.part.channelLevel"},"where":{"args":{"form":"named","name":"Canción","number":1},"code":"session.label.cue"}})j",
     "Cue 1 · Canción: el nivel de Canal 1 · Voz guardado (+12,0 dB) pasa del máximo permitido (+6,0 dB); se carga en "
     "+6,0 dB."},
    {"binding", "session.invalidControl",
     R"j({"binding":{"args":{"channel":1,"form":"midiChannel","kind":{"args":{"form":"cc"},"code":"session.control.midiKind"},"number":20},"code":"session.control.binding"},"form":"binding","problem":{"args":{"form":"channel"},"code":"session.control.problem"}})j",
     "Asignación MIDI CC 20 canal 1: su acción no apunta a un canal válido; se descarta."},
    {"sendTap", "session.danglingReference",
     R"j({"channel":{"args":{"form":"named","name":"Voz","number":1},"code":"session.label.channel"},"form":"sendTap","from":{"args":{"form":"plugin","plugin":{"args":{"form":"named","name":"Gate"},"code":"session.label.pluginLower"}},"code":"session.endpoint.from"},"ids":"nd1, pl1"})j",
     "Canal 1 · Voz: un envío toma la señal del plugin «Gate», que no es la entrada, un plugin ni un punto donde se "
     "juntan ramas de este canal; sale de su toma normal (nd1, pl1)."},
    {"foreignThree", "session.foreignDataKept",
     R"j({"a":{"args":{"count":1},"code":"session.foreign.controlAssignments"},"b":{"args":{"count":1},"code":"session.foreign.routingPieces"},"c":{"args":{},"code":"session.foreign.otherSettings"},"form":"threeRouting"})j",
     "Esta sesión trae cosas de otra versión de BacklineDSP (más nueva, o la Pro) que esta no usa: 1 asignación de "
     "control, 1 pieza de ruteo y otros ajustes. No se aplican, pero se guardan tal cual. Si cambias el ruteo de un "
     "canal que las tiene, las de ese canal se pierden."},
};

LoadNotice noticeOf(const LoadRow& row, bool withArgs = true)
{
    return {row.code, row.message, false, withArgs ? row.args : ""};
}

std::string lineText(const LoadNotice& notice)
{
    LoadTracker tracker;
    tracker.onNotice(1, notice);
    REQUIRE(tracker.report().lines.size() == 1);
    return tracker.report().lines.front().text;
}

// Una descripción de dispositivo con dos avisos: el primero con causa y el segundo sin forma.
const char* const kSubstitutedEs =
    "no existe la salida 'Volt' en ASIO en esta máquina: se usa la del sistema ('Realtek')";
const char* const kSubstitutedCause =
    R"({"code":"device.outputSubstituted","args":{"backend":"ASIO","device":"Volt","fallback":"Realtek"}})";

std::string descriptionJson(const json& warningCauses)
{
    json d = {{"backend", "ASIO"},
              {"inputDevice", "Volt"},
              {"outputDevice", "Volt"},
              {"warnings", json::array({kSubstitutedEs, "texto del driver"})},
              {"error", nullptr}};
    if (!warningCauses.is_null())
        d["warningCauses"] = warningCauses;
    return d.dump();
}
} // namespace

TEST_CASE("ws334l load summary: the lines compose from args and Spanish equals the engine text", "[ws334l][load]")
{
    LanguageGuard guard;
    for (const auto& row : kLoadRows)
    {
        INFO(row.name);
        CHECK(lineText(noticeOf(row)) == row.message);        // con `args`: el mismo español
        CHECK(lineText(noticeOf(row, false)) == row.message); // sin `args` (motor anterior): el texto del motor
    }
    // Cada aviso en su sitio del informe (el texto compuesto no cambia la clasificación por código).
    LoadTracker tracker;
    for (const auto& row : kLoadRows)
        tracker.onNotice(1, noticeOf(row));
    REQUIRE(tracker.report().lines.size() == std::size(kLoadRows));
    CHECK(tracker.report().lines.back().kind == DetailKind::OtherVersion); // `session.foreignDataKept` va el último
    // «Copiar» copia las líneas tal como se ven.
    const auto copied = copyText(tracker.report(), "2026-12-11 12:00");
    for (const auto& row : kLoadRows)
        CHECK(copied.find(row.message) != std::string::npos);
}

TEST_CASE("ws334l load summary: illegible args, an unknown code or a bad composition show the engine text",
          "[ws334l][load]")
{
    LanguageGuard guard;
    const auto& row = kLoadRows[0];
    for (const std::string bad : {std::string("{no es json"), std::string("[]"), std::string("\"texto\""),
                                  std::string(R"({"form":"noExiste"})"), std::string("{}")})
    {
        INFO(bad);
        auto notice = noticeOf(row);
        notice.args = bad;
        CHECK(lineText(notice) == row.message);
    }
    LoadNotice unknown{"session.codigoNuevo", "texto del motor", false, R"({"form":"x"})"};
    CHECK(lineText(unknown) == "texto del motor");
    LoadNotice error{"session.invalidType", "texto de error", true, R"({"form":"x"})"};
    CHECK(lineText(error) == "texto de error");
}

TEST_CASE("ws334l load summary: identity is code plus message, never the args or the composed text", "[ws334l][load]")
{
    LanguageGuard guard;
    const auto& row = kLoadRows[0];
    LoadTracker tracker;
    REQUIRE(tracker.onNotice(7, noticeOf(row)));
    // La reentrega al reconectar (mismo código y mismo texto) no se cuenta dos veces, lleve o no `args`.
    CHECK_FALSE(tracker.onNotice(7, noticeOf(row, false)));
    auto other = noticeOf(row);
    other.args = R"({"form":"above"})"; // otros `args`, mismo `code` y `message`
    CHECK_FALSE(tracker.onNotice(7, other));
    CHECK(tracker.report().lines.size() == 1);
    // Otro texto con el mismo código sí es otro aviso.
    auto different = noticeOf(row, false);
    different.message = "otro texto";
    CHECK(tracker.onNotice(7, different));
    CHECK(tracker.report().lines.size() == 2);
}

TEST_CASE("ws334l data notices: planDataNotice composes with args and keeps the code as identity", "[ws334l][data]")
{
    LanguageGuard guard;
    const std::string message =
        "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: a.json, b.json, c.json y 4 "
        "más. Siguen en Workstage; se reintentará al abrir BacklineDSP.";
    const std::string args = R"({"files":"a.json, b.json, c.json","form":"more","more":4})";
    EngineNoticeMemory memory;
    auto plan = planDataNotice("data.migrationPartial", message, true, memory, args);
    REQUIRE(plan.has_value());
    CHECK(plan->text == message);
    // Una vez por código, con o sin `args` y con el texto que sea.
    CHECK_FALSE(planDataNotice("data.migrationPartial", message, true, memory, args).has_value());
    CHECK_FALSE(planDataNotice("data.migrationPartial", "otro texto", true, memory).has_value());
    // Sin `args` o ilegibles: el texto del motor.
    EngineNoticeMemory other;
    CHECK(planDataNotice("data.migrationPartial", message, true, other)->text == message);
    EngineNoticeMemory third;
    CHECK(planDataNotice("data.migrationPartial", message, true, third, "{no es json")->text == message);
    // La firma anterior (sin `args`) sigue valiendo para los demás códigos.
    EngineNoticeMemory fourth;
    CHECK(planDataNotice("data.migrated", "texto", false, fourth)->text == "texto");
}

TEST_CASE("ws334l device warnings: the cause list composes in step with warnings and is dropped if it does not match",
          "[ws334l][io]")
{
    LanguageGuard guard;
    // Descripción (`audio.describeDevice`): un aviso con causa y otro sin forma (`null`).
    auto d = parseAudioDescription(descriptionJson(json::array({json::parse(kSubstitutedCause), nullptr})));
    REQUIRE(d.warnings.size() == 2);
    REQUIRE(d.warningCauses.size() == 2);
    CHECK(json::parse(d.warningCauses[0]) == json::parse(kSubstitutedCause));
    CHECK(d.warningCauses[1].empty());
    CHECK(composeStatusListItem("audio.deviceWarning", d.warningCauses, d.warnings, 0) == kSubstitutedEs); // español
    CHECK(composeStatusListItem("audio.deviceWarning", d.warningCauses, d.warnings, 1) == "texto del driver");
    CHECK(composeStatusListItem("audio.deviceWarning", d.warningCauses, d.warnings, 2).empty()); // fuera de rango
    // Sin lista (motor anterior), con otro tamaño, o que no es una lista: sin causas y el texto del motor.
    for (const auto& causes : {json(nullptr), json::array({json::parse(kSubstitutedCause)}), json("texto"),
                               json::array({json::parse(kSubstitutedCause), nullptr, nullptr})})
    {
        const auto old = parseAudioDescription(descriptionJson(causes));
        CHECK(old.warnings == d.warnings);
        CHECK(old.warningCauses.empty());
        CHECK(composeStatusListItem("audio.deviceWarning", old.warningCauses, old.warnings, 0) == kSubstitutedEs);
    }
    // Una causa que no es un objeto se descarta (queda vacía) y se enseña el texto.
    const auto weird = parseAudioDescription(descriptionJson(json::array({"texto", 5})));
    CHECK(weird.warningCauses == std::vector<std::string>{"", ""});
    CHECK(composeStatusListItem("audio.deviceWarning", weird.warningCauses, weird.warnings, 0) == kSubstitutedEs);
    // Una causa de un código sin clave: el texto.
    const std::vector<std::string> unknown{R"({"code":"causa.nueva","args":{}})", ""};
    CHECK(composeStatusListItem("audio.deviceWarning", unknown, d.warnings, 0) == kSubstitutedEs);

    // Proyección del estado (`engine.audio.device`) -> `IoState`.
    auto doc = ws060a::fixture();
    auto& audio = doc["engine"]["audio"];
    audio["state"] = "running";
    audio["device"] = json::parse(descriptionJson(json::array({json::parse(kSubstitutedCause), nullptr})));
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    const auto projected = projectRackState(mirror.project(kReferenceLimits), {});
    REQUIRE(projected.io.warnings.size() == 2);
    REQUIRE(projected.io.warningCauses.size() == 2);
    CHECK(composeStatusListItem("audio.deviceWarning", projected.io.warningCauses, projected.io.warnings, 0) ==
          kSubstitutedEs);
}

TEST_CASE("ws334l cuts history: the lost-device row composes the reason from reasonCause and Spanish is identical",
          "[ws334l][cuts]")
{
    LanguageGuard guard;
    const std::string reasonEs = "el dispositivo no admite 22050 Hz";
    const std::string cause = R"({"code":"device.rateUnsupported","args":{"rate":22050}})";
    const auto reply = [&](const json& reasonCause)
    {
        json entry = {{"seq", 1},           {"type", "deviceLost"},
                      {"backend", "ASIO"},  {"device", "Volt"},
                      {"reason", reasonEs}, {"wallTimeMs", 1000},
                      {"atMs", 1000},       {"wallTime", "2026-12-11T12:00:00.000+01:00"}};
        if (!reasonCause.is_null())
            entry["reasonCause"] = reasonCause;
        CutsLogReply out;
        REQUIRE(parseCutsLogReply(json{{"entries", json::array({entry})}, {"lastSeq", 1}}.dump(), out));
        return out;
    };
    const auto with = reply(json::parse(cause));
    const auto without = reply(nullptr);
    REQUIRE(with.entries.size() == 1);
    CHECK(json::parse(with.entries[0].reasonCause) == json::parse(cause));
    CHECK(without.entries[0].reasonCause.empty());
    const auto rowsWith = cuts::historyRows(with.entries, cuts::HistoryFilter::All, false);
    const auto rowsWithout = cuts::historyRows(without.entries, cuts::HistoryFilter::All, false);
    REQUIRE(rowsWith.size() == 1);
    REQUIRE(rowsWithout.size() == 1);
    CHECK(rowsWith[0].text == rowsWithout[0].text); // español idéntico
    CHECK(rowsWith[0].text.find(reasonEs) != std::string::npos);
    // Una causa que no es un objeto, o que no se reconoce: el texto del motor.
    for (const auto& odd : {json("texto"), json(5), json::parse(R"({"code":"causa.nueva","args":{}})")})
    {
        const auto r = reply(odd);
        CHECK(cuts::historyRows(r.entries, cuts::HistoryFilter::All, false)[0].text == rowsWithout[0].text);
    }
}

TEST_CASE("ws334l templates: the first save warning composes with its cause and Spanish keeps the engine text",
          "[ws334l][templates]")
{
    LanguageGuard guard;
    const std::string warning = "plugin.noState: Gate no entregó estado, se exporta sin él";
    const std::string cause = R"({"code":"chain.exportNoState","args":{"plugin":"Gate"}})";
    ChainTransferResult result;
    result.kind = ChainTransferResult::Kind::Export;
    const auto doc = [&](const json& causes)
    {
        json d = {{"exported", 1}, {"path", "x.RfxChain"}, {"warnings", json::array({warning, "otro"})}};
        if (!causes.is_null())
            d["warningCauses"] = causes;
        return d.dump();
    };
    REQUIRE(parseChainTransfer(doc(json::array({json::parse(cause), nullptr})), result));
    REQUIRE(result.warningCauses.size() == 2);
    CHECK(json::parse(result.warningCauses[0]) == json::parse(cause));
    CHECK(result.warningCauses[1].empty());
    CHECK(composeStatusListItem("chain.warning", result.warningCauses, result.warnings, 0) == warning);
    CHECK(composeStatusListItem("chain.warning", result.warningCauses, result.warnings, 1) == "otro");
    // Sin lista (motor anterior) o con otro tamaño: sin causas y el texto del motor (sin el prefijo quitado).
    for (const auto& causes : {json(nullptr), json::array({json::parse(cause)}), json("texto")})
    {
        ChainTransferResult old;
        old.kind = ChainTransferResult::Kind::Export;
        REQUIRE(parseChainTransfer(doc(causes), old));
        CHECK(old.warningCauses.empty());
        CHECK(composeStatusListItem("chain.warning", old.warningCauses, old.warnings, 0) == warning);
    }
    // La importación lee lo mismo.
    ChainTransferResult imported;
    imported.kind = ChainTransferResult::Kind::Import;
    const json impDoc = {
        {"imported", 1}, {"warnings", json::array({warning})}, {"warningCauses", json::array({json::parse(cause)})}};
    REQUIRE(parseChainTransfer(impDoc.dump(), imported));
    CHECK(imported.warningCauses.size() == 1);
}

TEST_CASE("ws334l loopback failed: an old engine's failed phase gets its cause and Spanish stays", "[ws334l][loopback]")
{
    LanguageGuard guard;
    auto doc = ws060a::fixture();
    doc["engine"]["audio"]["state"] = "running";
    doc["engine"]["audio"]["loopback"] = {{"phase", "failed"}, {"id", 3}};
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    const auto s = projectRackState(mirror.project(kReferenceLimits), {});
    CHECK(s.io.loopback.error == "la medida falló");
    CHECK(json::parse(s.io.loopback.errorCause) == json{{"code", "loopback.failed"}});
    CHECK(composeStatusText("audio.loopbackError", s.io.loopback.errorCause, s.io.loopback.error) == "la medida falló");
    // Un motor que sí manda el motivo no cambia.
    doc["engine"]["audio"]["loopback"] = {{"phase", "failed"}, {"id", 3}, {"error", "texto del motor"}};
    StateMirror mirror2;
    REQUIRE(mirror2.applyFull(StateFull{10, doc.dump()}));
    const auto t = projectRackState(mirror2.project(kReferenceLimits), {});
    CHECK(t.io.loopback.error == "texto del motor");
    CHECK(t.io.loopback.errorCause.empty());
}

TEST_CASE("ws334l disconnected: asio.initFailed decides by its cause, anything else by the text as before",
          "[ws334l][io]")
{
    LanguageGuard guard;
    const std::string initFailed = R"({"code":"asio.initFailed","args":{}})";
    const std::string initFailedDetail = R"({"code":"asio.initFailed","args":{"detail":"No device is connected."}})";
    // La causa decide aunque el texto no lo diga (cualquier forma).
    CHECK(deviceErrorIsDisconnected("El driver no se inicializa", initFailed));
    CHECK(deviceErrorIsDisconnected("texto cualquiera", initFailedDetail));
    // Sin causa, con otra, o ilegible: el texto, con los mismos casos de siempre.
    CHECK(deviceErrorIsDisconnected("No device is connected to the PC."));
    CHECK(deviceErrorIsDisconnected("No device is connected to the PC.", R"({"code":"asio.noDriver"})"));
    CHECK(deviceErrorIsDisconnected("la interfaz est\xC3\xA1 desconectada", "{no es json"));
    CHECK_FALSE(deviceErrorIsDisconnected("El driver no se inicializa"));
    CHECK_FALSE(deviceErrorIsDisconnected("El driver no se inicializa", R"({"code":"asio.noDriver","args":{}})"));
    CHECK_FALSE(deviceErrorIsDisconnected("El driver no se inicializa", "[]"));
    CHECK_FALSE(deviceErrorIsDisconnected("El driver no se inicializa", R"({"code":5})"));
    // El texto español de esa causa ya cuenta como «desconectado» por el texto: los casos no cambian.
    CHECK(deviceErrorIsDisconnected("el driver no se inicializa (¿interfaz desconectada?)"));
    // El resumen corto de un dispositivo sale igual con o sin causa.
    AudioDeviceInfo info;
    info.error = "el driver no se inicializa (¿interfaz desconectada?)";
    const auto withoutCause = deviceSummaryText(info);
    info.errorCause = initFailed;
    CHECK(deviceSummaryText(info) == withoutCause);
    CHECK_FALSE(withoutCause.empty());
}

TEST_CASE("ws334l composition is really used: valid args with a different engine text still give the composed Spanish",
          "[ws334l][compose]")
{
    // Los casos anteriores comparan con el `message` real, que también es el respaldo: si la composición se saltara,
    // seguirían en verde. Aquí el texto del motor es otro y el resultado tiene que salir de los `args` o de la causa.
    LanguageGuard guard;
    const std::string other = "texto del motor";
    for (const auto& row : kLoadRows)
    {
        INFO(row.name);
        LoadNotice notice{row.code, other, false, row.args};
        CHECK(lineText(notice) == row.message);
    }
    EngineNoticeMemory memory;
    const auto plan =
        planDataNotice("data.migrationPartial", other, true, memory, R"({"files":"a.json","form":"more","more":2})");
    REQUIRE(plan.has_value());
    CHECK(plan->text != other);
    CHECK(plan->text.find("a.json y 2 m\xC3\xA1s") != std::string::npos);
    const std::vector<std::string> causes{kSubstitutedCause};
    CHECK(composeStatusListItem("audio.deviceWarning", causes, {other}, 0) == kSubstitutedEs);
    CHECK(composeStatusListItem("chain.warning", {R"({"code":"chain.exportNoState","args":{"plugin":"Gate"}})"},
                                {other},
                                0) == "plugin.noState: Gate no entreg\xC3\xB3 estado, se exporta sin \xC3\xA9l");
    CHECK(composeStatusText("audio.loopbackError", R"({"code":"loopback.failed"})", other) == "la medida fall\xC3\xB3");
    CHECK(composeStatusText("audio.lastError", R"({"code":"device.rateUnsupported","args":{"rate":22050}})", other) ==
          "el dispositivo no admite 22050 Hz");
    // Historial de cortes: la fila usa la causa, no el texto del motor.
    CutEntry lost;
    lost.type = CutEntryType::DeviceLost;
    lost.device = "Volt";
    lost.reason = other;
    lost.reasonCause = R"({"code":"device.rateUnsupported","args":{"rate":22050}})";
    const auto rows = cuts::historyRows({lost}, cuts::HistoryFilter::All, false);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].text.find("22050 Hz") != std::string::npos);
    CHECK(rows[0].text.find(other) == std::string::npos);
}

TEST_CASE("ws334l text in English: the load line and the device warning compose in the interface language",
          "[ws334l][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(
        lineText(noticeOf(kLoadRows[0])) ==
        "Channel 1 \xC2\xB7 Voz: the saved fader level (+12.0 dB) is above the maximum (+6.0 dB); loaded at +6.0 dB.");
    // Sin `args` (un motor anterior) se enseña el español del motor, aunque la interfaz esté en inglés.
    CHECK(lineText(noticeOf(kLoadRows[0], false)) == kLoadRows[0].message);
    const std::vector<std::string> causes{kSubstitutedCause};
    const std::vector<std::string> warnings{kSubstitutedEs};
    CHECK(composeStatusListItem("audio.deviceWarning", causes, warnings, 0) ==
          "the output 'Volt' doesn't exist on ASIO on this computer: using the system one ('Realtek')");
}
