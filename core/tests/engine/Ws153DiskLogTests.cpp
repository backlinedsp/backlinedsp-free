// WS-153 (QA): el registro de cortes en disco (XrunDiskLog) nunca crece sin límite aunque no se pueda rotar: con un
// destino ocupado se vacía (y lo dice en su primera línea); con el archivo abierto por otro programa sin compartir
// (Windows) el lote no se escribe y append() devuelve false. Carpeta temporal propia; sin ventanas. Nombres en ASCII.

#include "../protocol/ProtocolTestSupport.h"
#include "engine/XrunHistory.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace backlinedsp;
namespace fs = std::filesystem;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws153 disk log: when rotation is blocked the log is emptied instead of growing", "[engine][xruns][ws153]")
{
    testing::DataDirGuard dir;
    const auto logs = dir.path / "logs";
    fs::create_directories(logs / "audio-cuts.1.log"); // destino de la rotación ocupado: una carpeta con contenido
    std::ofstream(logs / "audio-cuts.1.log" / "no-borrar.txt") << "x";
    XrunDiskLog log(logs, 1024, 1);
    const std::string line(100, 'x');
    for (int batch = 0; batch < 40; ++batch)
        REQUIRE(log.append({line + std::to_string(batch), line}));
    // Sin rotación posible el archivo no pasa del tope más un lote y se vació varias veces.
    CHECK(fs::file_size(log.file()) < 1024 + 2 * 110 + 200);
    CHECK(log.truncations() >= 5);
    const auto text = readAll(log.file());
    CHECK(text.rfind("# registro vaciado: no se pudo rotar audio-cuts.log", 0) == 0);
    CHECK(text.find(line + "39") != std::string::npos);
    CHECK(fs::exists(logs / "audio-cuts.1.log" / "no-borrar.txt")); // el destino ocupado no se toca
}

TEST_CASE("ws153 disk log: a log held open without sharing is neither rotated nor written past the cap",
          "[engine][xruns][ws153]")
{
#if defined(_WIN32)
    testing::DataDirGuard dir;
    const auto logs = dir.path / "logs";
    XrunDiskLog log(logs, 1024, 2);
    const std::string line(200, 'y');
    for (int batch = 0; batch < 6; ++batch) // pasa del tope sin rotar todavía (rota antes de escribir)
        REQUIRE(log.append({line}));
    const auto before = fs::file_size(log.file());
    REQUIRE(before >= 1024);
    // Otro programa lo abre sin compartir (ni lectura, ni escritura, ni borrado).
    HANDLE locked = CreateFileW(log.file().wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(locked != INVALID_HANDLE_VALUE);
    CHECK_FALSE(log.append({line, line, line}));
    CHECK_FALSE(log.append({line}));
    CHECK(fs::file_size(log.file()) == before); // no creció
    CHECK_FALSE(fs::exists(logs / "audio-cuts.1.log"));
    CloseHandle(locked);
    // Liberado, vuelve a rotar y a escribir.
    CHECK(log.append({line}));
    CHECK(fs::exists(logs / "audio-cuts.1.log"));
    CHECK(fs::file_size(log.file()) < 1024);
#else
    SKIP("bloqueo de archivo sin compartir: sólo Windows");
#endif
}
