// Tests de WS-230 (b): el formato de sesión pasa a `backlinedsp.session` (extensión `.backline`) y las sesiones
// antiguas
// (`workstage.session`, `.wstage`) sólo se IMPORTAN: se abren, «Guardar» escribe un `.backline` nuevo y el original no
// se toca. Los fixtures de importación están tal cual en core/tests/fixtures/legacy (nadie los modifica). Todo se
// prueba sobre copias en carpetas dentro de `build/`. Motor real en un hilo, cliente por WebSocket. Nombres de
// TEST_CASE en ASCII.

#include "../protocol/Ws025Support.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
std::string readBytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void writeBytes(const fs::path& file, const std::string& bytes)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
}

/// Carpeta propia del test, dentro de `build/`; se borra al salir.
struct Scratch
{
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_DIR) /
               ("s" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
    }
    ~Scratch()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    fs::path path;
};

fs::path fixtures()
{
    return fs::path(BACKLINEDSP_TEST_FIXTURES_DIR);
}

std::string legacyFixture(const char* name)
{
    return readBytes(fixtures() / "legacy" / name);
}

/// Motor real con carpeta de datos propia (la de `dataDir`) + cliente.
struct Eng
{
    Eng(const fs::path& sessionFile, bool recover = false)
    {
        inbox = std::make_shared<MidiInbox>(256);
        EngineOptions options;
        options.product = "Workstage Test";
        options.appVersion = "0.0.1";
        if (!recover)
            options.sessionFile = sessionFile;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = recover;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<testing::PumpThread>([this] { engine->pump(); });
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        REQUIRE(client.connect(clientOptions));
    }
    ~Eng()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, nullptr);
        REQUIRE(result.has_value());
        return *result;
    }

    /// `state.session` del documento de estado actual.
    json sessionState()
    {
        std::vector<ServerMessage> seen;
        const auto id = client.sendCommand(StateGet{});
        REQUIRE(client.waitForResult(id, &seen).has_value());
        for (const auto& message : seen)
            if (const auto* full = std::get_if<StateFull>(&message))
                return json::parse(full->state).at("session");
        FAIL("state.get no devolvio state.full");
        return {};
    }

    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<backlinedsp::Engine> engine;
    EngineStartResult started;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
};

json withoutVolatileKeys(json doc)
{
    doc.erase("format");
    doc.erase("savedWith");
    return doc;
}
} // namespace

TEST_CASE("ws230b session: the format, the extension and the old ones", "[ws230b][session]")
{
    CHECK(kSessionFormat == "backlinedsp.session");
    CHECK(kLegacySessionFormat == "workstage.session");
    CHECK(kSessionExtension == ".backline");
    CHECK(kLegacySessionExtension == ".wstage");
    CHECK(isReadableSessionFormat("backlinedsp.session"));
    CHECK(isReadableSessionFormat("workstage.session"));
    CHECK_FALSE(isReadableSessionFormat("otra.cosa"));

    SessionModel session;
    session.id = "ws230b";
    session.name = "formato";
    const auto text = serializeSession(session);
    CHECK(text.starts_with("{\n  \"format\": \"backlinedsp.session\",\n  \"schemaVersion\": 1,"));
    CHECK(text.find("workstage") == std::string::npos);
}

TEST_CASE("ws230b session: an old format file is read as an import, a foreign one is refused", "[ws230b][session]")
{
    const auto legacy = parseSession(legacyFixture("session-v1-example.wstage"));
    REQUIRE(legacy.session.has_value());
    CHECK(legacy.importedLegacyFormat);

    const auto current = parseSession(readBytes(fixtures() / "session-v1-example.backline"));
    REQUIRE(current.session.has_value());
    CHECK_FALSE(current.importedLegacyFormat);

    const auto foreign = parseSession(R"({"format": "otra.cosa", "schemaVersion": 1})");
    CHECK_FALSE(foreign.session.has_value());
    REQUIRE_FALSE(foreign.issues.empty());
    CHECK(foreign.issues.front().code == "session.notASession");
}

TEST_CASE("ws230b session: every old fixture converts to exactly the content of its new fixture", "[ws230b][session]")
{
    for (const char* name : {"session-v1-example", "ws195-golden-known", "ws195-future-full"})
    {
        INFO(name);
        const auto old = parseSession(legacyFixture((std::string(name) + ".wstage").c_str()));
        REQUIRE(old.session.has_value());
        auto model = *old.session;
        // WS-285: la sesión de ejemplo nueva (la que lleva incrustada `--rack-demo`) dice «BacklineDSP Free» en
        // `savedWith`; el antiguo conserva «Workstage Free» a propósito (los de `legacy/` no se tocan)
        if (std::string(name) == "session-v1-example")
            model.savedWith.app = "BacklineDSP Free";
        const auto converted = serializeSession(model);
        // el fixture nuevo es el antiguo con sólo la clave `format` cambiada (y, en el de ejemplo, `savedWith.app`):
        // los dos dan el mismo modelo, y el archivo que se escribe al convertir es el que escribe el formato nuevo
        const auto fresh = parseSession(readBytes(fixtures() / (std::string(name) + ".backline")));
        REQUIRE(fresh.session.has_value());
        CHECK(converted == serializeSession(*fresh.session));
        CHECK(converted.starts_with("{\n  \"format\": \"backlinedsp.session\""));
    }
}

TEST_CASE("ws230b session: opening an old session offers the .backline name and leaves the original alone",
          "[ws230b][session]")
{
    Scratch scratch;
    const auto original = scratch.path / "bar.wstage";
    writeBytes(original, legacyFixture("session-v1-example.wstage"));
    const auto before = readBytes(original);

    testing::DataDirGuard data;
    Eng e(original);
    auto state = e.sessionState();
    CHECK(state.at("path") == (scratch.path / "bar.backline").generic_string());
    REQUIRE(state.at("importedFrom").is_object());
    CHECK(state.at("importedFrom").at("path") == original.generic_string());
    CHECK(state.at("importedFrom").at("format") == "workstage.session");

    REQUIRE(e.call(SessionSave{}).ok); // «Guardar»: no sobrescribe el .wstage
    CHECK(readBytes(original) == before);
    const auto saved = readBytes(scratch.path / "bar.backline");
    CHECK(saved.starts_with("{\n  \"format\": \"backlinedsp.session\""));
    const auto parsed = parseSession(saved);
    REQUIRE(parsed.session.has_value());
    CHECK_FALSE(parsed.importedLegacyFormat);
    CHECK(parsed.session->name == "Bar La Ruta - viernes");

    state = e.sessionState();
    CHECK(state.at("path") == (scratch.path / "bar.backline").generic_string());
    CHECK(state.at("importedFrom").is_null()); // ya no hay nada que avisar: existe el archivo nuevo
    CHECK_FALSE(fs::exists(scratch.path / "bar.wstage.bak"));
}

TEST_CASE("ws230b session: session.load of an old file imports it too and a name taken gets (importada)",
          "[ws230b][session]")
{
    Scratch scratch;
    const auto original = scratch.path / "show.wstage";
    writeBytes(original, legacyFixture("ws195-future-full.wstage"));
    const auto before = readBytes(original);
    writeBytes(scratch.path / "show.backline", "ya hay otro archivo con ese nombre"); // no se pisa
    const auto taken = readBytes(scratch.path / "show.backline");

    testing::TestEngine e(testing::routingSession());
    SessionLoad load;
    load.path = original.generic_string();
    REQUIRE(e.call(load).ok);
    const auto state = e.state().at("session");
    CHECK(state.at("path") == (scratch.path / "show (importada).backline").generic_string());
    CHECK(state.at("importedFrom").at("path") == original.generic_string());

    REQUIRE(e.call(SessionSave{}).ok);
    CHECK(readBytes(original) == before);
    CHECK(readBytes(scratch.path / "show.backline") == taken);
    // las claves desconocidas (otra versión) viajan al archivo nuevo
    const auto saved = json::parse(readBytes(scratch.path / "show (importada).backline"));
    const auto expected = json::parse(readBytes(fixtures() / "ws195-future-full.backline"));
    CHECK(withoutVolatileKeys(saved) == withoutVolatileKeys(expected));

    // y una sesión nueva no arrastra la importación
    REQUIRE(e.call(SessionNew{}).ok);
    CHECK(e.state().at("session").at("importedFrom").is_null());
}

TEST_CASE("ws230b session: closing an imported session with save writes the .backline, never the old file",
          "[ws230b][session]")
{
    Scratch scratch;
    const auto original = scratch.path / "cierre.wstage";
    writeBytes(original, legacyFixture("ws195-golden-known.wstage"));
    const auto before = readBytes(original);
    testing::DataDirGuard data;
    {
        Eng e(original);
        EngineShutdown shutdown;
        shutdown.save = true;
        REQUIRE(e.call(shutdown).ok);
    }
    CHECK(readBytes(original) == before);
    REQUIRE(fs::is_regular_file(scratch.path / "cierre.backline"));
    CHECK(parseSession(readBytes(scratch.path / "cierre.backline")).session.has_value());
}

TEST_CASE("ws230b session: a save never overwrites a newer-schema session in the old format", "[ws230b][session]")
{
    Scratch scratch;
    auto doc = json::parse(legacyFixture("ws195-golden-known.wstage"));
    doc["schemaVersion"] = 2;
    const auto future = scratch.path / "futura.wstage";
    writeBytes(future, doc.dump(2) + "\n");
    const auto before = readBytes(future);

    testing::TestEngine e(testing::routingSession());
    SessionSave save;
    save.path = future.generic_string();
    CHECK_FALSE(e.call(save).ok);
    CHECK(readBytes(future) == before);
}

TEST_CASE("ws230b session: an autosave of the old version (.wstage) is recovered and then not offered again",
          "[ws230b][session]")
{
    Scratch scratch;
    testing::DataDirGuard data;
    const auto golden = legacyFixture("ws195-golden-known.wstage");
    const auto id = json::parse(golden)["id"].get<std::string>();
    const auto autosaves = userDataDirectory() / "Autosave";
    writeBytes(autosaves / (id + ".wstage"), golden); // como lo dejó la beta anterior, migrado con la carpeta de datos
    const auto original = scratch.path / "bar.wstage";
    writeBytes(original, golden);
    fs::last_write_time(original,
                        fs::file_time_type::clock::now() - std::chrono::hours(1)); // más viejo que el autosave
    writeBytes(autosaves / (id + ".meta.json"),
               json{{"original", original.generic_string()}, {"originalSavedUnixMs", 0}}.dump());
    {
        Eng e(original, true);
        const auto state = e.sessionState();
        CHECK(state.at("id") == id);
        CHECK(state.at("dirty") == true); // lo recuperado no está guardado
        CHECK(state.at("path") == (scratch.path / "bar.backline").generic_string());
        // Guardar lo recuperado crea el .backline, descarta el autoguardado antiguo y no toca el original
        REQUIRE(e.call(SessionSave{}).ok);
        EngineShutdown shutdown;
        shutdown.save = false;
        REQUIRE(e.call(shutdown).ok);
    }
    CHECK_FALSE(fs::exists(autosaves / (id + ".wstage"))); // ya no se ofrece en el siguiente arranque
    CHECK_FALSE(fs::exists(autosaves / (id + ".backline")));
    CHECK(fs::is_regular_file(scratch.path / "bar.backline"));
    CHECK(readBytes(original) == golden);
}

TEST_CASE("ws230b session: the old read-only mark x-workstage-readOnly in an autosave still counts",
          "[ws230b][session]")
{
    Scratch scratch;
    testing::DataDirGuard data;
    auto future = json::parse(legacyFixture("ws195-golden-known.wstage"));
    future["schemaVersion"] = 2;
    future["futureKey"] = {{"x", 1}};
    const auto file = scratch.path / "nueva.wstage";
    writeBytes(file, future.dump(2) + "\n");
    const auto bytes = readBytes(file);
    const auto id = future["id"].get<std::string>();
    const auto autosaves = userDataDirectory() / "Autosave";
    auto autosave = json::parse(legacyFixture("ws195-golden-known.wstage"));
    autosave["name"] = "autoguardado";
    autosave["x-workstage-readOnly"] = {{"schemaVersion", 2}, {"original", file.generic_string()}}; // la clave antigua
    writeBytes(autosaves / (id + ".wstage"), autosave.dump(2));
    writeBytes(autosaves / (id + ".meta.json"),
               json{{"original", file.generic_string()}, {"originalSavedUnixMs", 0}}.dump());
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(1));

    Eng e(file, true);
    const auto state = e.sessionState();
    CHECK(state.at("readOnly") == true);
    CHECK_FALSE(e.call(SessionSave{}).ok); // sigue sin poder guardarse sobre el original
    CHECK(readBytes(file) == bytes);
    EngineShutdown shutdown;
    shutdown.save = false;
    REQUIRE(e.call(shutdown).ok);
}
