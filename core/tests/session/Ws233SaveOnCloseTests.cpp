// Tests de WS-233: cerrar la aplicacion (engine.shutdown {save}) guarda SOLO si hay cambios, y la primera vez que se
// sobrescribe un archivo que al cargarse dio avisos se deja una copia de su contenido original con nombre propio
// (`<nombre>.original-<fecha>.bak`) que ningun guardado pisa. Motor real en un hilo, cliente por WebSocket.
//
// Las sesiones de prueba se cargan SIEMPRE desde una copia en una carpeta temporal (nunca el fixture del repositorio).
// Nombres de TEST_CASE en ASCII.

#include "../protocol/ProtocolTestSupport.h"
#include "TestTmp.h" // WS-336
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
namespace fs = std::filesystem;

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
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
}

/// Carpeta temporal propia de un test; se borra al salir. WS-336: única por proceso y por caso (`ScratchDir`:
/// etiqueta + pid + contador, dentro del repositorio), no por `std::rand()`, que sin `srand` repite el nombre.
struct TempDir
{
    TempDir() : scratch("ws233"), path(scratch.path())
    {
    }
    backlinedsp::testing::ScratchDir scratch;
    fs::path path;
};

std::string fixture(const char* name)
{
    return readBytes(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name);
}

/// Motor real + cliente. `file` es la sesion de arranque (--session).
struct Engine233
{
    /// `ownData`: carpeta de datos propia (con autoguardado vacio); false = la del test (varios motores seguidos
    /// comparten el autoguardado). `recover`: sin `--session` y con recuperacion de autoguardado (arranque normal de la
    /// aplicacion).
    explicit Engine233(const fs::path& file, bool ownData = true, bool recover = false)
    {
        if (ownData)
            dataDir.emplace();
        inbox = std::make_shared<MidiInbox>(256);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        if (!recover)
            options.sessionFile = file;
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

    ~Engine233()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    Result call(const Command& command, std::vector<ServerMessage>* seen = nullptr)
    {
        const auto id = client.sendCommand(command);
        const auto result = client.waitForResult(id, seen);
        REQUIRE(result.has_value());
        return *result;
    }

    /// Un cambio real en la sesion (renombra el canal 1).
    void edit(const std::string& name)
    {
        ChannelSet set;
        set.channelId = ChannelId{1};
        set.name = name;
        REQUIRE(call(set).ok);
    }

    void closeWithSave(bool save = true, std::vector<ServerMessage>* seen = nullptr)
    {
        EngineShutdown shutdown;
        shutdown.save = save;
        REQUIRE(call(shutdown, seen).ok);
        CHECK(engine->shutdownRequested());
    }

    std::optional<testing::DataDirGuard> dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<backlinedsp::Engine> engine;
    EngineStartResult started;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
};

std::vector<fs::path> filesWith(const fs::path& dir, const std::string& part)
{
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().filename().string().find(part) != std::string::npos)
            found.push_back(entry.path());
    return found;
}

std::vector<fs::path> originals(const fs::path& dir)
{
    return filesWith(dir, ".original-");
}

bool hasPlainBak(const fs::path& dir)
{
    for (const auto& file : filesWith(dir, ".bak"))
        if (file.filename().string().find(".original-") == std::string::npos)
            return true;
    return false;
}
} // namespace

TEST_CASE("ws233 closing a session with load notices but no changes leaves its file byte for byte", "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "problemas.wstage";
    const auto original = fixture("ws232-problems.backline");
    writeBytes(file, original);
    {
        Engine233 e(file); // se carga al arrancar y se cierra con el camino de la aplicacion (save = true)
        e.closeWithSave();
    }
    CHECK(readBytes(file) == original);
    CHECK(filesWith(dir.path, ".bak").empty());
    CHECK(originals(dir.path).empty());
}

TEST_CASE("ws233 loading a session with notices live and closing without changes leaves both files untouched",
          "[ws233][session]")
{
    TempDir dir;
    const auto clean = dir.path / "limpia.wstage";
    const auto problems = dir.path / "problemas.wstage";
    const auto cleanBytes = fixture("ws195-golden-known.backline");
    const auto problemBytes = fixture("ws232-problems.backline");
    writeBytes(clean, cleanBytes);
    writeBytes(problems, problemBytes);
    {
        Engine233 e(clean);
        SessionLoad load;
        load.path = problems.generic_string();
        REQUIRE(e.call(load).ok);
        e.closeWithSave();
    }
    CHECK(readBytes(problems) == problemBytes);
    CHECK(readBytes(clean) == cleanBytes);
    CHECK(filesWith(dir.path, ".bak").empty());
    // Una sesion sin problemas, abierta y cerrada sin tocar: tambien intacta y sin .bak
    {
        Engine233 e(clean);
        e.closeWithSave();
    }
    CHECK(readBytes(clean) == cleanBytes);
    CHECK(filesWith(dir.path, ".bak").empty());
}

TEST_CASE("ws233 editing a session with notices and closing keeps one original copy that no later save overwrites",
          "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "problemas.wstage";
    const auto original = fixture("ws232-problems.backline");
    writeBytes(file, original);
    {
        Engine233 e(file);
        e.edit("Voz principal");
        e.closeWithSave();
    }
    const auto saved = readBytes(file);
    CHECK(saved != original); // se guardo la sesion corregida y editada
    REQUIRE(originals(dir.path).size() == 1);
    CHECK(readBytes(originals(dir.path).front()) == original);
    const auto firstCopy = originals(dir.path).front();

    // Segundo ciclo: abrir (el archivo corregido todavia da algun aviso), editar y cerrar. La copia del original sigue
    // igual.
    {
        Engine233 e(file);
        e.edit("Voz principal 2");
        e.closeWithSave();
    }
    CHECK(readBytes(firstCopy) == original);
    CHECK(readBytes(file) != saved);

    // Dentro de una misma sesion, guardar dos veces no crea otra copia.
    TempDir other;
    const auto file2 = other.path / "problemas.wstage";
    writeBytes(file2, original);
    {
        Engine233 e(file2);
        e.edit("A");
        REQUIRE(e.call(SessionSave{}).ok);
        e.edit("B");
        REQUIRE(e.call(SessionSave{}).ok);
        e.closeWithSave();
    }
    REQUIRE(originals(other.path).size() == 1);
    CHECK(readBytes(originals(other.path).front()) == original);
}

TEST_CASE("ws233 a session without notices keeps the usual bak and no original copy", "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "limpia.wstage";
    const auto original = fixture("ws195-golden-known.backline");
    writeBytes(file, original);
    {
        Engine233 e(file);
        e.edit("Voz principal");
        e.closeWithSave();
    }
    CHECK(readBytes(file) != original);
    CHECK(originals(dir.path).empty());
    REQUIRE(hasPlainBak(dir.path));
    CHECK(readBytes(file.string() + ".bak") == original);
}

TEST_CASE("ws233 closing with save false never writes and an explicit save without changes still writes",
          "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "limpia.wstage";
    const auto original = fixture("ws195-golden-known.backline");
    writeBytes(file, original);
    {
        Engine233 e(file);
        e.edit("Cambio sin guardar");
        e.closeWithSave(false); // «Salir sin guardar»
    }
    CHECK(readBytes(file) == original);
    CHECK(filesWith(dir.path, ".bak").empty());
    {
        Engine233 e(file);
        REQUIRE(e.call(SessionSave{}).ok); // Ctrl+S sin cambios: guarda, como hoy
        CHECK(hasPlainBak(dir.path));
        e.closeWithSave(false);
    }
    CHECK(hasPlainBak(dir.path));
}

TEST_CASE("ws233 three edit-close cycles leave a single copy of the original", "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "problemas.wstage";
    const auto original = fixture("ws232-problems.backline");
    writeBytes(file, original);
    for (const char* name : {"Ciclo 1", "Ciclo 2", "Ciclo 3"})
    {
        Engine233 e(file);
        e.edit(name);
        e.closeWithSave();
    }
    // El archivo corregido y guardado por esta version vuelve a cargarse con avisos de «se conserva» (datos ajenos),
    // pero guardarlo no lo cambia: no se acumulan copias.
    REQUIRE(originals(dir.path).size() == 1);
    CHECK(readBytes(originals(dir.path).front()) == original);
}

TEST_CASE("ws233 notices that only keep things do not create original copies", "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "futura.wstage";
    const auto original = fixture("ws195-future-full.backline");
    writeBytes(file, original);
    for (const char* name : {"Ciclo 1", "Ciclo 2", "Ciclo 3"})
    {
        Engine233 e(file);
        e.edit(name);
        e.closeWithSave();
    }
    CHECK(originals(dir.path).empty());
    CHECK(readBytes(file) != original); // se guardo (con la edicion)
}

TEST_CASE("ws233 a failing copy of the original does not stop the save and warns", "[ws233][session]")
{
    TempDir dir;
    const auto file = dir.path / "problemas.wstage";
    const auto original = fixture("ws232-problems.backline");
    writeBytes(file, original);
    // Se ocupan con carpetas todos los nombres de copia posibles de los proximos segundos (`-1`..`-9` del sello) para
    // que la copia sea imposible sin tocar permisos del equipo.
    const auto base = std::time(nullptr);
    for (int second = -2; second <= 40; ++second)
    {
        const auto at = base + second;
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &at);
#else
        localtime_r(&at, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
        for (int n = 1; n <= 9; ++n)
            fs::create_directories(file.string() + ".original-" + stamp + (n == 1 ? "" : "-" + std::to_string(n)) +
                                   ".bak");
    }
    std::vector<ServerMessage> seen;
    {
        Engine233 e(file);
        e.edit("Voz principal");
        e.closeWithSave(true, &seen);
    }
    CHECK(readBytes(file) != original);                   // la sesion se guardo igualmente
    CHECK(readBytes(file.string() + ".bak") == original); // y el .bak de siempre se hizo
    bool warned = false;
    for (const auto& message : seen)
        if (const auto* notice = std::get_if<Notice>(&message);
            notice != nullptr && notice->code == "session.originalCopyFailed")
        {
            warned = true;
            CHECK(notice->level == NoticeLevel::Warning);
            CHECK(notice->message.find("problemas.wstage") != std::string::npos);
        }
    CHECK(warned);
}

// --- WS-236: sesion de sólo lectura (esquema más nuevo) y autoguardado ---

namespace
{
/// Copia de una sesion de esquema 2 (sólo lectura al cargarla) con una clave desconocida.
std::string newerSchemaBytes()
{
    auto doc = nlohmann::json::parse(fixture("ws195-golden-known.backline"));
    doc["schemaVersion"] = 2;
    doc["futureKey"] = {{"x", 1}};
    return doc.dump(2) + "\n";
}

fs::path autosaveDir()
{
    return userDataDirectory() / "Autosave";
}

/// Texto del unico autoguardado `.backline` de la carpeta de datos ("" si no hay).
std::string autosaveText()
{
    std::error_code ec;
    if (fs::is_directory(autosaveDir(), ec))
        for (const auto& entry : fs::directory_iterator(autosaveDir()))
            if (entry.path().extension() == ".backline")
                return readBytes(entry.path());
    return {};
}

std::size_t countFiles(const fs::path& dir, const std::string& suffix)
{
    std::size_t n = 0;
    std::error_code ec;
    if (fs::is_directory(dir, ec))
        for (const auto& entry : fs::directory_iterator(dir))
            if (entry.path().filename().string().ends_with(suffix))
                ++n;
    return n;
}
} // namespace

TEST_CASE("ws236 a read only session changed and closed leaves its file intact and a recoverable autosave",
          "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "nueva.wstage";
    const auto original = newerSchemaBytes();
    writeBytes(file, original);
    {
        Engine233 e(file, false);
        e.edit("Voz recuperada");
        e.closeWithSave();
    }
    CHECK(readBytes(file) == original);
    CHECK(countFiles(autosaveDir(), ".backline") == 1);
    // La condicion de sólo lectura viaja DENTRO del autoguardado (clave reservada), no en un archivo aparte
    CHECK(autosaveText().find("x-backlinedsp-readOnly") != std::string::npos);
    // El siguiente arranque (sin --session, como la aplicacion) lo recupera, otra vez como sólo lectura
    {
        Engine233 e(file, false, true);
        bool noticed = false;
        for (int i = 0; i < 10 && !noticed; ++i)
            if (const auto message = e.client.receive(std::chrono::milliseconds(300)))
                if (const auto* notice = std::get_if<Notice>(&*message);
                    notice != nullptr && notice->code == "session.newerSchema")
                    noticed = notice->message.find("esquema 2") != std::string::npos;
        CHECK(noticed);
        const auto refused = e.call(SessionSave{});
        CHECK_FALSE(refused.ok);
        CHECK(readBytes(file) == original);
        const auto copy = dir.path / "copia.wstage";
        SessionSave saveAs;
        saveAs.path = copy.generic_string();
        REQUIRE(e.call(saveAs).ok);
        const auto saved = readBytes(copy);
        CHECK(saved.find("Voz recuperada") != std::string::npos);
        CHECK(saved.find("futureKey") != std::string::npos);
        CHECK(countFiles(autosaveDir(), ".backline") == 0); // lo recuperado ya esta guardado: no se vuelve a ofrecer
        CHECK(readBytes(file) == original);
        e.closeWithSave(false);
    }
    CHECK(readBytes(file) == original);
}

TEST_CASE("ws236 a read only session closed without changes leaves nothing to recover", "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "nueva.wstage";
    const auto original = newerSchemaBytes();
    writeBytes(file, original);
    {
        Engine233 e(file, false);
        e.closeWithSave();
    }
    CHECK(readBytes(file) == original);
    CHECK(countFiles(autosaveDir(), ".backline") == 0);
}

TEST_CASE("ws236 a normal session keeps its behaviour: no marker and no autosave kept", "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, fixture("ws195-golden-known.backline"));
    {
        Engine233 e(file, false);
        e.edit("Cambio");
        e.closeWithSave();
    }
    CHECK(countFiles(autosaveDir(), ".backline") == 0);
}

TEST_CASE("ws236 a recovered autosave without the read only mark is still read only when its original is newer",
          "[ws236][session]")
{
    // Defensa independiente de la marca: el original declara un esquema mas nuevo que el que esta version entiende.
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "nueva.wstage";
    const auto original = newerSchemaBytes();
    writeBytes(file, original);
    {
        Engine233 e(file, false);
        e.edit("Voz recuperada");
        e.closeWithSave();
    }
    // Se quita la marca del autoguardado (como uno de otra version o uno al que la marca se le perdio)
    for (const auto& entry : fs::directory_iterator(autosaveDir()))
        if (entry.path().extension() == ".backline")
        {
            auto doc = nlohmann::json::parse(readBytes(entry.path()));
            REQUIRE(doc.erase("x-backlinedsp-readOnly") == 1);
            writeBytes(entry.path(), doc.dump(2));
        }
    REQUIRE(autosaveText().find("x-backlinedsp-readOnly") == std::string::npos);
    {
        Engine233 e(file, false, true);
        CHECK_FALSE(e.call(SessionSave{}).ok); // sin ruta
        SessionSave explicitPath;
        explicitPath.path = file.generic_string();
        CHECK_FALSE(e.call(explicitPath).ok); // con la ruta del original
        e.closeWithSave(false);
    }
    CHECK(readBytes(file) == original);
}

TEST_CASE("ws236 a read only session is never saved over its original file whatever the way the path is written",
          "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "Nueva.wstage";
    const auto original = newerSchemaBytes();
    writeBytes(file, original);
    Engine233 e(file, false);
    const auto refuse = [&](const std::string& path)
    {
        INFO(path);
        SessionSave save;
        save.path = path;
        const auto result = e.call(save);
        CHECK_FALSE(result.ok);
        if (result.error)
            CHECK(result.error->message.find("Guardar como") != std::string::npos); // el mismo error que sin ruta
        CHECK(readBytes(file) == original);
    };
    refuse(file.generic_string());
    refuse((dir.path / ".." / dir.path.filename() / "Nueva.wstage").generic_string()); // `..`
    refuse((dir.path / "." / "Nueva.wstage").generic_string());                        // `.`
    refuse((dir.path / "sub" / ".." / "Nueva.wstage").generic_string());               // carpeta que ni existe
#ifdef _WIN32
    refuse((dir.path / "NUEVA.WSTAGE").generic_string()); // mayusculas
    auto backslashes = file.string();
    refuse(backslashes); // barras de Windows
#endif
    std::error_code ec;
    const auto relative = fs::relative(file, fs::current_path(), ec);
    if (!ec && !relative.empty())
        refuse(relative.generic_string()); // relativa a la carpeta de trabajo del motor
    // Y «Guardar como» a OTRO archivo si funciona, conserva lo desconocido y deja el original como estaba
    SessionSave other;
    other.path = (dir.path / "otra.wstage").generic_string();
    REQUIRE(e.call(other).ok);
    CHECK(readBytes(dir.path / "otra.wstage").find("futureKey") != std::string::npos);
    CHECK(readBytes(file) == original);
}

TEST_CASE("ws236 save never overwrites another file that is a session of a newer schema", "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, fixture("ws195-golden-known.backline"));
    const auto newer = dir.path / "mas-nueva.wstage";
    const auto newerBytes = newerSchemaBytes();
    writeBytes(newer, newerBytes);
    const auto current = dir.path / "actual.wstage";
    auto currentDoc = nlohmann::json::parse(fixture("ws195-golden-known.backline"));
    currentDoc["name"] = "Otra sesion";
    writeBytes(current, currentDoc.dump(2));
    const auto notSession = dir.path / "notas.txt";
    writeBytes(notSession, "hola, esto no es una sesion");
    {
        Engine233 e(file, false);
        const auto saveTo = [&](const fs::path& target)
        {
            SessionSave save;
            save.path = target.generic_string();
            return e.call(save);
        };
        // Guardar como sobre un archivo de esquema 2: rechazado, con el mismo error de sólo lectura, byte a byte
        const auto refused = saveTo(newer);
        CHECK_FALSE(refused.ok);
        if (refused.error)
            CHECK(refused.error->message.find("versi\xC3\xB3n m\xC3\xA1s nueva") != std::string::npos);
        CHECK(readBytes(newer) == newerBytes);
        // Sobre un archivo de esquema actual: se sobrescribe como hasta ahora
        CHECK(saveTo(current).ok);
        CHECK(readBytes(current).find("Otra sesion") == std::string::npos);
        // Sobre un archivo que no es una sesion: como hasta ahora
        CHECK(saveTo(notSession).ok);
        CHECK(readBytes(notSession).find("schemaVersion") != std::string::npos);
        e.closeWithSave(false);
    }
    // Lo mismo desde una sesion de sólo lectura (H4 de la QA: abrir B, abrir A, guardar como B)
    const auto first = dir.path / "a.wstage";
    writeBytes(first, newerBytes);
    {
        Engine233 e(first, false);
        SessionSave save;
        save.path = newer.generic_string();
        CHECK_FALSE(e.call(save).ok);
        CHECK(readBytes(newer) == newerBytes);
        e.closeWithSave(false);
    }
}

TEST_CASE("ws236 the reserved read only key only counts when this engine wrote it for that very session",
          "[ws236][session]")
{
    TempDir dir;
    testing::DataDirGuard shared;
    const auto file = dir.path / "normal.wstage";
    const auto golden = fixture("ws195-golden-known.backline");
    writeBytes(file, golden);
    const auto id = nlohmann::json::parse(golden)["id"].get<std::string>();
    const auto craftAutosave = [&](const std::string& declaredOriginal)
    {
        fs::create_directories(autosaveDir());
        auto doc = nlohmann::json::parse(golden);
        doc["name"] = "autoguardado";
        doc["x-backlinedsp-readOnly"] = {{"schemaVersion", 2}, {"original", declaredOriginal}};
        writeBytes(autosaveDir() / (id + ".wstage"), doc.dump(2));
        nlohmann::json meta{{"original", file.generic_string()}, {"originalSavedUnixMs", 0}};
        writeBytes(autosaveDir() / (id + ".meta.json"), meta.dump(2));
        fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(1)); // el original es más viejo
    };
    // 1) Una clave de fabrica o ajena (declara OTRA ruta): no deja una sesion normal en sólo lectura
    craftAutosave((dir.path / "otra-ruta.wstage").generic_string());
    {
        Engine233 e(file, false, true);
        CHECK(e.call(SessionSave{}).ok);
        e.closeWithSave(false);
    }
    // 2) La clave que declara la ruta de la sesion recuperada (la escribe este motor): sí vale
    writeBytes(file, golden);
    craftAutosave(file.generic_string());
    {
        Engine233 e(file, false, true);
        CHECK_FALSE(e.call(SessionSave{}).ok);
        CHECK(readBytes(file) == golden);
        e.closeWithSave(false);
    }
    // 3) Una sesion normal que trae la clave en su archivo la pierde al cargar y no la vuelve a escribir
    auto crafted = nlohmann::json::parse(golden);
    crafted["x-backlinedsp-readOnly"] = {{"schemaVersion", 2}, {"original", file.generic_string()}};
    writeBytes(file, crafted.dump(2));
    {
        Engine233 e(file, false);
        REQUIRE(e.call(SessionSave{}).ok);
        e.closeWithSave(false);
    }
    CHECK(readBytes(file).find("x-backlinedsp-readOnly") == std::string::npos);
}
