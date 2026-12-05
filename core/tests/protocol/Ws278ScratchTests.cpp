// WS-278: la carpeta de trabajo del producto (BACKLINEDSP_SCRATCH_DIR). Todo ocurre dentro de ScratchDir
// (build/<preset>/t): ningún test apunta la variable fuera del repositorio.
#include "ProtocolTestSupport.h"
#include "TestTmp.h"
#include "protocol/Env.h"
#include "protocol/Scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <fstream>
#include <sstream>
#include <thread>

using namespace backlinedsp;
namespace fs = std::filesystem;

namespace
{
/// Fija (o quita, con "") BACKLINEDSP_SCRATCH_DIR y su alias mientras viva, y los restaura.
class ScratchVarGuard
{
public:
    explicit ScratchVarGuard(const fs::path& value, const char* name = "BACKLINEDSP_SCRATCH_DIR")
    {
        for (const char* n : {"BACKLINEDSP_SCRATCH_DIR", "WORKSTAGE_SCRATCH_DIR"})
        {
            saved_.emplace_back(n, getEnvPath(n));
            unsetEnv(n);
        }
        if (!value.empty())
            setEnvPath(name, value); // sin pérdida: los nombres no latinos llegan intactos
    }
    ~ScratchVarGuard()
    {
        for (const auto& [n, v] : saved_)
        {
            if (v.empty())
                unsetEnv(n.c_str());
            else
                setEnvPath(n.c_str(), v);
        }
    }
    ScratchVarGuard(const ScratchVarGuard&) = delete;
    ScratchVarGuard& operator=(const ScratchVarGuard&) = delete;

private:
    std::vector<std::pair<std::string, fs::path>> saved_;
};

bool hasEntryWithPrefix(const fs::path& dir, const std::string& prefix)
{
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().string().rfind(prefix, 0) == 0)
            return true;
    return false;
}
} // namespace

TEST_CASE("ws278 scratch directory without the variable is the system temp folder as always", "[ws278][scratch]")
{
    const ScratchVarGuard none{fs::path()};
    std::string note;
    CHECK(scratchDirectory(&note) == fs::temp_directory_path());
    CHECK(note.empty());
    const testing::ScratchDir other("ws278");
    CHECK(scratchDirectory(&note, other.path()) == other.path()); // la carpeta de siempre del llamador
}

TEST_CASE("ws278 scratch directory uses the variable, creating the folder when it is missing", "[ws278][scratch]")
{
    const testing::ScratchDir arena("ws278");
    const auto wanted = arena.path() / "nueva" / "dentro";
    const ScratchVarGuard guard(wanted);
    REQUIRE_FALSE(fs::exists(wanted));
    std::string note;
    CHECK(scratchDirectory(&note, arena.path()) == wanted);
    CHECK(fs::is_directory(wanted));
    CHECK(note.empty());
    CHECK(scratchDirectory() == wanted); // ya existe: igual
}

TEST_CASE("ws278 scratch directory also reads the legacy alias", "[ws278][scratch]")
{
    const testing::ScratchDir arena("ws278");
    const ScratchVarGuard guard(arena.path(), "WORKSTAGE_SCRATCH_DIR");
    CHECK(scratchDirectory() == arena.path());
}

TEST_CASE("ws278 scratch directory falls back to the usual folder and says so when it cannot create the folder",
          "[ws278][scratch]")
{
    const testing::ScratchDir arena("ws278");
    const auto file = arena.path() / "es-un-archivo";
    std::ofstream(file) << "x";
    const auto impossible = file / "no-se-puede"; // debajo de un archivo
    const ScratchVarGuard guard(impossible);
    std::string note;
    CHECK(scratchDirectory(&note) == fs::temp_directory_path());
    CHECK(note.find("BACKLINEDSP_SCRATCH_DIR") != std::string::npos);
    CHECK_FALSE(fs::exists(impossible));
    CHECK(scratchDirectory(nullptr, arena.path()) == arena.path()); // sin note: línea a stderr, y la caída del llamador
}

TEST_CASE("ws278 selftest creates its work folder under the variable and not in the system temp folder",
          "[ws278][scratch][selftest]")
{
    const testing::ScratchDir arena("ws278");
    const auto scratch = arena.folder("trabajo");
    const ScratchVarGuard guard(scratch);
    const auto sys = testing::testTmpSys(); // la temporal del sistema ya está redirigida a build/ (WS-250)
    std::atomic<bool> stop{false};
    std::atomic<bool> inScratch{false};
    std::atomic<bool> inSystem{false};
    std::thread watcher(
        [&]
        {
            while (!stop)
            {
                if (hasEntryWithPrefix(scratch, "backlinedsp-selftest-"))
                    inScratch = true;
                if (hasEntryWithPrefix(sys, "backlinedsp-selftest-"))
                    inSystem = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    EngineOptions options;
    options.firstPort = testing::testPort();
    options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
    std::ostringstream out;
    const auto code = runSelfTest(options, out);
    stop = true;
    watcher.join();
    INFO(out.str());
    CHECK(code == 0);
    CHECK(inScratch);
    CHECK_FALSE(inSystem);
    CHECK_FALSE(hasEntryWithPrefix(scratch, "backlinedsp-selftest-")); // sólo borra lo que creó él, y lo borró
}

TEST_CASE("ws278 scratch directory keeps names with n-tilde, accents and cyrillic exactly", "[ws278][scratch]")
{
    const testing::ScratchDir arena("ws278");
    // «ñ», «á» e «Иван» en UTF-8, sin depender de la codificación de este archivo fuente.
    const fs::path name(std::u8string(u8"carpeta-\u00f1-\u00e1-\u0418\u0432\u0430\u043d"));
    const auto wanted = arena.path() / name;
    const ScratchVarGuard guard(wanted);
    REQUIRE_FALSE(fs::exists(wanted));
    std::string note;
    const auto used = scratchDirectory(&note);
    CHECK(note.empty()); // sin caída a la temporal
    CHECK(used == wanted);
    CHECK(fs::is_directory(wanted)); // se creó con el nombre exacto
    bool found = false;
    for (const auto& entry : fs::directory_iterator(arena.path()))
        found = found || entry.path().filename() == name;
    CHECK(found);
    CHECK(used.filename() == name);
}

TEST_CASE("ws278 the discovery reserve ignores the scratch variable and keeps the usual folder", "[ws278][scratch]")
{
    const testing::ScratchDir arena("ws278");
    const ScratchVarGuard guard(arena.path());
#if defined(_WIN32)
    const auto saved = getEnvPath("LOCALAPPDATA");
    unsetEnv("LOCALAPPDATA");
    CHECK(defaultDataDirectories().current == fs::temp_directory_path() / "BacklineDSP");
    CHECK(defaultDataDirectories().legacy == fs::temp_directory_path() / "Workstage");
    const auto local = arena.folder("local");
    setEnvPath("LOCALAPPDATA", local);
    CHECK(defaultDataDirectories().current == local / "BacklineDSP");
    if (saved.empty())
        unsetEnv("LOCALAPPDATA");
    else
        setEnvPath("LOCALAPPDATA", saved);
#else
    CHECK(defaultDataDirectories().current.filename() == "BacklineDSP");
    CHECK_FALSE(testing::isInside(defaultDataDirectories().current, arena.path()));
#endif
}
