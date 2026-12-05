// Tests del autosave y la recuperación (WS-015).

#include "backlinedsp/session/SessionIo.h"
#include "session/AtomicFile.h"
#include "session/AutosaveServiceImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
using namespace backlinedsp;
using namespace std::chrono_literals;

namespace
{
struct TempDir
{
    fs::path path;
    TempDir()
    {
        static int counter = 0;
        path =
            fs::temp_directory_path() /
            ("backlinedsp-ws015-auto-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

class FakeSource : public SessionSaveSource
{
public:
    SessionModel copyForSave(const std::vector<PluginId>& dirtyPlugins) override
    {
        ++copies;
        lastDirty = dirtyPlugins;
        SessionModel model;
        model.id = "3253b3eb-8300-4ab1-8bbc-6f3c512f5e49";
        model.name = name;
        model.channels.push_back({ChannelId{1}, "Voz", "#E0A030", {1}, {1}, 0.0f, false, {}, {}});
        return model;
    }

    std::atomic<int> copies{0};
    std::vector<PluginId> lastDirty;
    std::string name = "autosave";
};

bool waitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout = 3000ms)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for(10ms);
    }
    return condition();
}
} // namespace

TEST_CASE("saveNow escribe Autosave/<id>.backline legible", "[autosave]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path / "Autosave");

    service.saveNow();
    service.stop(); // espera a la escritura en curso

    const auto file = service.autosavePathFor("3253b3eb-8300-4ab1-8bbc-6f3c512f5e49");
    REQUIRE(fs::exists(file));
    CHECK(file.filename() == "3253b3eb-8300-4ab1-8bbc-6f3c512f5e49.backline");
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(loaded.session->name == "autosave");
    CHECK_FALSE(fs::exists(session_detail::tempPathFor(file)));
}

TEST_CASE("el temporizador de Disk solo avisa: copia y guarda tick() en main", "[autosave]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path);

    service.startWithInterval(50ms);
    for (int i = 0; i < 30; ++i)
    {
        service.tick();
        std::this_thread::sleep_for(10ms);
    }
    CHECK(source.copies == 0); // sin cambios no se copia ni se escribe
    CHECK(service.writtenCount() == 0);

    service.markDirty();
    std::this_thread::sleep_for(150ms); // vence el temporizador, pero sin tick() nadie copia el modelo
    CHECK(source.copies == 0);
    REQUIRE(waitFor(
        [&]
        {
            service.tick();
            return service.writtenCount() == 1;
        }));
    CHECK(source.copies == 1);

    for (int i = 0; i < 30; ++i)
    {
        service.tick();
        std::this_thread::sleep_for(10ms);
    }
    CHECK(service.writtenCount() == 1); // limpio otra vez: no repite

    service.markDirty();
    REQUIRE(waitFor(
        [&]
        {
            service.tick();
            return service.writtenCount() == 2;
        }));
    service.stop();
}

TEST_CASE("markPluginStateDirty marca cambios y entrega los sucios a copyForSave una vez", "[autosave]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path);

    service.markPluginStateDirty(PluginId{5});
    service.markPluginStateDirty(PluginId{2});
    service.markPluginStateDirty(PluginId{2});
    service.startWithInterval(30ms);
    REQUIRE(waitFor(
        [&]
        {
            service.tick();
            return source.copies == 1;
        })); // markPluginStateDirty tambien marca cambios
    CHECK(source.lastDirty == std::vector<PluginId>{PluginId{2}, PluginId{5}});

    service.saveNow(); // nada sucio desde la copia anterior
    CHECK(source.lastDirty.empty());
    service.stop();
}

TEST_CASE("recuperacion: un autosave sin cierre limpio se detecta", "[autosave][recovery]")
{
    TempDir dir;
    const auto original = dir.path / "bar.wstage";
    {
        FakeSource source;
        source.name = "version-original";
        SessionModel model = source.copyForSave({});
        REQUIRE(saveSessionFile(original, model, false).ok);
    }
    std::this_thread::sleep_for(50ms); // el autosave debe ser más nuevo que el guardado manual

    {
        FakeSource source;
        source.name = "version-autosave";
        AutosaveServiceImpl service(source, dir.path / "Autosave");
        service.setOriginalFile(original);
        service.saveNow();
        service.stop();
        // El destructor no marca cierre limpio: simula un crash.
    }

    FakeSource source;
    AutosaveServiceImpl next(source, dir.path / "Autosave");
    const auto candidate = next.findRecovery();
    REQUIRE(candidate.has_value());
    CHECK(candidate->originalFile == original);
    CHECK(candidate->autosavedUnixMs > candidate->originalSavedUnixMs);
    CHECK(candidate->originalSavedUnixMs > 0);
    CHECK(loadSessionFile(candidate->autosaveFile).session->name == "version-autosave");

    next.discardRecovery(*candidate);
    CHECK_FALSE(next.findRecovery().has_value());
    CHECK_FALSE(fs::exists(candidate->autosaveFile));
}

TEST_CASE("recuperacion: el cierre limpio no deja nada que recuperar", "[autosave][recovery]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path / "Autosave");
    service.saveNow();
    service.markCleanShutdown();

    CHECK_FALSE(service.findRecovery().has_value());
    CHECK(fs::is_empty(dir.path / "Autosave"));
}

TEST_CASE("recuperacion: un autosave mas viejo que el guardado manual se ignora", "[autosave][recovery]")
{
    TempDir dir;
    FakeSource source;
    const auto original = dir.path / "bar.wstage";
    {
        AutosaveServiceImpl service(source, dir.path / "Autosave");
        service.setOriginalFile(original);
        service.saveNow();
        service.stop();
    }
    std::this_thread::sleep_for(50ms);
    REQUIRE(saveSessionFile(original, source.copyForSave({}), false).ok); // guardado a mano posterior

    AutosaveServiceImpl next(source, dir.path / "Autosave");
    CHECK_FALSE(next.findRecovery().has_value());
}

TEST_CASE("recuperacion: sin carpeta o con un autosave ilegible no hay candidato", "[autosave][recovery]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path / "no-existe");
    CHECK_FALSE(service.findRecovery().has_value());

    fs::create_directories(dir.path / "Autosave");
    {
        std::ofstream broken(dir.path / "Autosave" / "roto.wstage", std::ios::binary);
        broken << "{\"format\": \"backlinedsp.sess";
    }
    {
        std::ofstream stray(dir.path / "Autosave" / "x.wstage.tmp", std::ios::binary);
        stray << "basura";
    }
    AutosaveServiceImpl other(source, dir.path / "Autosave");
    CHECK_FALSE(other.findRecovery().has_value());
}

TEST_CASE("el autosave previo sobrevive a una escritura interrumpida", "[autosave][atomic]")
{
    TempDir dir;
    FakeSource source;
    AutosaveServiceImpl service(source, dir.path);
    service.saveNow();
    service.stop();

    const auto file = service.autosavePathFor("3253b3eb-8300-4ab1-8bbc-6f3c512f5e49");
    session_detail::AtomicWriteFaults faults;
    faults.beforeRename = [](const fs::path&) { return false; };
    source.name = "no-debe-aparecer";
    CHECK_FALSE(session_detail::writeFileAtomic(file, serializeSession(source.copyForSave({})), false, &faults).ok);

    const auto candidate = service.findRecovery();
    REQUIRE(candidate.has_value());
    CHECK(loadSessionFile(candidate->autosaveFile).session->name == "autosave");
}

TEST_CASE("recuperacion: las marcas de tiempo son milisegundos Unix reales (file_clock a system_clock)",
          "[autosave][recovery]")
{
    TempDir dir;
    const auto before =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    {
        FakeSource source;
        AutosaveServiceImpl service(source, dir.path / "Autosave");
        service.saveNow();
        service.stop();
    }
    const auto after =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();

    FakeSource source;
    AutosaveServiceImpl next(source, dir.path / "Autosave");
    const auto candidate = next.findRecovery();
    REQUIRE(candidate.has_value());
    // Margen de 5 s por la resolución del sistema de archivos; un epoch equivocado (p. ej. el de file_clock) quedaría
    // a años de distancia.
    CHECK(candidate->autosavedUnixMs >= before - 5000);
    CHECK(candidate->autosavedUnixMs <= after + 5000);
}
