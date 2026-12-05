// Tests de WS-195 (parte c): `control` conserva al guardar lo que esta version no entiende (claves de `control`, `osc`,
// de cada asignacion y de su accion) y las asignaciones enteras de una version posterior (origen de otro tipo o accion
// desconocida), que no disparan ni se publican (ADR-0004, enmienda propuesta). Fixture escrita a mano: cargar ->
// guardar devuelve los mismos bytes. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/control/ControlRouter.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"
#include "engine/StateDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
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

std::string futureText()
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-c-future.backline");
}

json futureDoc()
{
    return json::parse(futureText());
}

SessionModel load(const std::string& text)
{
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    return *parsed.session;
}

int count(const SessionParseResult& result, std::string_view code, IssueSeverity severity)
{
    int n = 0;
    for (const auto& issue : result.issues)
        if (issue.code == code && issue.severity == severity)
            ++n;
    return n;
}

json saved(const SessionModel& session)
{
    return json::parse(serializeSession(session));
}
} // namespace

TEST_CASE("ws195c future control is rewritten byte for byte and as the same tree", "[ws195][ws195c][control][session]")
{
    const auto text = futureText();
    REQUIRE_FALSE(text.empty());
    const auto parsed = parseSession(text);
    REQUIRE(parsed.session.has_value());
    const auto out = serializeSession(*parsed.session);
    CHECK(out == text);
    CHECK(json::parse(out) == json::parse(text));
    CHECK(serializeSession(load(out)) == text);
}

TEST_CASE("ws195c unknown assignments are not live: not in bindings, effective bindings or the published state",
          "[ws195][ws195c][control][session]")
{
    const auto session = load(futureText());
    const auto& control = session.control;
    CHECK(control.bindings.size() == 3);
    CHECK(control.foreignBindings.size() == 2);
    for (const auto& binding : control.bindings)
        CHECK(binding.id != 7);
    for (const auto& binding : effectiveBindings(control, session.snapshots))
    {
        CHECK(binding.id != 7);
        CHECK(binding.id != 5);
    }
    CHECK(json::parse(control.unknown) == json::parse(R"({"profile":"pro-1"})"));
    CHECK(json::parse(control.oscUnknown) == json::parse(R"({"bundle":true})"));
    CHECK(json::parse(control.bindings[0].unknown) == json::parse(R"({"momentary":true})"));
    CHECK(json::parse(control.bindings[0].actionUnknown) == json::parse(R"({"fadeMs":250})"));
    CHECK(json::parse(control.bindings[1].actionUnknown) == json::parse(R"({"curve":"log"})"));
    CHECK(control.bindings[2].unknown.empty());

    StateInputs inputs{session, EditionLimits{}, "", false, false, {}, {}};
    const auto dump = buildStateDocument(inputs).dump();
    for (const char* text : {"bd7", "bd5", "osc:/cue/next", "setSolo", "momentary", "fadeMs", "curve", "pro-1",
                             "bundle", "Siguiente (OSC)", "Solo voz"})
    {
        INFO(text);
        CHECK(dump.find(text) == std::string::npos);
    }
}

TEST_CASE("ws195c unknown assignments reserve their ids", "[ws195][ws195c][control][session]")
{
    // Conocidas hasta bd3, desconocida bd7, sin nextBindingId en el archivo: el siguiente es bd8.
    auto doc = futureDoc();
    doc["control"].erase("nextBindingId");
    CHECK(load(doc.dump()).control.nextBindingId == 8);

    // Un id repetido frente a una desconocida (en los dos sentidos) es invalido: Warning y se descarta.
    auto dupKnown = futureDoc();
    dupKnown["control"]["bindings"].push_back(
        {{"id", "bd7"}, {"label", "otra"}, {"source", "pc:1:1"}, {"action", {{"kind", "panic"}}}});
    auto parsed = parseSession(dupKnown.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->control.bindings.size() == 3);
    CHECK(parsed.session->control.foreignBindings.size() == 2);
    CHECK(count(parsed, "session.invalidControl", IssueSeverity::Warning) == 1);

    auto dupForeign = futureDoc();
    dupForeign["control"]["bindings"].push_back(
        {{"id", "bd1"}, {"source", "osc:/x"}, {"action", {{"kind", "stepSnapshot"}, {"step", 1}}}});
    parsed = parseSession(dupForeign.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->control.foreignBindings.size() == 2);
    CHECK(count(parsed, "session.invalidControl", IssueSeverity::Warning) == 1);
}

TEST_CASE("ws195c unknown is kept and invalid stays invalid", "[ws195][ws195c][control][session]")
{
    const auto parsed = parseSession(futureText());
    REQUIRE(parsed.session.has_value());
    // Dos desconocidas: Info `session.foreignKept` con su puntero; ningun Warning.
    CHECK(count(parsed, "session.foreignKept", IssueSeverity::Info) == 2);
    CHECK(count(parsed, "session.invalidControl", IssueSeverity::Warning) == 0);
    std::vector<std::string> pointers;
    for (const auto& issue : parsed.issues)
        if (issue.code == "session.foreignKept")
            pointers.push_back(issue.pointer);
    CHECK(pointers == std::vector<std::string>{"/control/bindings/3", "/control/bindings/4"});

    // Lo invalido sigue como hoy: se descarta con Warning y no se conserva.
    auto doc = futureDoc();
    auto& list = doc["control"]["bindings"];
    list.push_back({{"id", "bd10"}, {"source", "pc:17:5"}, {"action", {{"kind", "panic"}}}}); // canal fuera de rango
    list.push_back(
        {{"id", "bd11"}, {"source", "pc:1:5"}, {"action", {{"kind", "setParam"}, {"param", "1"}}}}); // sin node
    list.push_back({{"id", "bd12"}, {"source", "pc:1:5"}});                                          // sin action
    list.push_back({{"source", "pc:1:5"}, {"action", {{"kind", "panic"}}}});                         // sin id
    list.push_back({{"id", "bd13"}, {"source", 5}, {"action", {{"kind", "panic"}}}}); // source no es texto
    doc["control"]["nextBindingId"] = 8;
    const auto bad = parseSession(doc.dump());
    REQUIRE(bad.session.has_value());
    CHECK(count(bad, "session.invalidControl", IssueSeverity::Warning) == 5);
    CHECK(count(bad, "session.foreignKept", IssueSeverity::Info) == 2);
    CHECK(bad.session->control.bindings.size() == 3);
    CHECK(bad.session->control.foreignBindings.size() == 2);
    CHECK(serializeSession(*bad.session) == futureText());
}

TEST_CASE("ws195c control.binding.update drops the action keys only when the action changes",
          "[ws195][ws195c][control][edit]")
{
    EditionLimits limits;
    // Con solo label o solo source se conservan.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        ControlBindingUpdate update;
        update.bindingId = 1;
        update.label = "Nuevo nombre";
        MidiSource source;
        source.kind = MidiSourceKind::ProgramChange;
        source.channel = 2;
        source.number = 9;
        update.source = source;
        REQUIRE(editor.apply(update).ok());
        const auto out = saved(session)["control"]["bindings"][0];
        CHECK(out["label"] == "Nuevo nombre");
        CHECK(out["source"] == "pc:2:9");
        CHECK(out["momentary"] == true);
        CHECK(out["action"]["fadeMs"] == 250);
    }
    // Con una accion nueva se vacian las claves de la accion, no las de la asignacion.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        ControlBindingUpdate update;
        update.bindingId = 1;
        ControlAction action;
        action.kind = ControlActionKind::StepSnapshot;
        action.step = -1;
        update.action = action;
        REQUIRE(editor.apply(update).ok());
        CHECK(session.control.bindings[0].actionUnknown.empty());
        const auto out = saved(session)["control"]["bindings"][0];
        CHECK_FALSE(out["action"].contains("fadeMs"));
        CHECK(out["action"]["kind"] == "stepSnapshot");
        CHECK(out["momentary"] == true);
    }
    // Quitar la asignacion se lleva sus claves.
    {
        auto session = load(futureText());
        SessionEditor editor{session, limits};
        REQUIRE(editor.apply(ControlBindingRemove{1}).ok());
        CHECK(saved(session).dump().find("momentary") == std::string::npos);
        CHECK(saved(session).dump().find("fadeMs") == std::string::npos);
        CHECK(saved(session)["control"]["bindings"].size() == 4); // 2 conocidas + 2 desconocidas
    }
}

TEST_CASE("ws195c removing a channel, plugin or cue leaves unknown assignments alone", "[ws195][ws195c][control][edit]")
{
    EditionLimits limits;
    auto session = load(futureText());
    SessionEditor editor{session, limits};
    REQUIRE(editor.apply(ChannelRemove{ChannelId{1}}).ok()); // se lleva su plugin pl1
    REQUIRE(editor.apply(SnapshotDelete{SnapshotId{1}}).ok());
    CHECK(session.control.foreignBindings.size() == 2);
    const auto out = saved(session)["control"]["bindings"];
    CHECK(out[out.size() - 2]["id"] == "bd7");
    CHECK(out[out.size() - 1]["id"] == "bd5");
    CHECK(out[out.size() - 1]["action"]["channel"] == "ch1"); // referencia colgante, tal cual
    CHECK(session.control.nextBindingId == 8);
}

TEST_CASE("ws195c a control with only unknown things is still written", "[ws195][ws195c][control][session]")
{
    SessionModel session = load(futureText());
    session.control = {};
    CHECK(isDefault(session.control));
    CHECK_FALSE(saved(session).contains("control"));

    session.control.unknown = R"({"profile":"pro-1"})";
    CHECK_FALSE(isDefault(session.control));
    CHECK(saved(session)["control"]["profile"] == "pro-1");

    session.control = {};
    session.control.foreignBindings.push_back(
        R"({"id":"bd4","label":"x","source":"osc:/a","action":{"kind":"stepSnapshot","step":1}})");
    CHECK_FALSE(isDefault(session.control));
    const auto out = saved(session)["control"];
    REQUIRE(out["bindings"].size() == 1);
    CHECK(out["bindings"][0]["id"] == "bd4");

    session.control = {};
    session.control.oscUnknown = R"({"bundle":true})";
    CHECK_FALSE(isDefault(session.control));
    CHECK(saved(session)["control"]["osc"]["bundle"] == true);
}

TEST_CASE("ws195c a session without unknown control is written as before", "[ws195][ws195c][control][session]")
{
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    const auto session = load(golden);
    CHECK(session.control.unknown.empty());
    CHECK(session.control.oscUnknown.empty());
    CHECK(session.control.foreignBindings.empty());
    REQUIRE_FALSE(session.control.bindings.empty());
    for (const auto& binding : session.control.bindings)
    {
        CHECK(binding.unknown.empty());
        CHECK(binding.actionUnknown.empty());
    }
    CHECK(serializeSession(session) == golden);
}

TEST_CASE("ws195c KNOWN LOSS pending part e: an unknown assignment between known ones moves to the end",
          "[ws195][ws195c][control][session][knownloss]")
{
    // PERDIDA CONOCIDA, no es el comportamiento deseado: las asignaciones desconocidas se escriben al final de
    // `bindings`, asi que una intercalada entre conocidas cambia de posicion (el arbol difiere en el orden de la lista;
    // ninguna se pierde ni cambia de id). Si se conserva la posicion, actualiza este test y quita la etiqueta.
    auto doc = futureDoc();
    auto& list = doc["control"]["bindings"];
    auto foreign = list[3];
    list.erase(list.begin() + 3);
    list.insert(list.begin(), foreign); // la desconocida bd7 pasa a ser la primera
    const auto out = saved(load(doc.dump()));
    CHECK(out["control"]["bindings"].size() == 5);
    CHECK(out["control"]["bindings"][0]["id"] == "bd1");
    CHECK(out["control"]["bindings"][3]["id"] == "bd7");
    CHECK(out != doc);
}
