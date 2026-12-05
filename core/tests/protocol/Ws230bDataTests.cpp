// Tests de WS-230 (b): la carpeta de datos la decide UNA función, la migración de la carpeta antigua de Workstage a la
// de BacklineDSP (casos movida, nada que migrar, pospuesta y parcial) y las variables de ejecución con su alias
// antiguo.
//
// Regla del proyecto: NINGÚN test toca la carpeta de datos real (%LOCALAPPDATA%\Workstage). Todas las carpetas son
// subcarpetas de BACKLINEDSP_TEST_SCRATCH_DIR (dentro de `build/`) y los tests que usan la ruta «por defecto» redirigen
// primero LOCALAPPDATA / HOME / XDG_DATA_HOME a una de ellas y lo comprueban ANTES de migrar nada. Nombres de TEST_CASE
// en ASCII.

#include "Ws025Support.h"
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/DataMigration.h"
#include "plugins/JucePluginEditorHost.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

using namespace backlinedsp;
namespace fs = std::filesystem;

namespace
{
/// Carpeta propia de un test dentro de `build/`; se borra al salir (sólo ella, que la creó el test).
struct Scratch
{
    Scratch()
    {
        static std::atomic<int> counter{0};
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_DIR) /
               ("t" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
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

void writeText(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << text;
}

std::string readText(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Fija (o borra, con "") una variable de entorno mientras viva y la deja como estaba.
class ScopedEnv
{
public:
    ScopedEnv(const char* name, const std::string& value) : name_(name), previous_(getEnv(name))
    {
        set(value);
    }
    ~ScopedEnv()
    {
        set(previous_);
    }
    void set(const std::string& value) const
    {
        if (value.empty())
            unsetEnv(name_.c_str());
        else
            setEnv(name_.c_str(), value);
    }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    std::string name_;
    std::string previous_;
};

/// Carpeta antigua de Workstage de ejemplo con todo lo que el producto guarda en ella.
void populateLegacy(const fs::path& legacy)
{
    writeText(legacy / "prefs.json", "{\"lan\":true}");
    writeText(legacy / "Autosave" / "abc.wstage", "autosave antiguo");
    writeText(legacy / "Autosave" / "abc.meta.json", "{\"original\":\"\"}");
    writeText(legacy / "plugins" / "catalog.json", "catalogo");
    writeText(legacy / "thumbnails" / "a.png", "png");
    writeText(legacy / "logs" / "audio-cuts.log", "log");
    writeText(legacy / "plugin-library.json", "{\"favorites\":[]}");
    writeText(legacy / "ui-prefs.json", "{\"theme\":\"dark\"}");
    writeText(legacy / "templates.json", "{}");
    writeText(legacy / "license.json", "licencia");
}

const char* const kLegacyFiles[] = {
    "prefs.json",          "Autosave/abc.wstage", "Autosave/abc.meta.json", "plugins/catalog.json", "thumbnails/a.png",
    "logs/audio-cuts.log", "plugin-library.json", "ui-prefs.json",          "templates.json",       "license.json"};

#if defined(_WIN32)
constexpr const char* kBaseVar = "LOCALAPPDATA";
#elif defined(__APPLE__)
constexpr const char* kBaseVar = "HOME";
#else
constexpr const char* kBaseVar = "XDG_DATA_HOME";
#endif

/// Carpeta base de datos de usuario que resulta de apuntar `kBaseVar` a `root`.
fs::path baseFor(const fs::path& root)
{
#if defined(__APPLE__)
    return root / "Library" / "Application Support";
#else
    return root;
#endif
}
} // namespace

// --- CA-b1: una sola función para la carpeta de datos --------------------------------------------------------------

TEST_CASE("ws230b env: legacyEnvName and getAppEnv prefer the new name over the old alias", "[ws230b][env]")
{
    CHECK(legacyEnvName("BACKLINEDSP_DATA_DIR") == "WORKSTAGE_DATA_DIR");
    CHECK(legacyEnvName("BACKLINEDSP_SIM_AUDIO_WARMUP_MS") == "WORKSTAGE_SIM_AUDIO_WARMUP_MS");
    CHECK(legacyEnvName("PATH").empty());

    ScopedEnv fresh("BACKLINEDSP_WS230B_PROBE", "");
    ScopedEnv old("WORKSTAGE_WS230B_PROBE", "");
    CHECK(getAppEnv("BACKLINEDSP_WS230B_PROBE").empty());
    old.set("alias");
    CHECK(getAppEnv("BACKLINEDSP_WS230B_PROBE") == "alias");
    fresh.set("nuevo");
    CHECK(getAppEnv("BACKLINEDSP_WS230B_PROBE") == "nuevo"); // las dos: manda la nueva
    unsetAppEnv("BACKLINEDSP_WS230B_PROBE");
    CHECK(getEnv("BACKLINEDSP_WS230B_PROBE").empty());
    CHECK(getEnv("WORKSTAGE_WS230B_PROBE").empty()); // unsetAppEnv borra también el alias
}

TEST_CASE("ws230b data dir: BACKLINEDSP_DATA_DIR, its old alias WORKSTAGE_DATA_DIR and the new wins",
          "[ws230b][datadir]")
{
    Scratch scratch;
    ScopedEnv fresh("BACKLINEDSP_DATA_DIR", "");
    ScopedEnv old("WORKSTAGE_DATA_DIR", "");
    old.set((scratch.path / "alias").string());
    CHECK(userDataDirectory() == scratch.path / "alias"); // sólo el alias antiguo
    fresh.set((scratch.path / "nuevo").string());
    CHECK(userDataDirectory() == scratch.path / "nuevo"); // las dos: manda el nombre nuevo
    old.set("");
    CHECK(userDataDirectory() == scratch.path / "nuevo");
}

TEST_CASE("ws230b data dir: the system folders are BacklineDSP and, next to it, the old Workstage", "[ws230b][datadir]")
{
    Scratch scratch;
    ScopedEnv fresh("BACKLINEDSP_DATA_DIR", "");
    ScopedEnv old("WORKSTAGE_DATA_DIR", "");
#if defined(__APPLE__) || !defined(_WIN32)
    ScopedEnv home("HOME", (scratch.path / "home").string());
#endif
    ScopedEnv base(kBaseVar, scratch.path.string());
    const auto dirs = defaultDataDirectories();
    const auto expected = baseFor(scratch.path);
    CHECK(dirs.current == expected / "BacklineDSP");
    CHECK(dirs.legacy == expected / "Workstage");
    CHECK(userDataDirectory() == dirs.current); // sin variable, la función única da la nueva
    // y nada se crea al preguntar
    CHECK_FALSE(fs::exists(dirs.current));
    CHECK_FALSE(fs::exists(dirs.legacy));
}

// --- CA-b2: migración -----------------------------------------------------------------------------------------------

TEST_CASE("ws230b migration: the old folder moves whole to the new one and a second run finds nothing",
          "[ws230b][migration]")
{
    Scratch scratch;
    const auto legacy = scratch.path / "Workstage";
    const auto current = scratch.path / "BacklineDSP";
    populateLegacy(legacy);

    const auto first = migrateLegacyDataDirectory(legacy, current);
    CHECK(first.status == DataMigrationStatus::Moved);
    CHECK(first.movedFiles == 10);
    CHECK(first.pending.empty());
    CHECK_FALSE(fs::exists(legacy));
    for (const char* name : kLegacyFiles)
        CHECK(fs::is_regular_file(current / name));
    CHECK(readText(current / "license.json") == "licencia");
    CHECK(readText(current / "prefs.json") == "{\"lan\":true}");

    const auto record = readDataMigrationRecord(current);
    REQUIRE(record.has_value());
    CHECK(record->status == DataMigrationStatus::Moved);
    CHECK_FALSE(record->announced);

    const auto second = migrateLegacyDataDirectory(legacy, current);
    CHECK(second.status == DataMigrationStatus::NothingToMigrate);
    CHECK(second.movedFiles == 0);
    CHECK(readText(current / "license.json") == "licencia");
}

TEST_CASE("ws230b migration: nothing to migrate leaves both folders as they are", "[ws230b][migration]")
{
    Scratch scratch;
    const auto legacy = scratch.path / "Workstage";
    const auto current = scratch.path / "BacklineDSP";

    // sin carpeta antigua
    CHECK(migrateLegacyDataDirectory(legacy, current).status == DataMigrationStatus::NothingToMigrate);
    CHECK_FALSE(fs::exists(current));

    // las dos existen y la nueva no tiene migración pendiente: manda la nueva y la antigua no se toca
    populateLegacy(legacy);
    writeText(current / "prefs.json", "nuevo");
    const auto result = migrateLegacyDataDirectory(legacy, current);
    CHECK(result.status == DataMigrationStatus::NothingToMigrate);
    CHECK(readText(current / "prefs.json") == "nuevo");
    CHECK_FALSE(fs::exists(current / "license.json"));
    for (const char* name : kLegacyFiles)
        CHECK(fs::is_regular_file(legacy / name));
    CHECK_FALSE(readDataMigrationRecord(current).has_value()); // y no deja marcador
}

TEST_CASE("ws230b migration: a live engine.lock postpones it, nothing is created that blocks the next try",
          "[ws230b][migration]")
{
    Scratch scratch;
    const auto legacy = scratch.path / "Workstage";
    const auto current = scratch.path / "BacklineDSP";
    populateLegacy(legacy);

    // «Un motor de Workstage en marcha»: alguien tiene el engine.lock de la carpeta antigua.
    std::unique_ptr<EngineInstanceLock> held;
    {
        ScopedEnv fresh("BACKLINEDSP_DATA_DIR", legacy.string());
        held = tryAcquireEngineLock();
        REQUIRE(held != nullptr);
    }
    CHECK(isEngineLockHeldAt(legacy / "engine.lock"));

    const auto postponed = migrateLegacyDataDirectory(legacy, current);
    CHECK(postponed.status == DataMigrationStatus::Postponed);
    CHECK(postponed.movedFiles == 0);
    for (const char* name : kLegacyFiles)
        CHECK(fs::is_regular_file(legacy / name)); // nada se movió
    const auto record = readDataMigrationRecord(current);
    REQUIRE(record.has_value());
    CHECK(record->status == DataMigrationStatus::Postponed);

    // BacklineDSP arranca con datos vacíos y escribe lo suyo en la carpeta nueva
    writeText(current / "prefs.json", "datos nuevos");
    writeText(current / "engine.json", "{}");

    // Sigue el motor antiguo: se vuelve a posponer
    CHECK(migrateLegacyDataDirectory(legacy, current).status == DataMigrationStatus::Postponed);

    // El motor antiguo termina: el siguiente arranque migra lo que falta y conserva lo que ya existe en la nueva
    held.reset();
    CHECK_FALSE(isEngineLockHeldAt(legacy / "engine.lock"));
    const auto retry = migrateLegacyDataDirectory(legacy, current);
    CHECK(retry.status == DataMigrationStatus::Moved);
    CHECK(retry.keptInOrigin == std::vector<std::string>{"prefs.json"});
    CHECK(readText(current / "prefs.json") == "datos nuevos");  // lo nuevo no se pisa
    CHECK(readText(legacy / "prefs.json") == "{\"lan\":true}"); // y lo antiguo en conflicto se deja donde estaba
    CHECK(readText(current / "license.json") == "licencia");    // el resto se movió
    CHECK(readText(current / "Autosave" / "abc.wstage") == "autosave antiguo");
    CHECK(readDataMigrationRecord(current)->status == DataMigrationStatus::Moved);
    CHECK(migrateLegacyDataDirectory(legacy, current).status == DataMigrationStatus::NothingToMigrate);
}

TEST_CASE("ws230b migration: a file that cannot move stays in the old folder and is retried, nothing is lost",
          "[ws230b][migration]")
{
    Scratch scratch;
    const auto legacy = scratch.path / "Workstage";
    const auto current = scratch.path / "BacklineDSP";
    populateLegacy(legacy);

    // Estado de partida: una migración pospuesta, y un ARCHIVO donde debería ir la carpeta `thumbnails`: mover
    // thumbnails/a.png falla por fuerza (el rename y la copia no pueden crear su destino).
    writeText(current / "migration.json",
              "{\"status\":\"postponed\",\"from\":\"x\",\"to\":\"y\",\"files\":0,\"pending\":[]}");
    writeText(current / "thumbnails", "no soy una carpeta");

    const auto partial = migrateLegacyDataDirectory(legacy, current);
    CHECK(partial.status == DataMigrationStatus::Partial);
    CHECK(partial.pending == std::vector<std::string>{"thumbnails/a.png"});
    CHECK(partial.movedFiles == 9);
    CHECK(readText(legacy / "thumbnails" / "a.png") == "png"); // sigue donde estaba, intacto
    CHECK(readText(current / "license.json") == "licencia");
    const auto record = readDataMigrationRecord(current);
    REQUIRE(record.has_value());
    CHECK(record->status == DataMigrationStatus::Partial);
    CHECK(record->pending == std::vector<std::string>{"thumbnails/a.png"});

    // Se arregla la causa: el siguiente arranque termina el trabajo
    fs::remove(current / "thumbnails");
    const auto retry = migrateLegacyDataDirectory(legacy, current);
    CHECK(retry.status == DataMigrationStatus::Moved);
    CHECK(retry.movedFiles == 1);
    CHECK(readText(current / "thumbnails" / "a.png") == "png");
    CHECK_FALSE(fs::exists(legacy)); // vacía: la carpeta antigua desaparece
}

TEST_CASE("ws230b migration: with a data dir override there is no migration", "[ws230b][migration]")
{
    Scratch scratch;
    ScopedEnv fresh("BACKLINEDSP_DATA_DIR", "");
    ScopedEnv old("WORKSTAGE_DATA_DIR", "");
#if defined(__APPLE__) || !defined(_WIN32)
    ScopedEnv home("HOME", (scratch.path / "home").string());
#endif
    ScopedEnv base(kBaseVar, scratch.path.string());
    const auto dirs = defaultDataDirectories();
    REQUIRE(dirs.legacy.string().rfind(scratch.path.string(), 0) == 0); // la «carpeta por defecto» es la del test
    populateLegacy(dirs.legacy);

    fresh.set((scratch.path / "otra").string());
    CHECK(migrateUserDataNow().status == DataMigrationStatus::Skipped);
    fresh.set("");
    old.set((scratch.path / "alias").string());
    CHECK(migrateUserDataNow().status == DataMigrationStatus::Skipped); // el alias antiguo también cuenta
    CHECK(fs::is_regular_file(dirs.legacy / "license.json"));
    CHECK_FALSE(fs::exists(dirs.current));

    // Sin variable: migra la carpeta del sistema (la del test), no la real
    old.set("");
    const auto result = migrateUserDataNow();
    CHECK(result.status == DataMigrationStatus::Moved);
    CHECK(result.from == dirs.legacy);
    CHECK(result.to == dirs.current);
    CHECK(readText(dirs.current / "license.json") == "licencia");
    CHECK(userDataDirectory() == dirs.current);
}

// --- Aviso al cliente: lo que el motor publica de la migración
// --------------------------------------------------------

TEST_CASE("ws230b notices: moved is told once, postponed every time, a missing record says nothing",
          "[ws230b][notices]")
{
    Scratch scratch;
    CHECK(takeDataMigrationNotices(scratch.path).empty());

    writeText(
        scratch.path / "migration.json",
        "{\"status\":\"moved\",\"from\":\"A\",\"to\":\"B\",\"at\":\"2026-11-23T10:00:00\",\"files\":3,\"pending\":[],"
        "\"announced\":false}");
    const auto first = takeDataMigrationNotices(scratch.path);
    REQUIRE(first.size() == 1);
    CHECK(first[0].code == "data.migrated");
    CHECK(first[0].level == NoticeLevel::Info);
    CHECK(takeDataMigrationNotices(scratch.path).empty()); // ya se dijo una vez
    CHECK(readDataMigrationRecord(scratch.path)->announced);

    writeText(scratch.path / "migration.json",
              "{\"status\":\"postponed\",\"from\":\"A\",\"to\":\"B\",\"files\":0,\"pending\":[],\"announced\":false}");
    for (int i = 0; i < 2; ++i)
    {
        const auto again = takeDataMigrationNotices(scratch.path);
        REQUIRE(again.size() == 1);
        CHECK(again[0].code == "data.migrationPostponed");
        CHECK(again[0].level == NoticeLevel::Warning);
    }

    writeText(scratch.path / "migration.json", "{\"status\":\"partial\",\"from\":\"A\",\"to\":\"B\",\"files\":3,"
                                               "\"pending\":[\"x\",\"y\"],\"announced\":false}");
    const auto partial = takeDataMigrationNotices(scratch.path);
    REQUIRE(partial.size() == 1);
    CHECK(partial[0].code == "data.migrationPartial");
    CHECK(takeDataMigrationNotices(scratch.path).empty());
}

TEST_CASE("ws230b notices: the engine hands the migration notice to a client that connects", "[ws230b][notices]")
{
    testing::TestEngine e(
        testing::routingSession(), {},
        [](const fs::path& dir)
        {
            writeText(
                dir / "migration.json",
                "{\"status\":\"moved\",\"from\":\"A\",\"to\":\"B\",\"files\":3,\"pending\":[],\"announced\":false}");
        });
    std::vector<std::string> codes;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline)
        if (const auto message = e.client.receive(std::chrono::milliseconds(100)))
            if (const auto* notice = std::get_if<Notice>(&*message))
                codes.push_back(notice->code);
    CHECK(std::count(codes.begin(), codes.end(), "data.migrated") == 1);
    CHECK(readDataMigrationRecord(e.dataDir.path)->announced); // y no se repetirá en el próximo arranque
}

// --- CA-b4: variables de ejecución con su alias antiguo (una prueba por variable)
// ------------------------------------------

TEST_CASE("ws230b env: ENGINE_TOKEN is read from the new name or the old alias and both are cleared", "[ws230b][env]")
{
    const std::string fresh = "0123456789abcdef0123456789abcdef";
    const std::string old = "fedcba9876543210fedcba9876543210";
    ScopedEnv newName("BACKLINEDSP_ENGINE_TOKEN", "");
    ScopedEnv oldName("WORKSTAGE_ENGINE_TOKEN", "");
    EngineLaunch launch;
    launch.role = EngineRole::Headless;

    oldName.set(old); // sólo el alias
    EngineOptions fromAlias;
    applyLaunch(launch, fromAlias);
    CHECK(fromAlias.token == old);
    CHECK(getEnv("WORKSTAGE_ENGINE_TOKEN").empty()); // el motor no deja la llave en su entorno

    newName.set(fresh); // las dos: manda la nueva
    oldName.set(old);
    EngineOptions both;
    applyLaunch(launch, both);
    CHECK(both.token == fresh);
    CHECK(getEnv("BACKLINEDSP_ENGINE_TOKEN").empty());
    CHECK(getEnv("WORKSTAGE_ENGINE_TOKEN").empty());
}

TEST_CASE("ws230b env: NO_FOREGROUND_GUARDIAN accepts the new name and the old alias", "[ws230b][env]")
{
    ScopedEnv newName("BACKLINEDSP_NO_FOREGROUND_GUARDIAN", "");
    ScopedEnv oldName("WORKSTAGE_NO_FOREGROUND_GUARDIAN", "");
    EngineLaunch launch;
    launch.role = EngineRole::Engine;
    EngineOptions defaults;
    applyLaunch(launch, defaults);
    CHECK(defaults.foregroundGuardian);

    oldName.set("1");
    EngineOptions alias;
    applyLaunch(launch, alias);
    CHECK_FALSE(alias.foregroundGuardian);

    newName.set("0"); // la nueva manda: "0" no lo apaga aunque el alias diga "1"
    EngineOptions preferred;
    applyLaunch(launch, preferred);
    CHECK(preferred.foregroundGuardian);

    oldName.set("");
    newName.set("1");
    EngineOptions fresh;
    applyLaunch(launch, fresh);
    CHECK_FALSE(fresh.foregroundGuardian);
}

TEST_CASE("ws230b env: NO_FOREGROUND_HANDOFF accepts the new name and the old alias", "[ws230b][env]")
{
    ScopedEnv newName("BACKLINEDSP_NO_FOREGROUND_HANDOFF", "");
    ScopedEnv oldName("WORKSTAGE_NO_FOREGROUND_HANDOFF", "");
    CHECK(plugins_detail::JucePluginEditorHost::foregroundHandoffEnabled());
    oldName.set("1");
    CHECK_FALSE(plugins_detail::JucePluginEditorHost::foregroundHandoffEnabled());
    newName.set("0");
    CHECK(plugins_detail::JucePluginEditorHost::foregroundHandoffEnabled()); // la nueva manda
    oldName.set("");
    newName.set("1");
    CHECK_FALSE(plugins_detail::JucePluginEditorHost::foregroundHandoffEnabled());
}

namespace
{
/// Texto que applyLaunch escribe en std::cerr.
std::string cerrOfApplyLaunch(const EngineLaunch& launch, EngineOptions& options)
{
    std::ostringstream captured;
    auto* previous = std::cerr.rdbuf(captured.rdbuf());
    applyLaunch(launch, options);
    std::cerr.rdbuf(previous);
    return captured.str();
}
} // namespace

TEST_CASE("ws230b env: SIM_FAULTS accepts the new name and the old alias", "[ws230b][env]")
{
    ScopedEnv newName("BACKLINEDSP_SIM_FAULTS", "");
    ScopedEnv oldName("WORKSTAGE_SIM_FAULTS", "");
    EngineLaunch launch;
    launch.role = EngineRole::Headless;
    launch.audio = "simulated";

    EngineOptions none;
    CHECK(cerrOfApplyLaunch(launch, none).empty());

    // Un valor no válido sólo se nota si la variable se leyó
    oldName.set("esto-no-vale");
    EngineOptions alias;
    CHECK(cerrOfApplyLaunch(launch, alias).find("SIM_FAULTS no v") != std::string::npos);

    newName.set("overload@10:5"); // la nueva (válida) manda sobre el alias (inválido): sin aviso
    EngineOptions preferred;
    CHECK(cerrOfApplyLaunch(launch, preferred).empty());
    CHECK(static_cast<bool>(preferred.audioEngineFactory));

    oldName.set("");
    newName.set("esto-no-vale");
    EngineOptions fresh;
    CHECK(cerrOfApplyLaunch(launch, fresh).find("BACKLINEDSP_SIM_FAULTS no v") != std::string::npos);
}

TEST_CASE("ws230b env: SIM_AUDIO_WARMUP_MS accepts the new name and the old alias", "[ws230b][env]")
{
    ScopedEnv newName("BACKLINEDSP_SIM_AUDIO_WARMUP_MS", "");
    ScopedEnv oldName("WORKSTAGE_SIM_AUDIO_WARMUP_MS", "");
    EngineLaunch launch;
    launch.role = EngineRole::Headless;

    EngineOptions none;
    applyLaunch(launch, none);
    CHECK_FALSE(static_cast<bool>(none.audioWarmUp));

    oldName.set("5");
    EngineOptions alias;
    applyLaunch(launch, alias);
    CHECK(static_cast<bool>(alias.audioWarmUp));

    newName.set("no-es-un-numero"); // la nueva manda: es inválida, el alias válido no se usa
    EngineOptions preferred;
    CHECK(cerrOfApplyLaunch(launch, preferred).find("BACKLINEDSP_SIM_AUDIO_WARMUP_MS no v") != std::string::npos);
    CHECK_FALSE(static_cast<bool>(preferred.audioWarmUp));

    oldName.set("");
    newName.set("5");
    EngineOptions fresh;
    applyLaunch(launch, fresh);
    CHECK(static_cast<bool>(fresh.audioWarmUp));
}
