// Tests de WS-249 (a): sesiones, motor y protocolo. Nombre de la sesion = nombre del archivo, sesiones recientes (en un
// archivo de la carpeta de datos), arranque con la ultima sesion, `--session` ilegible que no impide arrancar,
// recuperacion de un autoguardado y `session.revert`, y el error de solo lectura con codigo propio. Motor real en
// proceso (sin audio, sin dispositivos, nunca el puerto 9470) y una carpeta de datos DENTRO de build/tmp-ws-249a:
// ningun test lee ni escribe la carpeta de datos real del usuario. Nombres de TEST_CASE en ASCII.

#include "../protocol/Ws025Support.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/Autosave.h"
#include "backlinedsp/session/RecentSessions.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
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

/// Carpeta propia del test DENTRO de build/tmp-ws-249a, con `data/` como carpeta de datos del motor. Fija
/// BACKLINEDSP_DATA_DIR mientras viva y la restaura. Sólo borra lo que ella misma creó.
struct Scratch
{
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_249A) /
               ("s" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path / "data");
        previous = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", (path / "data").string());
    }
    ~Scratch()
    {
        if (previous.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous);
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;

    fs::path data() const
    {
        return path / "data";
    }
    fs::path file(const std::string& name) const
    {
        return path / name;
    }
    std::string previous;
    fs::path path;
};

/// Una sesion minima guardada en `file` (canonica: la escribe serializeSession).
void makeSession(const fs::path& file, const std::string& id, const std::string& name, int channels = 1)
{
    SessionModel session;
    session.id = id;
    session.name = name;
    for (int i = 1; i <= channels; ++i)
    {
        ChannelModel ch;
        ch.id = ChannelId{static_cast<std::uint32_t>(i)};
        ch.name = "Canal " + std::to_string(i);
        ch.color = "#E0A030";
        ch.in = {i};
        ch.out = {i};
        session.channels.push_back(ch);
    }
    session.nextId = {static_cast<std::uint32_t>(channels + 1), 1, 1, 1};
    fs::create_directories(file.parent_path());
    REQUIRE(saveSessionFile(file, session, false).ok);
}

/// Motor real con la carpeta de datos de `Scratch` + un cliente. `tweak` ajusta las opciones.
struct Eng
{
    explicit Eng(const std::function<void(EngineOptions&)>& tweak = {})
    {
        inbox = std::make_shared<MidiInbox>(64);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.recoverAutosave = false;
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        options.remoteUiDirectory = fs::path{};
        if (tweak)
            tweak(options);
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
    Eng(const Eng&) = delete;
    Eng& operator=(const Eng&) = delete;

    Result call(const Command& command)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, nullptr);
        REQUIRE(result.has_value());
        return *result;
    }

    /// `state.session` del documento de estado actual.
    json session()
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

    /// Rutas de `session.recent`, la mas reciente primero.
    std::vector<std::string> recentPaths()
    {
        std::vector<std::string> paths;
        const auto doc = session(); // una copia: `session()` devuelve un temporal
        for (const auto& entry : doc.at("recent"))
            paths.push_back(entry.at("path").get<std::string>());
        return paths;
    }

    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<Engine> engine;
    EngineStartResult started;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
};

/// Avisos que recibe un cliente nuevo en `window`.
std::vector<Notice> noticesFor(const Eng& e, std::chrono::milliseconds window = 1200ms)
{
    EngineClient late;
    EngineClient::Options options;
    options.port = e.started.port;
    options.token = readDiscoveryFile()->token;
    REQUIRE(late.connect(options));
    std::vector<Notice> found;
    const auto deadline = std::chrono::steady_clock::now() + window;
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = late.receive(100ms))
            if (const auto* notice = std::get_if<Notice>(&*message))
                found.push_back(*notice);
    late.close();
    return found;
}

std::string pathText(const fs::path& path)
{
    return RecentSessions::toUtf8(path);
}

SessionSave saveTo(const fs::path& path)
{
    SessionSave save;
    save.path = pathText(path);
    return save;
}

SessionLoad loadFrom(const fs::path& path)
{
    return SessionLoad{pathText(path)};
}

std::string errorCode(const Result& result)
{
    return result.error ? std::string(toString(result.error->code)) : std::string{};
}
} // namespace

// --- la lista de recientes (sin motor) ----------------------------------------------------------------------------

TEST_CASE("ws249a recent list: newest first, a repeated path moves up, capped at 8 and persisted", "[ws249a][recent]")
{
    Scratch scratch;
    const auto listFile = scratch.data() / "recent-sessions.json";
    RecentSessions list(listFile);
    list.load();
    CHECK(list.paths().empty());

    for (int i = 1; i <= 10; ++i)
        REQUIRE(list.add(scratch.file("s" + std::to_string(i) + ".backline")));
    REQUIRE(list.paths().size() == RecentSessions::kMaxEntries);
    CHECK(list.paths().front() == pathText(scratch.file("s10.backline")));
    CHECK(list.paths().back() == pathText(scratch.file("s3.backline"))); // s1 y s2 salieron

    // una repetida sube al principio sin duplicarse; la comparacion es de rutas (`..` y `.` no cuentan)
    REQUIRE(list.add(scratch.path / "x" / ".." / "s5.backline"));
    REQUIRE(list.paths().size() == 8);
    CHECK(RecentSessions::samePath(RecentSessions::fromUtf8(list.paths().front()), scratch.file("s5.backline")));
    CHECK(std::count(list.paths().begin(), list.paths().end(), list.paths().front()) == 1);

    // persistencia: otra instancia lee lo mismo
    RecentSessions again(listFile);
    again.load();
    CHECK(again.paths() == list.paths());

    CHECK(list.remove(scratch.file("s9.backline")));
    CHECK_FALSE(list.remove(scratch.file("s9.backline"))); // ya no estaba
    CHECK(list.paths().size() == 7);
    CHECK(list.clear());
    RecentSessions cleared(listFile);
    cleared.load();
    CHECK(cleared.paths().empty());
}

TEST_CASE("ws249a recent list: a missing, damaged or foreign file is an empty list", "[ws249a][recent]")
{
    Scratch scratch;
    const auto listFile = scratch.data() / "recent-sessions.json";
    for (const char* content : {"", "{no es json", "[1,2,3]", "{\"paths\": 7}", "{\"paths\": [3, \"\", null]}"})
    {
        writeBytes(listFile, content);
        RecentSessions list(listFile);
        list.load();
        CHECK(list.paths().empty());
    }
}

TEST_CASE("ws249a recent list: a damaged file is set aside as .corrupto instead of being overwritten",
          "[ws249a][recent]")
{
    Scratch scratch;
    const auto listFile = scratch.data() / "recent-sessions.json";
    const auto aside = scratch.data() / "recent-sessions.json.corrupto";

    writeBytes(listFile, "{no es json");
    {
        RecentSessions list(listFile);
        list.load();
        CHECK(list.paths().empty());
        CHECK_FALSE(fs::exists(listFile)); // apartado, no sobrescrito
        REQUIRE(fs::exists(aside));
        CHECK(readBytes(aside) == "{no es json");
        REQUIRE(list.add(scratch.file("a.backline"))); // el guardado siguiente crea la lista nueva
        CHECK(readBytes(aside) == "{no es json");      // y la copia sigue ahi
    }

    // un segundo (y un tercer) archivo danado NO pisa la copia anterior: lleva sufijo numerado
    const auto aside2 = scratch.data() / "recent-sessions.json.corrupto.2";
    const auto aside3 = scratch.data() / "recent-sessions.json.corrupto.3";
    writeBytes(listFile, "[1,2,3]");
    {
        RecentSessions list(listFile);
        list.load();
        CHECK(readBytes(aside) == "{no es json");
        REQUIRE(fs::exists(aside2));
        CHECK(readBytes(aside2) == "[1,2,3]");
        CHECK_FALSE(fs::exists(aside3));
    }
    writeBytes(listFile, "{\"paths\": 7}");
    {
        RecentSessions list(listFile);
        list.load();
        CHECK(readBytes(aside) == "{no es json");
        CHECK(readBytes(aside2) == "[1,2,3]");
        REQUIRE(fs::exists(aside3));
        CHECK(readBytes(aside3) == "{\"paths\": 7}");
    }

    writeBytes(listFile, "  \n"); // vacio o en blanco: nada que salvar
    fs::remove(aside);
    {
        RecentSessions list(listFile);
        list.load();
        CHECK_FALSE(fs::exists(aside));
    }

    // un archivo sano no se aparta
    {
        RecentSessions list(listFile);
        REQUIRE(list.add(scratch.file("b.backline")));
        RecentSessions again(listFile);
        again.load();
        CHECK(again.paths().size() == 1);
        CHECK_FALSE(fs::exists(aside));
    }
}

TEST_CASE("ws249a recent list: each path keeps the UTC time it was last used and a repeated one renews it",
          "[ws249a][recent][usedat]")
{
    using namespace std::chrono;
    Scratch scratch;
    const auto listFile = scratch.data() / "recent-sessions.json";
    // 2026-11-24T10:00:00Z = 1795514400 s desde 1970; el reloj lo mueve el test
    auto now = system_clock::time_point(seconds(1795514400));
    RecentSessions list(listFile, [&now] { return now; });
    list.load();

    CHECK(RecentSessions::toIsoUtc(system_clock::time_point(seconds(0))) == "1970-01-01T00:00:00Z");
    CHECK(RecentSessions::toIsoUtc(system_clock::time_point(seconds(951782400 + 86399))) == "2000-02-29T23:59:59Z");
    CHECK(RecentSessions::toIsoUtc(now) == "2026-11-24T10:00:00Z");

    REQUIRE(list.add(scratch.file("a.backline")));
    now += hours(48);
    REQUIRE(list.add(scratch.file("b.backline")));
    REQUIRE(list.usedAt().size() == 2);
    CHECK(list.usedAt()[0] == "2026-11-26T10:00:00Z"); // b, la mas reciente
    CHECK(list.usedAt()[1] == "2026-11-24T10:00:00Z");

    // ida y vuelta por el archivo
    RecentSessions again(listFile);
    again.load();
    CHECK(again.paths() == list.paths());
    CHECK(again.usedAt() == list.usedAt());

    // abrir otra vez `a` la sube y renueva su fecha (b queda con la suya)
    now += minutes(5) + seconds(7);
    REQUIRE(list.add(scratch.file("a.backline")));
    REQUIRE(list.paths().size() == 2);
    CHECK(RecentSessions::samePath(RecentSessions::fromUtf8(list.paths()[0]), scratch.file("a.backline")));
    CHECK(list.usedAt()[0] == "2026-11-26T10:05:07Z");
    CHECK(list.usedAt()[1] == "2026-11-26T10:00:00Z");

    // quitar una quita tambien su fecha; vaciar deja todo vacio
    REQUIRE(list.remove(scratch.file("b.backline")));
    CHECK(list.usedAt().size() == list.paths().size());
    REQUIRE(list.clear());
    CHECK(list.usedAt().empty());
}

TEST_CASE("ws249a recent list: an old file without dates still loads and its entries have no date",
          "[ws249a][recent][usedat]")
{
    Scratch scratch;
    const auto listFile = scratch.data() / "recent-sessions.json";
    const auto one = scratch.file("vieja.backline");
    const auto two = scratch.file("con-fecha.backline");
    const json old = {
        {"format", "backlinedsp.recentSessions"},
        {"version", 1},
        {"paths", json::array({pathText(one), json{{"path", pathText(two)}, {"usedAt", "2026-11-01T08:30:00Z"}}})}};
    writeBytes(listFile, old.dump(2));

    RecentSessions list(listFile);
    list.load();
    REQUIRE(list.paths().size() == 2);
    REQUIRE(list.usedAt().size() == 2);
    CHECK(list.usedAt()[0].empty()); // sin fecha: no se inventa
    CHECK(list.usedAt()[1] == "2026-11-01T08:30:00Z");
    CHECK_FALSE(fs::exists(scratch.data() / "recent-sessions.json.corrupto"));

    // al guardar otra, las sin fecha se conservan sin fecha (el campo no se escribe)
    REQUIRE(list.add(scratch.file("nueva.backline")));
    const auto written = json::parse(readBytes(listFile));
    REQUIRE(written.at("paths").size() == 3);
    CHECK(written.at("paths")[0].contains("usedAt"));
    CHECK_FALSE(written.at("paths")[1].contains("usedAt"));
    CHECK(written.at("paths")[2].at("usedAt") == "2026-11-01T08:30:00Z");
}

TEST_CASE("ws249a recent: state.session.recent publishes usedAt and an entry from an old file has no such field",
          "[ws249a][recent][usedat]")
{
    Scratch scratch;
    const auto old = scratch.file("Vieja.backline");
    makeSession(old, "ws249a-usedat-old", "Vieja");
    const json file = {
        {"format", "backlinedsp.recentSessions"}, {"version", 1}, {"paths", json::array({pathText(old)})}};
    writeBytes(scratch.data() / "recent-sessions.json", file.dump(2));

    const auto before = std::chrono::system_clock::now();
    Eng e([](EngineOptions& o) { o.reopenLastSession = false; });
    {
        const auto session = e.session();
        REQUIRE(session.at("recent").size() == 1);
        CHECK_FALSE(session.at("recent")[0].contains("usedAt")); // sin fecha: ausente
    }
    const auto fresh = scratch.file("Nueva.backline");
    REQUIRE(e.call(saveTo(fresh)).ok);
    const auto session = e.session();
    REQUIRE(session.at("recent").size() == 2);
    REQUIRE(session.at("recent")[0].contains("usedAt"));
    const auto stamp = session.at("recent")[0].at("usedAt").get<std::string>();
    CHECK(stamp.size() == 20);
    CHECK(stamp.back() == 'Z');
    CHECK(stamp >= RecentSessions::toIsoUtc(before)); // ISO UTC se ordena como texto
    CHECK_FALSE(session.at("recent")[1].contains("usedAt"));

    // y persiste en el archivo
    RecentSessions onDisk(scratch.data() / "recent-sessions.json");
    onDisk.load();
    REQUIRE(onDisk.usedAt().size() == 2);
    CHECK(onDisk.usedAt()[0] == stamp);
}

// --- nombre de la sesion ------------------------------------------------------------------------------------------

TEST_CASE("ws249a name: the session is called like its file and changes when saved with another path",
          "[ws249a][session][name]")
{
    Scratch scratch;
    Eng e;
    auto session = e.session();
    CHECK(session.at("name") == "Sin t\xC3\xADtulo");
    CHECK(session.at("path").is_null());
    CHECK(session.at("recovered").is_null());
    CHECK(session.at("recent").empty());

    const auto gira = scratch.file("Gira Norte.backline");
    REQUIRE(e.call(saveTo(gira)).ok);
    session = e.session();
    CHECK(session.at("name") == "Gira Norte");
    CHECK(session.at("path") == gira.generic_string());
    CHECK(parseSession(readBytes(gira)).session->name == "Gira Norte"); // el archivo lleva el mismo nombre

    const auto otro = scratch.file("Otro nombre.backline");
    REQUIRE(e.call(saveTo(otro)).ok);
    CHECK(e.session().at("name") == "Otro nombre");

    REQUIRE(e.call(SessionNew{}).ok);
    session = e.session();
    CHECK(session.at("name") == "Sin t\xC3\xADtulo");
    CHECK(session.at("path").is_null());

    REQUIRE(e.call(loadFrom(gira)).ok);
    CHECK(e.session().at("name") == "Gira Norte");
}

TEST_CASE("ws249a name: an existing session opens as always and is rewritten byte for byte when nothing changed",
          "[ws249a][session][name]")
{
    Scratch scratch;
    Eng e;
    const auto file = scratch.file("Directo.backline");
    REQUIRE(e.call(saveTo(file)).ok); // lo escribe este motor: mismo product y version
    const auto before = readBytes(file);
    REQUIRE(e.call(SessionNew{}).ok);
    REQUIRE(e.call(loadFrom(file)).ok);
    CHECK(e.session().at("dirty") == false);
    REQUIRE(e.call(SessionSave{}).ok); // sin ruta: guarda donde estaba, sin cambiar nada
    CHECK(readBytes(file) == before);

    // un archivo cuyo nombre interno difiere del del archivo: el nombre publicado es el del archivo y el archivo no
    // cambia al abrirlo
    const auto other = scratch.file("Nombre del archivo.backline");
    makeSession(other, "ws249a-name", "Nombre interno viejo");
    const auto otherBytes = readBytes(other);
    REQUIRE(e.call(loadFrom(other)).ok);
    CHECK(e.session().at("name") == "Nombre del archivo");
    CHECK(readBytes(other) == otherBytes);
}

// --- recientes en el motor ----------------------------------------------------------------------------------------

TEST_CASE("ws249a recent: opened and saved paths, repeated ones move up, missing ones are flagged and can be removed",
          "[ws249a][session][recent]")
{
    Scratch scratch;
    Eng e;
    const auto a = scratch.file("a.backline");
    const auto b = scratch.file("b.backline");
    const auto c = scratch.file("c.backline");
    REQUIRE(e.call(saveTo(a)).ok);
    REQUIRE(e.call(saveTo(b)).ok);
    REQUIRE(e.call(saveTo(c)).ok);
    CHECK(e.recentPaths() == std::vector<std::string>{c.generic_string(), b.generic_string(), a.generic_string()});

    REQUIRE(e.call(loadFrom(a)).ok); // una repetida sube al principio
    CHECK(e.recentPaths() == std::vector<std::string>{a.generic_string(), c.generic_string(), b.generic_string()});
    const auto listed = e.session();
    for (const auto& entry : listed.at("recent"))
        CHECK(entry.at("exists") == true);
    CHECK(e.session().at("recent")[0].at("name") == "a");

    // el archivo desaparece: sigue en la lista, marcado «no se encuentra» (el motor lo mira cada pocos segundos)
    std::error_code ec;
    fs::remove(c, ec);
    bool flagged = false;
    for (int i = 0; i < 80 && !flagged; ++i)
    {
        const auto current = e.session();
        for (const auto& entry : current.at("recent"))
            if (entry.at("path") == c.generic_string() && entry.at("exists") == false)
                flagged = true;
        if (!flagged)
            std::this_thread::sleep_for(100ms);
    }
    CHECK(flagged);

    // quitar una
    REQUIRE(e.call(SessionRecentRemove{c.generic_string()}).ok);
    CHECK(e.recentPaths() == std::vector<std::string>{a.generic_string(), b.generic_string()});
    REQUIRE(e.call(SessionRecentRemove{c.generic_string()}).ok); // una que ya no esta: ok sin efecto
    CHECK(e.recentPaths().size() == 2);

    // las recientes viven en un archivo de la carpeta de datos, no en la sesion
    RecentSessions onDisk(scratch.data() / "recent-sessions.json");
    onDisk.load();
    CHECK(onDisk.paths().size() == 2);
    CHECK_FALSE(readBytes(a).find("recent") != std::string::npos);

    // vaciarlas
    REQUIRE(e.call(SessionRecentClear{}).ok);
    CHECK(e.recentPaths().empty());
    onDisk.load();
    CHECK(onDisk.paths().empty());
}

TEST_CASE("ws249a recent: a failed open is not recorded and an imported .wstage counts with its origin path",
          "[ws249a][session][recent]")
{
    Scratch scratch;
    Eng e;
    const auto broken = scratch.file("roto.backline");
    writeBytes(broken, "esto no es una sesion");
    const auto failed = e.call(loadFrom(broken));
    CHECK_FALSE(failed.ok);
    CHECK(errorCode(failed) == "session.io");
    CHECK(e.recentPaths().empty());

    const auto legacy = scratch.file("viejo.wstage");
    writeBytes(legacy, readBytes(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "legacy" / "session-v1-example.wstage"));
    REQUIRE(e.call(loadFrom(legacy)).ok);
    CHECK(e.recentPaths() == std::vector<std::string>{legacy.generic_string()}); // no la .backline que aun no existe
    CHECK(e.session().at("recent")[0].at("exists") == true);
    CHECK(e.session().at("path") == scratch.file("viejo.backline").generic_string());

    REQUIRE(e.call(SessionSave{}).ok); // ahora existe la .backline: tambien cuenta
    const auto recent = e.recentPaths();
    REQUIRE(recent.size() == 2);
    CHECK(recent[0] == scratch.file("viejo.backline").generic_string());
    CHECK(recent[1] == legacy.generic_string());
}

// --- arranque -----------------------------------------------------------------------------------------------------

TEST_CASE("ws249a startup: without --session the first recent file that exists is opened", "[ws249a][session][startup]")
{
    Scratch scratch;
    const auto existing = scratch.file("Ultima.backline");
    makeSession(existing, "ws249a-last", "interno", 2);
    RecentSessions list(scratch.data() / "recent-sessions.json");
    list.load();
    list.add(existing);
    list.add(scratch.file("borrada.backline")); // la mas reciente ya no existe: se salta
    Eng e;
    const auto session = e.session();
    CHECK(session.at("path") == existing.generic_string());
    CHECK(session.at("name") == "Ultima");
    CHECK(session.at("dirty") == false);
    CHECK(noticesFor(e).empty());
}

TEST_CASE("ws249a startup: an explicit --session wins and the option can turn the reopening off",
          "[ws249a][session][startup]")
{
    Scratch scratch;
    const auto last = scratch.file("Ultima.backline");
    const auto asked = scratch.file("Pedida.backline");
    makeSession(last, "ws249a-last", "x");
    makeSession(asked, "ws249a-asked", "y");
    RecentSessions list(scratch.data() / "recent-sessions.json");
    list.load();
    list.add(last);
    {
        Eng e([&](EngineOptions& o) { o.sessionFile = asked; });
        CHECK(e.session().at("path") == asked.generic_string());
        CHECK(e.recentPaths().front() == asked.generic_string()); // abrirla la pone la primera
    }
    {
        Eng e([&](EngineOptions& o) { o.reopenLastSession = false; });
        CHECK(e.session().at("path").is_null());
        CHECK(e.session().at("name") == "Sin t\xC3\xADtulo");
    }
}

TEST_CASE("ws249a startup: an unreadable recent file starts an empty session with a notice that names it",
          "[ws249a][session][startup]")
{
    Scratch scratch;
    const auto broken = scratch.file("Danada.backline");
    writeBytes(broken, "{ esto no es una sesion");
    RecentSessions list(scratch.data() / "recent-sessions.json");
    list.load();
    list.add(broken);
    Eng e; // el motor ARRANCA (REQUIRE started.ok en el constructor)
    const auto session = e.session();
    CHECK(session.at("path").is_null());
    CHECK(session.at("name") == "Sin t\xC3\xADtulo");
    const auto notices = noticesFor(e);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].code == "session.openFailed");
    CHECK(notices[0].level == NoticeLevel::Warning);
    CHECK(notices[0].message.find("Danada.backline") != std::string::npos);
    CHECK(notices[0].loadId != 0);
    CHECK(readBytes(broken) == "{ esto no es una sesion"); // el archivo no se toca
}

TEST_CASE("ws249a startup: an unreadable --session starts an empty engine with the same notice",
          "[ws249a][session][startup]")
{
    Scratch scratch;
    const auto broken = scratch.file("Pedida rota.backline");
    writeBytes(broken, "[]");
    Eng e([&](EngineOptions& o) { o.sessionFile = broken; });
    CHECK(e.session().at("path").is_null());
    CHECK(e.session().at("recent").empty()); // lo que no se pudo abrir no entra en las recientes
    const auto notices = noticesFor(e);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].code == "session.openFailed");
    CHECK(notices[0].message.find("Pedida rota.backline") != std::string::npos);
    // y el motor funciona: se puede guardar y abrir otra
    REQUIRE(e.call(saveTo(scratch.file("Buena.backline"))).ok);
    CHECK(e.session().at("name") == "Buena");
}

// --- recuperacion y session.revert --------------------------------------------------------------------------------

namespace
{
/// Deja en la carpeta de datos un autoguardado de `id` que corresponde al archivo `original` (vacio = nunca guardada),
/// MAS NUEVO que el original. Devuelve la ruta del autoguardado.
fs::path plantAutosave(const Scratch& scratch, const std::string& id, const std::string& name, const fs::path& original,
                       int channels)
{
    const auto dir = scratch.data() / "Autosave";
    const auto file = dir / (id + ".backline");
    makeSession(file, id, name, channels);
    json meta = {{"original", original.empty() ? std::string() : pathText(original)}, {"originalSavedUnixMs", 0}};
    writeBytes(dir / (id + ".meta.json"), meta.dump(2));
    if (!original.empty())
    {
        std::error_code ec;
        fs::last_write_time(original, fs::file_time_type::clock::now() - 2h, ec);
    }
    return file;
}
} // namespace

TEST_CASE("ws249a recovery: the state says it comes from an autosave and session.revert loads the saved file",
          "[ws249a][session][recovery]")
{
    Scratch scratch;
    const auto original = scratch.file("Concierto.backline");
    makeSession(original, "ws249a-concert", "Concierto", 1); // la version guardada: 1 canal
    const auto autosave = plantAutosave(scratch, "ws249a-concert", "Concierto", original, 3); // el autoguardado: 3
    Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
    auto session = e.session();
    CHECK(session.at("dirty") == true);
    REQUIRE(session.at("recovered").is_object());
    CHECK(session.at("recovered").at("original") == pathText(original));
    CHECK(session.at("recovered").at("at").get<std::int64_t>() > 1'600'000'000'000); // ms Unix reales
    CHECK(session.at("path") == original.generic_string());
    CHECK(session.at("name") == "Concierto");
    CHECK(fs::exists(autosave));

    const auto reverted = e.call(SessionRevert{});
    REQUIRE(reverted.ok);
    session = e.session();
    CHECK(session.at("recovered").is_null());
    CHECK(session.at("dirty") == false);
    CHECK(session.at("path") == original.generic_string());
    CHECK_FALSE(fs::exists(autosave)); // lo recuperado se descarta de verdad

    CHECK(errorCode(e.call(SessionRevert{})) == "session.nothingToRevert"); // ya no hay nada que descartar
}

TEST_CASE(
    "ws249a recovery: reverting a session that was never saved leaves an empty one; new and load drop the recovery",
    "[ws249a][session][recovery]")
{
    {
        Scratch scratch;
        const auto autosave = plantAutosave(scratch, "ws249a-unsaved", "Sin guardar", {}, 2);
        Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
        REQUIRE(e.session().at("recovered").is_object());
        CHECK(e.session().at("recovered").at("original").is_null());
        CHECK(e.session().at("path").is_null());
        REQUIRE(e.call(SessionRevert{}).ok);
        const auto session = e.session();
        CHECK(session.at("recovered").is_null());
        CHECK(session.at("name") == "Sin t\xC3\xADtulo");
        CHECK(session.at("dirty") == false);
        CHECK_FALSE(fs::exists(autosave));
    }
    {
        Scratch scratch;
        const auto other = scratch.file("Otra.backline");
        makeSession(other, "ws249a-other", "Otra");
        const auto autosave = plantAutosave(scratch, "ws249a-unsaved2", "Sin guardar", {}, 2);
        Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
        REQUIRE(e.session().at("recovered").is_object());
        REQUIRE(e.call(loadFrom(other)).ok);
        CHECK(e.session().at("recovered").is_null());
        CHECK_FALSE(fs::exists(autosave));
    }
}

TEST_CASE("ws249a recovery: a newer autosave still beats the last recent session", "[ws249a][session][recovery]")
{
    Scratch scratch;
    const auto last = scratch.file("Reciente.backline");
    makeSession(last, "ws249a-recent", "Reciente", 1);
    RecentSessions list(scratch.data() / "recent-sessions.json");
    list.load();
    list.add(last);
    plantAutosave(scratch, "ws249a-recent", "Reciente", last, 4); // mas nuevo que su original
    Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
    CHECK(e.session().at("recovered").is_object());
    CHECK(e.session().at("dirty") == true);
    CHECK(e.session().at("path") == last.generic_string());
}

TEST_CASE("ws249a recovery: an autosave older than its original is ignored and the last recent session opens",
          "[ws249a][session][recovery]")
{
    Scratch scratch;
    const auto last = scratch.file("Reciente.backline");
    makeSession(last, "ws249a-old", "Reciente", 1);
    RecentSessions list(scratch.data() / "recent-sessions.json");
    list.load();
    list.add(last);
    plantAutosave(scratch, "ws249a-old", "Reciente", last, 4);
    std::error_code ec;
    fs::last_write_time(last, fs::file_time_type::clock::now() + 1h, ec); // el guardado a mano es mas nuevo
    Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
    const auto session = e.session();
    CHECK(session.at("recovered").is_null());
    CHECK(session.at("dirty") == false);
    CHECK(session.at("path") == last.generic_string());
}

TEST_CASE("ws249a recovery: session.revert is blocked in SHOW mode and the recent list is not",
          "[ws249a][session][show]")
{
    Scratch scratch;
    const auto original = scratch.file("Show.backline");
    makeSession(original, "ws249a-show", "Show");
    plantAutosave(scratch, "ws249a-show", "Show", original, 2);
    Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(errorCode(e.call(SessionRevert{})) == "show.locked");
    CHECK(errorCode(e.call(SessionNew{})) == "show.locked");
    CHECK(e.session().at("recovered").is_object()); // nada cambio
    CHECK(e.call(SessionRecentClear{}).ok);
    CHECK(e.call(SessionRecentRemove{"x.backline"}).ok);
    CHECK(e.call(SessionSave{}).ok); // guardar sigue permitido (la sesion recuperada tiene ruta)
    REQUIRE(e.call(ShowSet{false}).ok);
}

// --- sesion de solo lectura ---------------------------------------------------------------------------------------

TEST_CASE("ws249a read only: saving a newer-schema session without a new path answers session.readOnly",
          "[ws249a][session][readonly]")
{
    Scratch scratch;
    const auto newer = scratch.file("Futura.backline");
    makeSession(newer, "ws249a-future", "Futura");
    auto doc = json::parse(readBytes(newer));
    doc["schemaVersion"] = kSessionSchemaVersion + 1;
    writeBytes(newer, doc.dump(2) + "\n");
    const auto before = readBytes(newer);

    Eng e;
    REQUIRE(e.call(loadFrom(newer)).ok);
    CHECK(e.session().at("readOnly") == true);

    const auto noPath = e.call(SessionSave{});
    CHECK_FALSE(noPath.ok);
    CHECK(errorCode(noPath) == "session.readOnly"); // codigo propio: la interfaz lo convierte en «Guardar como…»
    const auto samePath = e.call(saveTo(newer));
    CHECK(errorCode(samePath) == "session.readOnly");
    CHECK(readBytes(newer) == before); // nada se escribio

    const auto copy = scratch.file("Copia.backline"); // con otra ruta si se puede
    REQUIRE(e.call(saveTo(copy)).ok);
    const auto session = e.session();
    CHECK(session.at("readOnly") == false);
    CHECK(session.at("name") == "Copia");
    CHECK(session.at("path") == copy.generic_string());
}

// --- rutas con tildes y espacios ----------------------------------------------------------------------------------

TEST_CASE("ws249a utf8: a name with accents survives save as, the recent list, a reopen and the next start",
          "[ws249a][session][utf8]")
{
    Scratch scratch;
    const fs::path accented = scratch.path / fs::path(u8"Mañana en la Raúta.backline");
    const std::string expectedName = "Ma\xC3\xB1"
                                     "ana en la Ra\xC3\xBA"
                                     "ta";
    {
        Eng e;
        REQUIRE(e.call(saveTo(accented)).ok);
        auto session = e.session();
        CHECK(session.at("name") == expectedName);
        CHECK(session.at("path") == pathText(accented)); // la ruta publicada es UTF-8, la misma que las recientes
        REQUIRE(session.at("recent").size() == 1);
        CHECK(session.at("recent")[0].at("path") == pathText(accented));
        CHECK(session.at("recent")[0].at("name") == expectedName);
        CHECK(session.at("recent")[0].at("exists") == true);
        REQUIRE(e.call(SessionNew{}).ok);
        REQUIRE(e.call(loadFrom(accented)).ok); // se abre con la ruta UTF-8 que publico el propio motor
        CHECK(e.session().at("name") == expectedName);
        REQUIRE(e.call(SessionNew{}).ok);
    }
    Eng again; // el arranque siguiente abre la ultima reciente: la de las tildes
    CHECK(again.session().at("path") == pathText(accented));
    CHECK(again.session().at("name") == expectedName);
}

// --- criterio de CA-a1 ajustado: abrir y guardar sin cambios deja el archivo igual salvo `savedWith` ---------------

TEST_CASE("ws249a golden: opening and saving a repository session changes nothing but savedWith",
          "[ws249a][session][name][golden]")
{
    Scratch scratch;
    Eng e;
    const fs::path fixtures(BACKLINEDSP_TEST_FIXTURES_DIR);
    for (const char* name : {"ws192-golden-session-v1-example.backline", "ws192-golden-annex-e-routing.backline",
                             "ws195-golden-known.backline", "session-v1-example.backline"})
    {
        CAPTURE(name);
        const auto copy = scratch.file(name); // copia dentro de la carpeta temporal: nunca se toca el fixture
        fs::copy_file(fixtures / name, copy);
        const auto before = json::parse(readBytes(copy));
        REQUIRE(e.call(loadFrom(copy)).ok);
        CHECK(e.session().at("dirty") == false);
        REQUIRE(e.call(SessionSave{}).ok); // sin ruta: donde estaba, sin cambiar nada
        auto after = json::parse(readBytes(copy));
        REQUIRE(before.contains("savedWith"));
        REQUIRE(after.contains("savedWith"));
        CHECK(after.at("savedWith").at("app") == "BacklineDSP Test"); // lo unico que cambia: quien guardo ahora
        CHECK(after.at("savedWith").at("version") == "0.0.1");
        auto expected = before;
        expected.erase("savedWith");
        after.erase("savedWith");
        CHECK(after == expected); // el nombre interno y todo lo demas se conservan
        CHECK(after.at("name") == before.at("name"));
    }
}

// --- el autoguardado que se descarta se aparta, no se borra ---------------------------------------------------------

namespace
{
fs::path asideOf(const fs::path& autosave)
{
    auto aside = autosave;
    aside += ".descartado";
    return aside;
}
fs::path metaOf(const fs::path& autosave)
{
    auto meta = autosave;
    meta.replace_extension(".meta.json");
    return meta;
}
} // namespace

TEST_CASE("ws249a aside: session.new, session.load and session.revert keep a .descartado copy that is never recovered",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    const auto original = scratch.file("Concierto.backline");
    const auto other = scratch.file("Otra.backline");
    makeSession(other, "ws249a-aside-other", "Otra");

    for (const char* how : {"new", "load", "revert"})
    {
        CAPTURE(how);
        makeSession(original, "ws249a-aside", "Concierto", 1);
        const auto autosave = plantAutosave(scratch, "ws249a-aside", "Concierto", original, 3);
        const auto autosaveBytes = readBytes(autosave);
        const auto metaBytes = readBytes(metaOf(autosave));
        fs::remove(asideOf(autosave));
        {
            Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
            REQUIRE(e.session().at("recovered").is_object());
            if (std::string(how) == "new")
                REQUIRE(e.call(SessionNew{}).ok);
            else if (std::string(how) == "load")
                REQUIRE(e.call(loadFrom(other)).ok);
            else
                REQUIRE(e.call(SessionRevert{}).ok);
            CHECK(e.session().at("recovered").is_null());
        }
        CHECK_FALSE(fs::exists(autosave));      // ya no es un autoguardado vivo...
        REQUIRE(fs::exists(asideOf(autosave))); // ...pero su contenido se conserva
        CHECK(readBytes(asideOf(autosave)) == autosaveBytes);
        CHECK(readBytes(asideOf(metaOf(autosave))) == metaBytes);
        {
            Eng again([](EngineOptions& o) { o.recoverAutosave = true; }); // el siguiente arranque no lo recupera
            CHECK(again.session().at("recovered").is_null());
        }
        CHECK(fs::exists(asideOf(autosave))); // y sigue ahi tras el arranque
    }
}

TEST_CASE("ws249a aside: a second discard of the same autosave replaces the first copy",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    fs::path autosave;
    std::string secondBytes;
    for (int channels : {2, 5})
    {
        autosave = plantAutosave(scratch, "ws249a-twice", "Sin guardar", {}, channels);
        secondBytes = readBytes(autosave);
        Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
        REQUIRE(e.session().at("recovered").is_object());
        REQUIRE(e.call(SessionNew{}).ok);
    }
    REQUIRE(fs::exists(asideOf(autosave)));
    CHECK(readBytes(asideOf(autosave)) == secondBytes); // la segunda sustituyo a la primera
    std::size_t copies = 0;
    for (const auto& entry : fs::directory_iterator(autosave.parent_path()))
        if (entry.path().filename().string().ends_with(".backline.descartado"))
            ++copies;
    CHECK(copies == 1); // una sola por autoguardado
}

// --- N4 (ronda 3): un load que falla y un autoguardado que no se puede apartar ---------------------------------------

TEST_CASE("ws249a aside: a session.load that FAILS leaves the autosave untouched and it is offered again next start",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    const auto original = scratch.file("Concierto.backline");
    makeSession(original, "ws249a-failload", "Concierto", 1);
    const auto autosave = plantAutosave(scratch, "ws249a-failload", "Concierto", original, 3);
    const auto autosaveBytes = readBytes(autosave);
    const auto metaBytes = readBytes(metaOf(autosave));
    fs::remove(asideOf(autosave));
    const auto broken = scratch.file("Rota.backline");
    writeBytes(broken, "{ no es una sesion");
    {
        Eng e([](EngineOptions& o) { o.recoverAutosave = true; });
        REQUIRE(e.session().at("recovered").is_object());
        const auto failed = e.call(loadFrom(broken));
        CHECK_FALSE(failed.ok);
        CHECK(e.session().at("recovered").is_object()); // lo recuperado sigue siendolo
        CHECK(fs::exists(autosave));                    // ni movido ni borrado
        CHECK_FALSE(fs::exists(asideOf(autosave)));
        CHECK(readBytes(autosave) == autosaveBytes);
    }
    CHECK(readBytes(autosave) == autosaveBytes);
    CHECK(readBytes(metaOf(autosave)) == metaBytes);
    {
        Eng again([](EngineOptions& o) { o.recoverAutosave = true; });
        CHECK(again.session().at("recovered").is_object()); // se vuelve a ofrecer en el siguiente arranque
    }
}

// --- ronda 4: apartar con nombre alternativo, nada se pierde ni se confunde
// -----------------------------------------------

namespace
{
/// Bloquea el nombre `.descartado` (y, si `all`, tambien todos los alternativos) con carpetas con algo dentro: ni en
/// Windows ni en POSIX un `rename` de un archivo puede sustituirlas. Todo dentro de la carpeta del test.
void blockAside(const fs::path& autosave, bool all)
{
    for (int attempt = 1; attempt <= (all ? kAsideAttempts : 1); ++attempt)
    {
        auto dir = asideOf(autosave);
        if (attempt > 1)
            dir += "." + std::to_string(attempt);
        fs::create_directories(dir);
        writeBytes(dir / "ocupa.txt", "x");
    }
}

void unblockAside(const fs::path& autosave)
{
    for (int attempt = 1; attempt <= kAsideAttempts; ++attempt)
    {
        auto dir = asideOf(autosave);
        if (attempt > 1)
            dir += "." + std::to_string(attempt);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
}

/// Los `session.recoveryKept` que llegan mientras se ejecuta `command` (la orden debe cumplirse).
std::vector<Notice> keptWarningsAfter(Eng& e, const Command& command)
{
    std::vector<ServerMessage> seen;
    const auto id = e.client.sendCommand(command);
    const auto result = e.client.waitForResult(id, &seen);
    REQUIRE(result.has_value());
    CHECK(result->ok); // la orden del usuario se cumple
    const auto deadline = std::chrono::steady_clock::now() + 600ms;
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = e.client.receive(50ms))
            seen.push_back(*message);
    std::vector<Notice> found;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message))
            if (notice->code == "session.recoveryKept")
                found.push_back(*notice);
    return found;
}

void useFastAutosave(EngineOptions& o)
{
    o.recoverAutosave = true;
    o.autosaveInterval = 1s;
}

/// Los autoguardados vivos (`*.backline`, sin los `.descartado`) de la carpeta de datos.
std::vector<fs::path> liveAutosaves(const Scratch& scratch)
{
    std::vector<fs::path> found;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(scratch.data() / "Autosave", ec))
        if (entry.is_regular_file() && entry.path().extension() == ".backline")
            found.push_back(entry.path());
    std::sort(found.begin(), found.end());
    return found;
}

/// Espera (hasta 10 s) a que exista un autoguardado vivo que cumpla `wanted`; devuelve su ruta (o vacia).
fs::path waitForAutosave(const Scratch& scratch, const std::function<bool(const fs::path&)>& wanted)
{
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < deadline)
    {
        for (const auto& file : liveAutosaves(scratch))
            if (wanted(file))
                return file;
        std::this_thread::sleep_for(50ms);
    }
    return {};
}

int channelsIn(const fs::path& file)
{
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    return static_cast<int>(loaded.session->channels.size());
}
} // namespace

TEST_CASE("ws249a aside: when the usual .descartado name is taken a unique alternative name is used (R1)",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    const auto other = scratch.file("Otra.backline");
    makeSession(other, "ws249a-alt-other", "Otra");
    const auto autosave = plantAutosave(scratch, "ws249a-alt", "Sin guardar", {}, 3);
    const auto autosaveBytes = readBytes(autosave);
    blockAside(autosave, false); // `.descartado` es una carpeta con algo dentro; `.descartado.2` esta libre
    {
        Eng e(useFastAutosave);
        REQUIRE(e.session().at("recovered").is_object());
        CHECK(keptWarningsAfter(e, loadFrom(other)).empty()); // se pudo apartar: nada que avisar
        CHECK(e.session().at("recovered").is_null());
    }
    CHECK_FALSE(fs::exists(autosave)); // ya no es un autoguardado vivo
    auto alternative = asideOf(autosave);
    alternative += ".2";
    REQUIRE(fs::is_regular_file(alternative));
    CHECK(readBytes(alternative) == autosaveBytes);
    CHECK(fs::is_directory(asideOf(autosave))); // el obstaculo sigue intacto
    {
        Eng again(useFastAutosave); // y tampoco se ofrece
        CHECK(again.session().at("recovered").is_null());
    }
}

TEST_CASE("ws249a aside: when it cannot be set aside in any way the file stays, a warning says so and the new session "
          "is NOT the recovered one (R2, R4)",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    const auto other = scratch.file("Otra.backline");
    makeSession(other, "ws249a-keep-other", "Otra");
    const auto autosave = plantAutosave(scratch, "ws249a-keep", "Sin guardar", {}, 3);
    const auto autosaveBytes = readBytes(autosave);
    const auto metaBytes = readBytes(metaOf(autosave));
    blockAside(autosave, true); // ni `.descartado` ni ninguno de los alternativos

    for (const char* how : {"new", "load"})
    {
        CAPTURE(how);
        {
            Eng e(useFastAutosave);
            REQUIRE(e.session().at("recovered").is_object());
            const auto warnings =
                std::string(how) == "new" ? keptWarningsAfter(e, SessionNew{}) : keptWarningsAfter(e, loadFrom(other));
            REQUIRE(warnings.size() == 1);
            CHECK(warnings[0].level == NoticeLevel::Warning);
            // R2: la sesion nueva o cargada NO figura como recuperada y volver a «la version guardada» no existe
            CHECK(e.session().at("recovered").is_null());
            CHECK(errorCode(e.call(SessionRevert{})) == "session.nothingToRevert");
            CHECK(fs::exists(autosave));
        }
        CHECK(readBytes(autosave) == autosaveBytes); // el autoguardado sigue intacto en su sitio...
        CHECK(readBytes(metaOf(autosave)) == metaBytes);
        {
            Eng again(useFastAutosave); // ...y reaparece, como una recuperacion legitima (R4): arranques seguidos
            CHECK(again.session().at("recovered").is_object());
        }
        CHECK(readBytes(autosave) == autosaveBytes);
    }

    // Con el obstaculo quitado, descartarlo con exito lo aparta y ya no se acumula: el siguiente arranque no lo ofrece
    // (R4)
    unblockAside(autosave);
    {
        Eng e(useFastAutosave);
        REQUIRE(e.session().at("recovered").is_object());
        REQUIRE(e.call(SessionNew{}).ok);
        CHECK(e.session().at("recovered").is_null());
    }
    CHECK_FALSE(fs::exists(autosave));
    CHECK(readBytes(asideOf(autosave)) == autosaveBytes);
    Eng last(useFastAutosave);
    CHECK(last.session().at("recovered").is_null());
}

TEST_CASE("ws249a aside: a kept copy is never overwritten, not even by the same session id (R3)",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    const auto original = scratch.file("Concierto.backline");
    makeSession(original, "ws249a-same", "Concierto", 1); // la version guardada: 1 canal
    const auto autosave = plantAutosave(scratch, "ws249a-same", "Concierto", original, 3); // la copia: 3 canales
    const auto autosaveBytes = readBytes(autosave);
    const auto metaBytes = readBytes(metaOf(autosave));
    blockAside(autosave, true);
    const auto active = autosave.parent_path() / "ws249a-same.activo.backline";
    {
        Eng e(useFastAutosave);
        REQUIRE(e.session().at("recovered").is_object());
        REQUIRE(keptWarningsAfter(e, SessionNew{}).size() == 1); // no se pudo apartar: conservada
        // el usuario abre el PROPIO archivo original de la copia: la sesion cargada tiene el mismo id
        REQUIRE(e.call(loadFrom(original)).ok);
        CHECK(e.session().at("recovered").is_null());
        REQUIRE(e.call(ChannelAdd{"Nuevo", {1}, {1}}).ok); // el primer cambio autoguarda a 1 s
        const auto written = waitForAutosave(scratch, [&](const fs::path& f) { return f == active; });
        REQUIRE_FALSE(written.empty()); // la sesion en curso escribe en otro nombre
        CHECK(channelsIn(active) == 2);
        CHECK(readBytes(autosave) == autosaveBytes); // la copia conservada, intacta
        CHECK(readBytes(metaOf(autosave)) == metaBytes);
    }
    // cierre limpio: se va el autoguardado de la sesion en curso, no la copia conservada
    CHECK_FALSE(fs::exists(active));
    CHECK(readBytes(autosave) == autosaveBytes);
    CHECK(readBytes(metaOf(autosave)) == metaBytes);
    {
        Eng again(useFastAutosave); // R4: sigue siendo una recuperacion legitima de su sesion
        const auto session = again.session();
        REQUIRE(session.at("recovered").is_object());
        CHECK(session.at("recovered").at("original") == pathText(original));
        CHECK(session.at("dirty") == true);
    }
}

TEST_CASE("ws249a aside: abandoning a modified session with session.new or session.load sets its autosave aside (R5)",
          "[ws249a][session][recovery][aside]")
{
    for (const char* how : {"new", "load"})
    {
        CAPTURE(how);
        Scratch scratch;
        const auto other = scratch.file("Otra.backline");
        makeSession(other, "ws249a-abandon-other", "Otra");
        fs::path abandoned;
        std::string abandonedBytes;
        {
            Eng e(useFastAutosave);
            REQUIRE(e.call(ChannelAdd{"Primero", {1}, {1}}).ok); // sesion sin guardar, con cambios
            abandoned = waitForAutosave(scratch, [](const fs::path&) { return true; });
            REQUIRE_FALSE(abandoned.empty());
            abandonedBytes = readBytes(abandoned);
            // el usuario elige «No guardar»: la sesion se abandona
            const auto outcome = std::string(how) == "new" ? e.call(SessionNew{}) : e.call(loadFrom(other));
            REQUIRE(outcome.ok);
            CHECK(e.session().at("recovered").is_null());
            CHECK_FALSE(fs::exists(abandoned)); // ya no es un autoguardado vivo
            REQUIRE(fs::exists(asideOf(abandoned)));
            CHECK(readBytes(asideOf(abandoned)) == abandonedBytes); // pero no se pierde
            // la siguiente sesion tambien autoguarda
            REQUIRE(e.call(ChannelAdd{"Segundo", {1}, {1}}).ok);
            const auto second = waitForAutosave(scratch, [](const fs::path&) { return true; });
            REQUIRE_FALSE(second.empty());
            CHECK(second != abandoned);
        } // cierre limpio: sin ningun autoguardado ofrecible
        CHECK(liveAutosaves(scratch).empty());
        CHECK(readBytes(asideOf(abandoned)) == abandonedBytes);
        Eng again(useFastAutosave); // arranque siguiente: nada que recuperar, lo descartado no se ofrece
        CHECK(again.session().at("recovered").is_null());
    }
}

TEST_CASE("ws249a aside: an abandoned autosave that cannot be set aside is kept, warned about and offered next start "
          "(R5, R2)",
          "[ws249a][session][recovery][aside]")
{
    Scratch scratch;
    fs::path abandoned;
    std::string abandonedBytes;
    {
        Eng e(useFastAutosave);
        REQUIRE(e.call(ChannelAdd{"Primero", {1}, {1}}).ok);
        abandoned = waitForAutosave(scratch, [](const fs::path&) { return true; });
        REQUIRE_FALSE(abandoned.empty());
        abandonedBytes = readBytes(abandoned);
        blockAside(abandoned, true);
        const auto warnings = keptWarningsAfter(e, SessionNew{});
        REQUIRE(warnings.size() == 1);
        CHECK(e.session().at("recovered").is_null());
        CHECK(readBytes(abandoned) == abandonedBytes);
    } // el cierre limpio tampoco se lo lleva
    CHECK(readBytes(abandoned) == abandonedBytes);
    Eng again(useFastAutosave);
    CHECK(again.session().at("recovered").is_object()); // se ofrece, es lo que el aviso prometio
}

// --- WS-348: `session.new {"name"?}` ---------------------------------------------------------------------------------

TEST_CASE("ws348 session.new: the name is optional, trimmed, limited and an unsaved session keeps it",
          "[ws348][session]")
{
    Scratch scratch;
    Eng e;
    // Sin campo: como siempre.
    REQUIRE(e.call(SessionNew{}).ok);
    CHECK(e.session().at("name") == "Sin t\xC3\xADtulo");
    // Con nombre: el motor lo usa mientras la sesión no tenga ruta.
    REQUIRE(e.call(SessionNew{"  Untitled \t"}).ok);
    CHECK(e.session().at("name") == "Untitled");
    CHECK(e.session().at("path").is_null());
    // Vacío o sólo espacios: «Sin título».
    REQUIRE(e.call(SessionNew{"   "}).ok);
    CHECK(e.session().at("name") == "Sin t\xC3\xADtulo");
    // Demasiado largo: se corta en 200 bytes sin partir un carácter UTF-8 (cada «é» ocupa 2 bytes).
    std::string accents;
    for (int i = 0; i < 150; ++i)
        accents += "\xC3\xA9";
    REQUIRE(e.call(SessionNew{accents}).ok);
    const std::string shown = e.session().at("name").get<std::string>();
    CHECK(shown.size() == 200);
    CHECK(shown == accents.substr(0, 200));
    // Al guardar manda el nombre del archivo; una sesión nueva sin campo vuelve a «Sin título».
    const auto file = scratch.file("Bar La Ruta.backline");
    REQUIRE(e.call(saveTo(file)).ok);
    CHECK(e.session().at("name") == "Bar La Ruta");
    REQUIRE(e.call(SessionNew{}).ok);
    CHECK(e.session().at("name") == "Sin t\xC3\xADtulo");
    // Cargar una sesión quita el nombre pedido.
    REQUIRE(e.call(SessionNew{"Untitled"}).ok);
    REQUIRE(e.call(loadFrom(file)).ok);
    CHECK(e.session().at("name") == "Bar La Ruta");
}

TEST_CASE("ws348 session.new: the codec reads the name and rejects what is not text", "[ws348][protocol]")
{
    ErrorInfo error;
    const auto named = parseClientMessage(R"({"type":"session.new","id":1,"data":{"name":"Untitled"}})", error);
    REQUIRE(named.has_value());
    CHECK(json::parse(serialize(*named)) == json::parse(R"({"type":"session.new","id":1,"data":{"name":"Untitled"}})"));
    // Un cliente antiguo (sin campo), `data` ausente o `name: null`: «Sin título».
    for (const char* text : {R"({"type":"session.new","id":2,"data":{}})", R"({"type":"session.new","id":2})",
                             R"({"type":"session.new","id":2,"data":{"name":null}})"})
    {
        const auto old = parseClientMessage(text, error);
        REQUIRE(old.has_value());
        CHECK(json::parse(serialize(*old)) == json::parse(R"({"type":"session.new","id":2,"data":{}})"));
    }
    // Un campo que no es texto se rechaza como cualquier orden mal formada.
    for (const char* text : {R"({"type":"session.new","id":3,"data":{"name":5}})",
                             R"({"type":"session.new","id":3,"data":{"name":["a"]}})"})
    {
        CHECK_FALSE(parseClientMessage(text, error).has_value());
        CHECK(error.code == ErrorCode::ProtocolBadMessage);
    }
}

TEST_CASE("ws348 load notices: a session of five channels with a retired chain gain gives the many form with data",
          "[ws348][session]")
{
    Scratch scratch;
    const auto file = scratch.file("Cinco.backline");
    makeSession(file, "ws348-many", "Cinco", 5);
    auto doc = json::parse(readBytes(file));
    for (auto& channel : doc.at("channels"))
        channel["chainOutGainDb"] = -3.0; // como la guardaba la beta.17
    writeBytes(file, doc.dump(2));

    Eng e;
    std::vector<ServerMessage> seen;
    const auto id = e.client.sendCommand(loadFrom(file));
    const auto result = e.client.waitForResult(id, &seen);
    REQUIRE(result.has_value());
    CHECK(result->ok);
    const auto deadline = std::chrono::steady_clock::now() + 600ms;
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = e.client.receive(50ms))
            seen.push_back(*message);
    const Notice* retired = nullptr;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message); notice && notice->code == "session.chainOutGainRetired")
            retired = notice;
    REQUIRE(retired != nullptr);
    REQUIRE_FALSE(retired->args.empty());
    const auto args = json::parse(retired->args);
    CHECK(args.at("form") == "many");
    CHECK(args.at("count") == 2);
    // Los nombres guardados en la sesión (aquí «Canal 1»...) son datos: viajan tal cual y no se traducen.
    CHECK(args.at("a").at("args").at("channel") == "Canal 1");
    CHECK(retired->message.find("Canal 1 (\xE2\x88\x92" "3,0 dB), Canal 2") == 0);
    CHECK(retired->message.find(" y 2 m\xC3\xA1s: la ganancia de salida") != std::string::npos);
    if (const char* log = std::getenv("WS348_DEMO_LOG"); log != nullptr && *log != 0) // evidencia 08-funcionamiento
    {
        std::ofstream out(log, std::ios::binary | std::ios::app);
        out << "# session.load de una sesion de 5 canales con chainOutGainDb (aviso tal como lo envia el motor)\n"
            << serialize(ServerMessage{*retired}) << "\n";
    }
}

TEST_CASE("ws348 session.new demo: the protocol answer with and without a name (only with WS348_DEMO_LOG)",
          "[ws348][session][.demo]")
{
    const char* log = std::getenv("WS348_DEMO_LOG");
    if (log == nullptr || *log == 0)
        SKIP("WS348_DEMO_LOG no esta definida");
    Scratch scratch;
    Eng e;
    std::ofstream out(log, std::ios::binary | std::ios::app);
    const auto run = [&](const char* label, const SessionNew& command)
    {
        out << "# " << label << " -> " << serialize(ClientMessage{CommandEnvelope{1, Command{command}}}) << "\n";
        REQUIRE(e.call(command).ok);
        out << "#   state.session.name = " << e.session().at("name").dump() << "\n";
    };
    run("session.new sin campo (cliente antiguo)", SessionNew{});
    run("session.new con name", SessionNew{"Untitled"});
    run("session.new con name con espacios", SessionNew{"   Sin nombre   "});
    run("session.new con name vacio", SessionNew{"   "});
}
