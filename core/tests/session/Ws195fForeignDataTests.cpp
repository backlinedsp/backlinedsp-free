// Tests de WS-195 (parte f): el aviso unico `session.foreignDataKept` al cargar una sesion que trae cosas de una
// version posterior (texto de D1, aprobado), con sus tres categorias (asignaciones de control, piezas de
// ruteo, otros ajustes), singular y plural; ninguno si no hay nada desconocido ni en sólo lectura; el estado en vivo de
// las piezas tras guardar sin recargar; y el reordenamiento del primer guardado de un archivo no canonico. Nombres de
// TEST_CASE en ASCII.

#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
using json = nlohmann::ordered_json;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

fs::path fixtures()
{
    return fs::path(BACKLINEDSP_TEST_FIXTURES_DIR);
}

json knownDoc()
{
    return json::parse(readAll(fixtures() / "ws195-golden-known.backline"));
}

int countOf(const SessionParseResult& result, std::string_view code)
{
    int n = 0;
    for (const auto& issue : result.issues)
        if (issue.code == code)
            ++n;
    return n;
}

const SessionIssue* find(const SessionParseResult& result, std::string_view code)
{
    for (const auto& issue : result.issues)
        if (issue.code == code)
            return &issue;
    return nullptr;
}

/// La sesion con todo lo conocido (WS-195 a) con `control` asignaciones desconocidas, `routing` envios desconocidos en
/// ch1 y, con `other`, una clave desconocida en la raiz.
json docWith(int control, int routing, bool other)
{
    auto doc = knownDoc();
    for (int i = 0; i < control; ++i)
        doc["control"]["bindings"].push_back({{"id", "bd" + std::to_string(20 + i)},
                                              {"label", "futura"},
                                              {"source", "osc:/a" + std::to_string(i)},
                                              {"action", {{"kind", "stepSnapshot"}, {"step", 1}}}});
    if (control > 0)
        doc["control"]["nextBindingId"] = 40;
    for (int i = 0; i < routing; ++i)
    {
        if (!doc["channels"][0].contains("sends"))
            doc["channels"][0]["sends"] = json::array();
        doc["channels"][0]["sends"].push_back({{"id", "nd" + std::to_string(30 + i)},
                                               {"to", "out:" + std::to_string(i + 1)},
                                               {"pre", false},
                                               {"gainDb", 0.0},
                                               {"mute", false}});
    }
    if (routing > 0)
        doc["nextId"]["nd"] = 40;
    if (other)
        doc["vc"] = 1;
    return doc;
}

const std::string kStart =
    "Esta sesi\xC3\xB3n trae cosas de otra versi\xC3\xB3n de BacklineDSP (m\xC3\xA1s nueva, o la Pro) que esta "
    "no usa: ";
const std::string kEnd = ". No se aplican, pero se guardan tal cual.";
const std::string kRouting = " Si cambias el ruteo de un canal que las tiene, las de ese canal se pierden.";

EditionLimits limits;
} // namespace

TEST_CASE("ws195f the notice text for each combination of categories, singular and plural, is the approved one",
          "[ws195][ws195f][session]")
{
    struct Case
    {
        int control;
        int routing;
        bool other;
        std::string list; ///< lo que va tras «que esta no usa: »
        bool routingSentence;
    };
    const std::vector<Case> cases{
        {1, 0, false, "1 asignaci\xC3\xB3n de control", false},
        {2, 0, false, "2 asignaciones de control", false},
        {0, 1, false, "1 pieza de ruteo", true},
        {0, 3, false, "3 piezas de ruteo", true},
        {0, 0, true, "otros ajustes", false},
        {1, 1, false, "1 asignaci\xC3\xB3n de control y 1 pieza de ruteo", true},
        {2, 0, true, "2 asignaciones de control y otros ajustes", false},
        {0, 2, true, "2 piezas de ruteo y otros ajustes", true},
        {1, 1, true, "1 asignaci\xC3\xB3n de control, 1 pieza de ruteo y otros ajustes", true},
        {2, 3, true, "2 asignaciones de control, 3 piezas de ruteo y otros ajustes", true},
    };
    for (const auto& c : cases)
    {
        INFO(c.list);
        const auto parsed = parseSession(docWith(c.control, c.routing, c.other).dump());
        REQUIRE(parsed.session.has_value());
        REQUIRE(countOf(parsed, "session.foreignDataKept") == 1); // UN solo aviso por carga
        const auto* issue = find(parsed, "session.foreignDataKept");
        CHECK(issue->severity == IssueSeverity::Warning);
        CHECK(issue->pointer.empty());
        CHECK(issue->message == kStart + c.list + kEnd + (c.routingSentence ? kRouting : ""));
    }
}

TEST_CASE("ws195f the notice has the exact text of the owner's example", "[ws195][ws195f][session]")
{
    const auto parsed = parseSession(docWith(2, 3, true).dump());
    REQUIRE(parsed.session.has_value());
    CHECK(
        find(parsed, "session.foreignDataKept")->message ==
        "Esta sesi\xC3\xB3n trae cosas de otra versi\xC3\xB3n de BacklineDSP (m\xC3\xA1s nueva, o la Pro) que esta no "
        "usa: 2 "
        "asignaciones de control, 3 piezas de ruteo y otros ajustes. No se aplican, pero se guardan tal cual. Si "
        "cambias el "
        "ruteo de un canal que las tiene, las de ese canal se pierden.");
}

TEST_CASE("ws195f the full future session gives one warning with the three categories and is rewritten byte for byte",
          "[ws195][ws195f][session]")
{
    const auto text = readAll(fixtures() / "ws195-future-full.backline");
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    REQUIRE(countOf(parsed, "session.foreignDataKept") == 1);
    CHECK(find(parsed, "session.foreignDataKept")->message ==
          kStart + "2 asignaciones de control, 6 piezas de ruteo y otros ajustes" + kEnd + kRouting);
    const auto out = serializeSession(*parsed.session);
    CHECK(out == text);
    CHECK(json::parse(out) == json::parse(text));
    // Y el aviso se repite igual al volver a abrir lo que se guardó: sigue habiendo cosas desconocidas.
    CHECK(countOf(parseSession(out), "session.foreignDataKept") == 1);
}

TEST_CASE("ws195f no warning without anything unknown, whatever the fixture", "[ws195][ws195f][session]")
{
    // Las fixtures de core/tests/fixtures y core/tests/session/fixtures SIN datos desconocidos no dan el aviso; las que
    // se escribieron A PROPOSITO con datos de una version posterior (partes b a f de WS-195) si.
    const std::set<std::string> future{"ws195-b-future.backline", "ws195-c-future.backline",
                                       "ws195-d-future.backline", "ws195-d-rich.backline",
                                       "ws195-e-future.backline", "ws195-future-full.backline",
                                       "ws232-problems.backline"}; // WS-232: la sesión de problemas trae un aviso único
                                                                   // de datos ajenos
    int checked = 0;
    for (const auto& dir : {fixtures(), fixtures() / ".." / "session" / "fixtures"})
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            if (!entry.is_regular_file() || entry.path().extension() != ".backline")
                continue;
            const auto name = entry.path().filename().string();
            INFO(name);
            const auto parsed = parseSession(readAll(entry.path()));
            REQUIRE(parsed.session.has_value());
            CHECK((countOf(parsed, "session.foreignDataKept") == 1) == future.contains(name));
            CHECK(countOf(parsed, "session.foreignDataKept") <= 1);
            ++checked;
        }
    CHECK(checked >= 11);
    // Un valor desconocido de una clave de la sesion de hoy tampoco la ensucia: el golden de a, con el motor de la
    // beta.20.
    CHECK(countOf(parseSession(readAll(fixtures() / "ws195-golden-known.backline")), "session.foreignDataKept") == 0);
}

TEST_CASE("ws195f the sessions saved as evidence of earlier tasks are listed with their notice",
          "[ws195][ws195f][session]")
{
    // f-CA1: lista de los .wstage de las evidencias de tareas anteriores que dan el aviso (sale en el log con `-s`; no
    // se exige ninguna: son entradas preparadas con claves de una version posterior a propósito, o guardados de un
    // binario anterior).
    const auto root = fixtures() / ".." / ".." / ".." / "tasks" / "evidence";
    if (!fs::exists(root))
        SKIP("sin la carpeta de evidencias de tareas anteriores (no existe en este arbol)");
    int total = 0;
    int withNotice = 0;
    for (const auto& entry : fs::recursive_directory_iterator(root))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".backline")
            continue;
        ++total;
        const auto parsed = parseSession(readAll(entry.path()));
        if (parsed.session && countOf(parsed, "session.foreignDataKept") == 1)
        {
            ++withNotice;
            WARN("CON AVISO: " << fs::relative(entry.path(), root).generic_string() << " -> "
                               << find(parsed, "session.foreignDataKept")->message);
        }
        else
            WARN("sin aviso: " << fs::relative(entry.path(), root).generic_string());
        CHECK(countOf(parsed, "session.foreignDataKept") <= 1);
    }
    WARN("total " << total << " archivos .wstage; con aviso " << withNotice);
    CHECK(total >= 0);
}

TEST_CASE("ws195f a session of a newer schema opens read only without this notice", "[ws195][ws195f][session]")
{
    auto doc = json::parse(readAll(fixtures() / "ws195-future-full.backline"));
    doc["schemaVersion"] = 2;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.readOnly);
    CHECK(countOf(parsed, "session.newerSchema") == 1);
    CHECK(countOf(parsed, "session.foreignDataKept") == 0);
}

TEST_CASE("ws195f one unknown key is enough for the notice and none gives no notice", "[ws195][ws195f][session]")
{
    // Quitar el aviso quitando lo desconocido: una sesion que sólo difiere en una clave desconocida da el aviso y la
    // otra no.
    auto with = knownDoc();
    with["audio"]["futureKey"] = 1;
    CHECK(countOf(parseSession(with.dump()), "session.foreignDataKept") == 1);
    CHECK(countOf(parseSession(knownDoc().dump()), "session.foreignDataKept") == 0);
}

TEST_CASE("ws195f the live status after saving without reloading, and a second save writes the same bytes",
          "[ws195][ws195f][session][edit]")
{
    const auto text = readAll(fixtures() / "ws195-e-future.backline");
    auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    auto& session = *parsed.session;
    SessionEditor editor{session, limits};
    SendAdd add;
    add.channelId = ChannelId{2};
    add.toBus = ChannelId{4};
    REQUIRE(editor.apply(add).ok());
    // Antes de guardar: se perderán (huella cambiada).
    auto status = foreignRoutingStatus(session.channels[1]);
    CHECK((status.sends == 1 && status.nodes == 1 && status.routing == 3 && status.dropped));
    // Tras guardar SIN recargar el modelo vivo conserva el dato (las piezas siguen en memoria, marcadas como
    // descartadas)...
    const auto first = serializeSession(session);
    status = foreignRoutingStatus(session.channels[1]);
    CHECK((status.sends == 1 && status.nodes == 1 && status.routing == 3 && status.dropped));
    // ...y un segundo guardado escribe los MISMOS bytes: las piezas descartadas no vuelven a escribirse.
    CHECK(serializeSession(session) == first);
    CHECK(first.find("split") == std::string::npos);
    CHECK(first.find("out:3") == std::string::npos);
    // Al recargar lo guardado, ya no estan.
    const auto reloaded = parseSession(first);
    REQUIRE(reloaded.session.has_value());
    status = foreignRoutingStatus(reloaded.session->channels[1]);
    CHECK((status.sends == 0 && status.nodes == 0 && status.routing == 0 && !status.dropped));
    // La sesion recargada ya sólo trae lo de ch1 (nd12): el aviso dice 1 pieza y nada más.
    REQUIRE(countOf(reloaded, "session.foreignDataKept") == 1);
    CHECK(find(reloaded, "session.foreignDataKept")->message == kStart + "1 pieza de ruteo" + kEnd + kRouting);
}

TEST_CASE("ws195f KNOWN LIMIT the first save of a file that is not canonical reorders what it keeps, once",
          "[ws195][ws195f][session][knownloss]")
{
    // LIMITE CONOCIDO, no un error: el motor escribe SIEMPRE lo desconocido al final de su objeto o de su lista (y los
    // niveles de cue desconocidos tras los conocidos). Un archivo de una version posterior que lo traiga en otro orden
    // cambia de orden en el primer guardado (el contenido es el mismo); a partir de ahi es estable. Evitarlo exige
    // guardar la posicion de cada pieza (campos nuevos en las cabeceras del modelo): no es barato. Si se guarda la
    // posicion, actualiza este test.
    auto doc = json::parse(readAll(fixtures() / "ws195-e-future.backline"));
    auto& sends = doc["channels"][1]["sends"];
    std::rotate(sends.begin(), sends.begin() + 2, sends.end()); // el envio desconocido nd11 pasa a ir el primero
    auto& levels = doc["snapshots"][0]["sends"];
    levels = json::object({{"nd11", levels["nd11"]}, {"nd7", levels["nd7"]}, {"nd8", levels["nd8"]}});
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    const auto first = serializeSession(*parsed.session);
    const auto out = json::parse(first);
    // Lo conocido conserva su orden; lo desconocido va al final; el contenido es el mismo.
    CHECK(out["channels"][1]["sends"][0]["id"] == "nd7");
    CHECK(out["channels"][1]["sends"][2]["id"] == "nd11");
    CHECK(out["snapshots"][0]["sends"].items().begin().key() == "nd7");
    CHECK(out != doc); // el orden cambia (las listas y los objetos con orden se comparan en orden)
    CHECK(nlohmann::json::parse(first)["snapshots"][0]["sends"] ==
          nlohmann::json::parse(doc.dump())["snapshots"][0]["sends"]);
    // A partir de ahi, estable.
    CHECK(serializeSession(*parseSession(first).session) == first);
}
