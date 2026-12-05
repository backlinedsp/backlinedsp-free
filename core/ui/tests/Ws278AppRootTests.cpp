// WS-278: rutas de `--selftest-app` (AppRoot) sin lanzar la app ni abrir ventanas: función pura y conversiones JUCE <->
// fs::path.
#include "TestTmp.h"
#include "backlinedsp/ui/AppRoot.h"
#include "protocol/Env.h"
#include "protocol/PathText.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
class ScratchVar
{
public:
    explicit ScratchVar(const fs::path& value)
    {
        for (const char* n : {"BACKLINEDSP_SCRATCH_DIR", "WORKSTAGE_SCRATCH_DIR"})
        {
            saved_.emplace_back(n, getEnvPath(n));
            unsetEnv(n);
        }
        if (!value.empty())
            setEnvPath("BACKLINEDSP_SCRATCH_DIR", value);
    }
    ~ScratchVar()
    {
        for (const auto& [n, v] : saved_)
        {
            if (v.empty())
                unsetEnv(n.c_str());
            else
                setEnvPath(n.c_str(), v);
        }
    }
    ScratchVar(const ScratchVar&) = delete;
    ScratchVar& operator=(const ScratchVar&) = delete;

private:
    std::vector<std::pair<std::string, fs::path>> saved_;
};

fs::path unicodeName()
{
    // «ñ», «á» e «Иван» (UTF-8, sin depender de la codificación del archivo fuente).
    return fs::path(std::u8string(u8"carpeta-\u00f1-\u00e1-\u0418\u0432\u0430\u043d"));
}
} // namespace

TEST_CASE("ws278 app selftest base is the usual temp folder without the variable", "[ws278][approot]")
{
    const ScratchVar none{fs::path()};
    const backlinedsp::testing::ScratchDir arena("ws278app");
    const auto usual = arena.path() / "la-de-siempre"; // lo que pasa el llamador (la temporal de JUCE)
    CHECK(selfTestBaseDirectory(usual) == usual);
}

TEST_CASE("ws278 app selftest base follows the variable, also with non-latin names", "[ws278][approot]")
{
    const backlinedsp::testing::ScratchDir arena("ws278app");
    const auto wanted = arena.path() / unicodeName();
    const ScratchVar var(wanted);
    const auto usual = arena.path() / "la-de-siempre";
    CHECK(selfTestBaseDirectory(usual) == wanted);
    CHECK(fs::is_directory(wanted));
}

TEST_CASE("ws278 juce file and fs path convert both ways without loss", "[ws278][approot]")
{
    const backlinedsp::testing::ScratchDir arena("ws278app");
    for (const auto& name : {fs::path("simple"), unicodeName(), fs::path(std::u8string(u8"\u00e1\u00f1")),
                             fs::path(std::u8string(u8"\u0418\u0432\u0430\u043d"))})
    {
        const auto original = arena.path() / name;
        const auto file = juceFileFromPath(original);
        CHECK(file.getFileName().toStdString() == pathToUtf8(name));
        CHECK(pathFromJuceFile(file) == original);
        CHECK(juceFileFromPath(pathFromJuceFile(file)).getFullPathName() == file.getFullPathName());
        REQUIRE(file.createDirectory().wasOk()); // JUCE crea la carpeta con el nombre exacto
        CHECK(fs::is_directory(original));
    }
}
