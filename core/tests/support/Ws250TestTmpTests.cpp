// WS-250 (a): los temporales de los tests viven dentro de build/<preset>/t.
#include "TestTmp.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_core/juce_core.h>

#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace backlinedsp::testing;

namespace
{
/// Cambia una variable de entorno durante un bloque y la restaura (vacía = quitarla).
class EnvGuard
{
public:
    EnvGuard(const char* name, const std::string& value) : name_(name)
    {
        if (const char* old = std::getenv(name))
        {
            had_ = true;
            old_ = old;
        }
        set(value);
    }
    ~EnvGuard()
    {
        set(had_ ? old_ : std::string());
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

private:
    void set(const std::string& value) const
    {
#ifdef _WIN32
        _putenv_s(name_, value.c_str()); // valor vacío = variable eliminada
#else
        if (value.empty())
            unsetenv(name_);
        else
            setenv(name_, value.c_str(), 1);
#endif
    }
    const char* name_;
    bool had_ = false;
    std::string old_;
};

std::string readFirstLine(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
        line.pop_back();
    return line;
}
} // namespace

TEST_CASE("ws250 test processes use a temp folder inside the build tree", "[ws250][tmp]")
{
    const fs::path root(BACKLINEDSP_TEST_TMP_ROOT);
    CHECK(isInside(fs::temp_directory_path(), root));
    CHECK(isInside(testTmpSys(), root));
#ifdef _WIN32
    const fs::path juceTemp(juce::File::getSpecialLocation(juce::File::tempDirectory).getFullPathName().toStdString());
    CHECK(isInside(juceTemp, root));
#endif
    CHECK_FALSE(isInside(fs::path(BACKLINEDSP_SOURCE_ROOT).parent_path(), root));
}

TEST_CASE("ws250 scratch dirs are unique, created and removed only by their owner", "[ws250][tmp]")
{
    const auto root = testTmpRoot();
    const auto sibling = root / "ws250-hermana-de-otro-test";
    fs::create_directories(sibling);
    std::ofstream(sibling / "dato.txt") << "no me toques";

    fs::path first;
    fs::path second;
    {
        ScratchDir a("ws250");
        ScratchDir b("ws250");
        first = a.path();
        second = b.path();
        CHECK(first != second);
        CHECK(fs::is_directory(first));
        CHECK(fs::is_directory(second));
        CHECK(isInside(first, root));
        const auto sub = a.folder("datos");
        CHECK(fs::is_directory(sub));
        std::ofstream(sub / "x.txt") << "x";
    }
    CHECK_FALSE(fs::exists(first));
    CHECK_FALSE(fs::exists(second));
    CHECK(fs::is_directory(root));
    CHECK(fs::is_directory(testTmpSys()));
    CHECK(fs::exists(sibling / "dato.txt"));
    fs::remove_all(sibling); // sólo la que creó este test, dentro de build/
}

TEST_CASE("ws250 a test temp root outside the repository is rejected", "[ws250][tmp]")
{
    const fs::path fallback(BACKLINEDSP_TEST_TMP_ROOT);
    const auto outside = (fs::path(BACKLINEDSP_SOURCE_ROOT).parent_path() / "fuera-del-repositorio-ws250").string();
    {
        EnvGuard guard("BACKLINEDSP_TEST_TMP", outside);
        CHECK(testTmpRoot() == fallback);
    }
    {
        const auto inside = (fs::path(BACKLINEDSP_SOURCE_ROOT) / "build" / "tmp-ws250-otra-raiz").string();
        EnvGuard guard("BACKLINEDSP_TEST_TMP", inside);
        CHECK(testTmpRoot() == fs::path(inside));
    }
    CHECK(testTmpRoot() == fallback);
}

TEST_CASE("ws250 child processes inherit the redirected temp folder", "[ws250][tmp]")
{
    ScratchDir scratch("ws250-hijo");
    const auto out = scratch.path() / "tmp-del-hijo.txt";
#ifdef _WIN32
    const std::string command = "echo %TMP%>\"" + out.string() + "\"";
#else
    const std::string command = "printf '%s' \"$TMPDIR\" > \"" + out.string() + "\"";
#endif
    REQUIRE(std::system(command.c_str()) == 0);
    const auto childTmp = readFirstLine(out);
    REQUIRE_FALSE(childTmp.empty());
    CHECK(isInside(fs::path(childTmp), fs::path(BACKLINEDSP_TEST_TMP_ROOT)));
}

TEST_CASE("ws250 scratch dir rejects labels that could leave the root and creates nothing", "[ws250][tmp]")
{
    const auto root = testTmpRoot();
    const auto before = [&]
    {
        std::size_t n = 0;
        std::error_code ec;
        for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
            ++n;
        return n;
    };
    const auto count = before();
    for (const char* bad : {"", ".", "..", "../fuera", "a/b", "a\\b", "/abs", "C:", "C:\\x", "..\\..", "a b", "x:y"})
    {
        const std::string tag(bad);
        CAPTURE(tag);
        CHECK_FALSE(isValidScratchTag(tag));
        CHECK_THROWS_AS(ScratchDir(tag), std::invalid_argument);
    }
    CHECK(isValidScratchTag("ws039c-nolink"));
    CHECK(isValidScratchTag("ws250.a_b"));
    CHECK(before() == count); // no se creó nada
    ScratchDir ok("ws250");
    CHECK_THROWS_AS(ok.folder("../fuera"), std::invalid_argument);
    CHECK_THROWS_AS(ok.folder("a/../../fuera"), std::invalid_argument);
    CHECK_THROWS_AS(ok.folder(""), std::invalid_argument);
    CHECK_THROWS_AS(ok.folder(fs::absolute("/").string()), std::invalid_argument);
    CHECK_NOTHROW(ok.folder("a/b"));
}

TEST_CASE("ws250 removal only touches folders strictly inside the root", "[ws250][tmp]")
{
    ScratchDir arena("ws250-arena"); // todo lo de este test vive aquí, dentro de build/
    const auto root = arena.folder("raiz");
    const auto outside = arena.folder("fuera");
    std::ofstream(outside / "dato.txt") << "no me toques";
    const auto inside = root / "dentro";
    fs::create_directories(inside);

    CHECK_FALSE(removeInsideRoot(outside, root));               // hermana de la raíz
    CHECK_FALSE(removeInsideRoot(root, root));                  // la propia raíz
    CHECK_FALSE(removeInsideRoot(root / ".." / "fuera", root)); // con «..»
    CHECK_FALSE(removeInsideRoot(arena.path(), root));          // un padre de la raíz
    CHECK_FALSE(removeInsideRoot(fs::path(), root));
    CHECK(fs::exists(outside / "dato.txt"));
    CHECK(fs::is_directory(root));

    std::error_code ec;
    const auto link = root / "enlace";
    fs::create_directory_symlink(outside, link, ec);
    if (!ec) // Windows sin permiso de enlaces simbólicos: se omite esta parte
    {
        CHECK_FALSE(removeInsideRoot(link, root)); // el enlace sale de la raíz: se rechaza
        CHECK(fs::exists(outside / "dato.txt"));
    }

    CHECK(removeInsideRoot(inside, root)); // lo legítimo sí
    CHECK_FALSE(fs::exists(inside));
    CHECK(fs::is_directory(root));
}
