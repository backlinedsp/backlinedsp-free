// WS-145: «cue» en todos los textos visibles en lugar de «snapshot». Lógica pura (sin JUCE).
// Nombres de TEST_CASE sólo ASCII.
//
// Decisión del proyecto (2026-11-11): «cue» en toda la interfaz. Protocolo (`snapshot.*`), direcciones OSC, claves de
// sesión, nombres de clase y de archivo no cambian.

#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <regex>
#include <string>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Literales de cadena de una línea de C++ (sin los de un comentario `//` final ni los de un `#include`). Entiende
/// escapes y comillas de carácter; no entiende cadenas crudas (R"(...)"), que no se usan en los textos de la UI.
std::vector<std::string> literalsOf(const std::string& line)
{
    std::vector<std::string> out;
    const auto first = line.find_first_not_of(" \t");
    if (first == std::string::npos)
        return out;
    if (line.compare(first, 2, "//") == 0 || line.compare(first, 2, "/*") == 0 || line[first] == '*' ||
        line.compare(first, 8, "#include") == 0)
        return out;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/')
            break;
        if (c == '\'')
        {
            ++i; // comilla de carácter: salta el carácter (y su escape)
            if (i < line.size() && line[i] == '\\')
                ++i;
            ++i;
            continue;
        }
        if (c != '"')
            continue;
        std::string lit;
        for (++i; i < line.size() && line[i] != '"'; ++i)
        {
            if (line[i] == '\\' && i + 1 < line.size())
            {
                lit += line[i];
                ++i;
            }
            lit += line[i];
        }
        out.push_back(lit);
    }
    return out;
}

/// Un literal es sospechoso si dice «snapshot» (en cualquier forma) o la abreviatura «Snap» como palabra.
bool isSuspect(const std::string& lit)
{
    static const std::regex snap(R"(\bSnap\b)");
    return lower(lit).find("snapshot") != std::string::npos || std::regex_search(lit, snap);
}

struct Whitelisted
{
    const char* file;
    const char* literal;
    const char* reason;
};

// Lista blanca explícita: cada literal con «snapshot» que NO es texto de la interfaz, con su archivo y su razón. No hay
// regla general de «identificador»: una palabra suelta en minúscula también se justifica aquí. Una entrada sin uso hace
// fallar el test (se quita).
const std::vector<Whitelisted> kAppWhitelist = {
    {"IconData.h", "snapshots", "clave del icono de Cues (identificador de icono, no se pinta)"},
    {"MappingLogic.cpp", "/ws/snapshot/recall", "dirección OSC que el usuario configura en su consola: no cambia"},
    {"MappingLogic.cpp", "/ws/snapshot/step", "dirección OSC que el usuario configura en su consola: no cambia"},
    {"ModeNav.cpp", "snapshots", "alias de comando `view:snapshots` (compatibilidad de la consola y de las capturas)"},
    {"PaletteLogic.cpp", "paso de snapshot",
     "alias de búsqueda no visible de «Cue anterior/siguiente» (PaletteCommand::alias; decisión del proyecto "
     "2026-11-11)"},
    {"PaletteLogic.cpp", "snapshot",
     "alias de búsqueda no visible de «Recall cue <nombre>» (PaletteCommand::alias; decisión del proyecto 2026-11-11)"},
    {"RackView.cpp", " snapshots)",
     "respuesta del comando de consola `snapshot:save` (protocolo de la consola, no UI); decisión del proyecto "
     "2026-11-11"},
    {"RackView.cpp", "snapshot", "nombre del comando de consola `snapshot:...` (identificador)"},
    {"RackView.cpp", "snapshots", "parte de `view:snapshots`, comando de consola (identificador)"},
    {"StateProjection.cpp", "activeSnapshot", "clave del estado del protocolo y de la sesión"},
    {"StateProjection.cpp", "recallSnapshot", "tipo de acción del protocolo (`control.binding`)"},
    {"StateProjection.cpp", "stepSnapshot", "tipo de acción del protocolo (`control.binding`)"},
    {"StateProjection.cpp", "snapshot", "campo `snapshot` de la acción del protocolo"},
    {"StateProjection.cpp", "snapshotOrder", "clave del estado del protocolo"},
    {"StateProjection.cpp", "snapshots", "clave del estado del protocolo"},
};

/// Recorre los .cpp/.h de `dir` y devuelve los literales sospechosos que no están en la lista blanca.
std::vector<std::string> offendersIn(const std::filesystem::path& dir, std::map<std::string, int>& used, int& scanned)
{
    namespace fs = std::filesystem;
    std::vector<std::string> bad;
    if (!fs::exists(dir))
        return bad;
    for (const auto& entry : fs::recursive_directory_iterator(dir))
    {
        const auto ext = entry.path().extension().string();
        if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h"))
            continue;
        ++scanned;
        const auto name = entry.path().filename().string();
        std::ifstream in(entry.path());
        int n = 0;
        for (std::string line; std::getline(in, line);)
        {
            ++n;
            for (const auto& lit : literalsOf(line))
            {
                if (!isSuspect(lit))
                    continue;
                const auto it = std::find_if(kAppWhitelist.begin(), kAppWhitelist.end(),
                                             [&](const Whitelisted& w) { return name == w.file && lit == w.literal; });
                if (it != kAppWhitelist.end())
                {
                    ++used[name + "|" + lit];
                    continue;
                }
                bad.push_back(name + ":" + std::to_string(n) + " \"" + lit + "\"");
            }
        }
    }
    return bad;
}
} // namespace

// CA1: ninguna cadena visible de la app (core/ui/src e include y las apps de cada edición) contiene «snapshot» ni
// «Snap», salvo la lista blanca explícita.
TEST_CASE("ws145 source: no visible app string says snapshot", "[ws145][source]")
{
#ifdef BACKLINEDSP_UI_SOURCES_DIR
    namespace fs = std::filesystem;
    std::map<std::string, int> used;
    int scanned = 0;
    const fs::path ui(BACKLINEDSP_UI_SOURCES_DIR);
    for (const auto& dir : {ui / "src", ui / "include", ui / ".." / ".." / "free", ui / ".." / ".." / "pro"})
        for (const auto& o : offendersIn(dir, used, scanned))
            FAIL_CHECK("texto con «snapshot» o «Snap» (usar «cue»): " << o);
    CHECK(scanned > 80);
    for (const auto& w : kAppWhitelist)
    {
        CHECK(std::string(w.reason).size() > 10);
        INFO(w.file << " " << w.literal);
        CHECK(used.count(std::string(w.file) + "|" + w.literal) == 1); // entrada sin uso: se quita de la lista
    }
#else
    SUCCEED("sin BACKLINEDSP_UI_SOURCES_DIR");
#endif
}

// El detector de CA1 no deja pasar las formas que ya se colaron: minúscula suelta, con dos puntos y «Snap N».
TEST_CASE("ws145 source: the detector flags lowercase, colon and Snap forms", "[ws145][source]")
{
    for (const char* bad :
         {"snapshot", "snapshot:", "Snapshot", "Snapshots (3)", "Snap 12: Canci", "Snap", "Sin snapshot"})
        CHECK(isSuspect(bad));
    for (const char* ok : {"Cue 4", "Recall cue ", "snap", "Snapping", "Cues (3)"})
        CHECK_FALSE(isSuspect(ok));
    CHECK(literalsOf(R"(addCommand(out, "snapshot:", "Snap 3"); // "Snapshot" en un comentario)") ==
          std::vector<std::string>{"snapshot:", "Snap 3"});
}

// Los textos que genera la lógica pura dicen «cue».
TEST_CASE("ws145 logic: texts generated by the logic say cue", "[ws145][logic]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    const auto& st = engine->state();
    CHECK(snapshotCountText(st).rfind("Cues (", 0) == 0);
    CHECK(nextSnapshotName(st).rfind("Cue ", 0) == 0);
    CHECK(snapshotText(st).rfind("Cue ", 0) == 0);
    // «Cue N: nombre», pero con el nombre por defecto («Cue N») sólo «Cue N», sin repetirlo.
    CHECK(cueLabel(4, "Cue 4") == "Cue 4");
    CHECK(cueLabel(4, "Estribillo") == "Cue 4: Estribillo");
    CHECK(cueLabel(4, "Cue 5") == "Cue 4: Cue 5");
    CHECK(cueLabel(4, "Snapshot 4") == "Cue 4: Snapshot 4"); // nombre guardado de una beta: no se toca
    CHECK(cueLabel(12, "Cue 1") == "Cue 12: Cue 1");
}

// CA2: una sesión guardada con el formato anterior (claves `snapshots`, `activeSnapshot`; nombres «Snapshot N» de las
// betas) se lee con sus nombres originales: sólo los cues nuevos se llaman «Cue N».
TEST_CASE("ws145 session: saved snapshots keep their original names and only new ones are Cue N", "[ws145][session]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    REQUIRE_FALSE(engine->state().snapshots.empty());
    CHECK(engine->state().snapshots.front().name == "Canci\xC3\xB3n 1 - balada"); // fixture session-v1-example.backline

    // Un nombre por defecto de una beta anterior sigue tal cual (es un dato del usuario, no se migra)...
    REQUIRE(engine->renameSnapshot(engine->state().snapshots.back().id, "Snapshot 7") == CommandResult::Ok);
    CHECK(engine->state().snapshots.back().name == "Snapshot 7");
    // ...y el nuevo usa «Cue N» sin repetir ninguno existente.
    const auto before = engine->state().snapshots.size();
    REQUIRE(engine->saveSnapshot("") == CommandResult::Ok);
    REQUIRE(engine->state().snapshots.size() == before + 1);
    CHECK(engine->state().snapshots.back().name == "Cue " + std::to_string(before + 1));
    CHECK(engine->state().snapshots[before - 1].name == "Snapshot 7");
}
