// WS-261 (parte c de WS-190): lo que la edición Free ya no tiene al llevarse «Procesos» a la Pro, comprobado sin JUCE
// ni ventanas: ninguna fila del historial lleva la frase «Entonces trabajaban más…», la paleta sin extensiones no
// ofrece «Procesos del equipo» y las fuentes de core/ui no contienen la presentación de «Procesos» ni la línea sobre la
// Pro (esa frase la aporta free/app). La MEDIDA (los tipos de la respuesta de `system.processes`) se queda en core
// (ADR-0015, D3). Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/ProcessesModel.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifndef BACKLINEDSP_SOURCE_ROOT
#define BACKLINEDSP_SOURCE_ROOT ""
#endif

using namespace backlinedsp::ui;

namespace
{
CutEntry cutWith(std::uint64_t seq, CutKind kind, std::vector<CutProcess> top)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.valueMs = 20.0;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    e.topProcesses = std::move(top);
    return e;
}

std::string slurp(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
} // namespace

TEST_CASE("ws261 free history: no row of the history carries the processes phrase, even with topProcesses",
          "[ws261][history]")
{
    CutEntry reset;
    reset.seq = 1;
    reset.type = CutEntryType::Reset;
    reset.wallTime = "2026-11-12T21:04:10.000+01:00";
    const std::vector<CutEntry> entries = {reset, cutWith(2, CutKind::Startup, {{"programa-a.exe", 50.0}}),
                                           cutWith(3, CutKind::Late, {{"programa-a.exe", 28.0}}),
                                           cutWith(4, CutKind::Overload, {})};
    const auto rows = cuts::historyRows(entries, cuts::HistoryFilter::All, false);
    REQUIRE(rows.size() == 4);
    for (const auto& row : rows)
    {
        INFO(row.seq);
        CHECK(row.extension.empty()); // lo rellena el panel con `UiExtension::cutDetail`: sin extensiones, nada
        CHECK(row.detail.find("Entonces trabajaban") == std::string::npos);
        CHECK(row.detail.find("Procesos") == std::string::npos);
        CHECK(row.text.find("Procesos") == std::string::npos);
    }
}

TEST_CASE("ws261 free palette: without extensions Procesos del equipo is not offered, with or without SHOW",
          "[ws261][palette]")
{
    for (const bool show : {false, true})
        for (const bool connected : {false, true})
        {
            RackState state;
            state.showMode = show;
            const auto list = buildPaletteCommands(state, connected, KeyMap::defaults(), false, 0, false, {});
            CHECK(std::none_of(list.begin(), list.end(),
                               [](const auto& c) { return c.action == PaletteAction::Extension; }));
            CHECK(std::none_of(list.begin(), list.end(),
                               [](const auto& c) { return c.title.find("Procesos") != std::string::npos; }));
            CHECK(filterPaletteCommands(list, "procesos").empty());
            CHECK(filterPaletteCommands(list, "rendimiento").empty());
        }
}

TEST_CASE("ws261 core keeps only the measure of processes: the types and the protocol key", "[ws261][model]")
{
    // La medida se queda en core: la respuesta de `system.processes` y la cadena de `sort`.
    ProcessesSnapshot snapshot;
    snapshot.processes.push_back({"programa-a.exe", 1, 12.0, 100.0, false});
    CHECK(snapshot.processes.size() == 1);
    CHECK(std::string(procs::sortKey(ProcessSort::Cpu)) == "cpu");
    CHECK(std::string(procs::sortKey(ProcessSort::Memory)) == "memory");
}

TEST_CASE("ws261 structure: core/ui sources do not contain the Procesos presentation nor the line about the Pro",
          "[ws261][structure]")
{
    const std::filesystem::path root = BACKLINEDSP_SOURCE_ROOT;
    if (root.empty())
    {
        FAIL("BACKLINEDSP_SOURCE_ROOT no está definido: la prueba estructural no puede pasar en vacío");
    }
    // Lo que se llevó la Pro (pestaña, ayuda, frase del corte) y la línea que aporta free/app (D5): core no la
    // contiene.
    const char* forbidden[] = {"Procesos del equipo (CPU y memoria)",
                               "Programas del equipo que más trabajan",
                               "Entonces trabajaban",
                               "procesos.pestana",
                               "procesos.lista",
                               "procesos.orden",
                               "procesos.coincide",
                               "procesos.backlinedsp",
                               "procesos.comocerrar",
                               "procesos.copiarnombre",
                               "Cómo cerrarlo",
                               "Copiar nombre",
                               "coincidió con",
                               "Existe BacklineDSP Pro",
                               "cutProcessesDetail",
                               "ProcessesTabView"};
    std::size_t scanned = 0;
    for (const auto* dir : {"core/ui/src", "core/ui/include", "free/app"})
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root / dir))
        {
            if (!entry.is_regular_file())
                continue;
            const auto ext = entry.path().extension().string();
            if (ext != ".cpp" && ext != ".h" && ext != ".mm")
                continue;
            const auto text = slurp(entry.path());
            REQUIRE_FALSE(text.empty());
            ++scanned;
            for (const auto* word : forbidden)
            {
                // free/app aporta la línea sobre la Pro (y sólo ella): EditionNote.h la contiene a propósito.
                if (std::string(word) == "Existe BacklineDSP Pro" && entry.path().filename() == "EditionNote.h")
                    continue;
                INFO(entry.path().string() << " contiene «" << word << "»");
                CHECK(text.find(word) == std::string::npos);
            }
        }
    CHECK(scanned > 50);
}
