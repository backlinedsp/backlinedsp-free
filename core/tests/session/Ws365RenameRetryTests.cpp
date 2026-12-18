// Tests de WS-365: renombrado con reintento acotado del guardado atómico. La función de renombrado, la espera y la
// clasificación del error se inyectan: no hay esperas reales ni dependencia de la plataforma. Nombres de TEST_CASE en
// ASCII.

#include "TestTmp.h"
#include "session/AtomicFile.h"
#include "session/RenameRetry.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace backlinedsp::session_detail;
using std::chrono::milliseconds;

namespace
{
const std::error_code transientError(5, std::generic_category());
const std::error_code otherError(2, std::generic_category());

struct Fake
{
    int calls = 0;
    int failTimes = 0; // las primeras `failTimes` llamadas fallan con `error`
    std::error_code error = transientError;
    std::vector<milliseconds> sleeps;

    RenameRetryHooks hooks()
    {
        RenameRetryHooks h;
        h.rename = [this](const fs::path&, const fs::path&, std::error_code& ec)
        {
            ++calls;
            ec = calls <= failTimes ? error : std::error_code{};
        };
        h.sleep = [this](milliseconds m) { sleeps.push_back(m); };
        h.isTransient = [](const std::error_code& ec) { return ec == transientError; };
        return h;
    }
};

milliseconds total(const std::vector<milliseconds>& v)
{
    return std::accumulate(v.begin(), v.end(), milliseconds(0));
}
} // namespace

TEST_CASE("ws365 rename works the first time without waiting", "[ws365][session]")
{
    Fake fake;
    std::error_code ec;
    renameWithRetry("a.tmp", "a", ec, fake.hooks());
    CHECK_FALSE(ec);
    CHECK(fake.calls == 1);
    CHECK(fake.sleeps.empty());
}

TEST_CASE("ws365 a transient error is retried until it works", "[ws365][session]")
{
    Fake fake;
    fake.failTimes = 3;
    std::error_code ec;
    renameWithRetry("a.tmp", "a", ec, fake.hooks());
    CHECK_FALSE(ec);
    CHECK(fake.calls == 4);
    CHECK(fake.sleeps.size() == 3);
}

TEST_CASE("ws365 when retries run out the last error is returned and the wait is bounded", "[ws365][session]")
{
    Fake fake;
    fake.failTimes = 1000;
    std::error_code ec;
    renameWithRetry("a.tmp", "a", ec, fake.hooks());
    CHECK(ec == transientError);
    CHECK(fake.calls == 6);                         // 1 intento + 5 reintentos
    CHECK(total(fake.sleeps) <= milliseconds(200)); // peor caso anotado: 150 ms
    CHECK(total(fake.sleeps) == milliseconds(150));
}

TEST_CASE("ws365 a non transient error fails at once", "[ws365][session]")
{
    Fake fake;
    fake.failTimes = 1000;
    fake.error = otherError;
    std::error_code ec;
    renameWithRetry("a.tmp", "a", ec, fake.hooks());
    CHECK(ec == otherError);
    CHECK(fake.calls == 1);
    CHECK(fake.sleeps.empty());
}

TEST_CASE("ws365 classification of transient errors depends on the platform", "[ws365][session]")
{
#ifdef _WIN32
    CHECK(isTransientRenameError(std::error_code(5, std::system_category())));
    CHECK(isTransientRenameError(std::error_code(32, std::system_category())));
    CHECK_FALSE(isTransientRenameError(std::error_code(2, std::system_category())));  // archivo no encontrado
    CHECK_FALSE(isTransientRenameError(std::error_code(80, std::system_category()))); // el destino ya existe
    CHECK_FALSE(isTransientRenameError(std::error_code()));
#else
    CHECK_FALSE(isTransientRenameError(std::error_code(5, std::system_category())));
    CHECK_FALSE(isTransientRenameError(std::error_code(13, std::system_category())));
#endif
}

TEST_CASE("ws365 real rename replaces the target and a missing source fails without retry", "[ws365][session]")
{
    const backlinedsp::testing::ScratchDir dir("ws365");
    const auto from = dir.path() / "a.tmp";
    const auto to = dir.path() / "a";
    {
        std::ofstream(to) << "viejo";
        std::ofstream(from) << "nuevo";
    }
    std::error_code ec;
    renameWithRetry(from, to, ec);
    CHECK_FALSE(ec);
    std::ostringstream text;
    text << std::ifstream(to).rdbuf();
    CHECK(text.str() == "nuevo");
    CHECK_FALSE(fs::exists(from));

    const auto start = std::chrono::steady_clock::now();
    renameWithRetry(from, to, ec); // el origen ya no existe: error no transitorio
    CHECK(ec);
    CHECK(std::chrono::steady_clock::now() - start < milliseconds(100));
}

TEST_CASE("ws365 atomic write keeps working through the helper", "[ws365][session]")
{
    const backlinedsp::testing::ScratchDir dir("ws365w");
    const auto file = dir.path() / "s.backline";
    CHECK(writeFileAtomic(file, "uno", false).ok);
    CHECK(writeFileAtomic(file, "dos", false).ok);
    std::ostringstream text;
    text << std::ifstream(file).rdbuf();
    CHECK(text.str() == "dos");
    CHECK_FALSE(fs::exists(tempPathFor(file)));
}

#if defined(_WIN32)
namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Abre `file` para leer sin FILE_SHARE_DELETE: mientras esté abierto, renombrar encima falla con el error 5 o 32.
HANDLE holdWithoutShareDelete(const fs::path& file)
{
    return CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool anyTmpIn(const fs::path& dir)
{
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().extension() == ".tmp")
            return true;
    return false;
}
} // namespace

TEST_CASE("ws365 atomic write with a target held open keeps the old content and leaves no tmp", "[ws365][session]")
{
    const backlinedsp::testing::ScratchDir dir("ws365held");
    const auto file = dir.path() / "s.backline";
    REQUIRE(writeFileAtomic(file, "A", false).ok);

    const HANDLE held = holdWithoutShareDelete(file);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    const auto start = std::chrono::steady_clock::now();
    const auto result = writeFileAtomic(file, "B", false);
    const auto elapsed = std::chrono::steady_clock::now() - start;

    CHECK_FALSE(result.ok);
    CHECK(result.causeCode == "io.renameFailed");
    CHECK(elapsed < std::chrono::seconds(2)); // peor caso de espera: 150 ms
    CHECK(readAll(file) == "A");              // el destino anterior, intacto
    CHECK_FALSE(anyTmpIn(dir.path()));        // y sin temporal huérfano

    CloseHandle(held);
    CHECK(writeFileAtomic(file, "B", false).ok);
    CHECK(readAll(file) == "B");
    CHECK_FALSE(anyTmpIn(dir.path()));
}

TEST_CASE("ws365 atomic write succeeds when the other process lets go within the retry window", "[ws365][session]")
{
    const backlinedsp::testing::ScratchDir dir("ws365late");
    const auto file = dir.path() / "s.backline";
    REQUIRE(writeFileAtomic(file, "A", false).ok);

    const HANDLE held = holdWithoutShareDelete(file);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    std::thread closer(
        [held]
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            CloseHandle(held);
        });
    const auto result = writeFileAtomic(file, "B", false);
    closer.join();

    CHECK(result.ok);
    CHECK(readAll(file) == "B");
    CHECK_FALSE(anyTmpIn(dir.path()));
}
#endif
