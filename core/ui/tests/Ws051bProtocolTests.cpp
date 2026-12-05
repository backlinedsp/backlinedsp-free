// WS-051 (b): el informe de diagnóstico desde la UI contra el motor real en proceso (audio simulado, sin dispositivos
// ni ventanas). Guardar con ruta por defecto y explícita, rutas inválidas, el texto del informe y el modo SHOW. Nombres
// de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
std::string readAll(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

constexpr const char* kHeader = "# Informe de diagn"; // el resto lleva tilde; basta el prefijo ASCII
} // namespace

TEST_CASE("ws051b engine: saveDiagnostics without a path writes the default file and reports it", "[ws051b][protocol]")
{
    SimRig rig;
    const auto before = rig.source.diagnostics().seq;
    REQUIRE(rig.source.saveDiagnostics(std::nullopt) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.diagnostics().seq != before; }));

    const auto& d = rig.source.diagnostics();
    REQUIRE(d.ok);
    CHECK(d.kind == DiagnosticsState::Kind::Save);
    CHECK(d.format == "markdown");
    CHECK(d.bytes > 100);
    const std::filesystem::path file = std::filesystem::path(d.path);
    CHECK(file.extension() == ".md");
    CHECK(file.filename().string().rfind("backlinedsp-", 0) == 0);
    CHECK(file.parent_path().filename() == "diagnostics");
    REQUIRE(std::filesystem::exists(file));
    CHECK(std::filesystem::file_size(file) == d.bytes);
    CHECK(readAll(file).rfind(kHeader, 0) == 0); // empieza por la cabecera del informe
    CHECK(diagnosticsFolderOf(d.path) == file.parent_path().generic_string());
    CHECK(describeDiagnosticsSaved(d) == "Informe guardado en " + d.path);
}

TEST_CASE("ws051b engine: saveDiagnostics with an absolute path writes exactly there", "[ws051b][protocol]")
{
    SimRig rig;
    const auto target = rig.dataDir.path / "elegido" / "mi-informe.md";
    std::filesystem::create_directories(target.parent_path());
    REQUIRE(rig.source.saveDiagnostics(target.generic_string()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.diagnostics().seq != 0; }));
    const auto& d = rig.source.diagnostics();
    REQUIRE(d.ok);
    CHECK(std::filesystem::equivalent(std::filesystem::path(d.path), target));
    REQUIRE(std::filesystem::exists(target));
    CHECK(readAll(target).rfind(kHeader, 0) == 0);
}

TEST_CASE("ws051b engine: a relative path and an empty path are refused without touching the disk",
          "[ws051b][protocol]")
{
    SimRig rig;
    // La ruta vacía ni se envía: la fuente la rechaza en local.
    CHECK(rig.source.saveDiagnostics(std::string{}) == CommandResult::Invalid);
    CHECK(rig.source.diagnostics().seq == 0);

    // La ruta relativa viaja y el motor la rechaza con protocol.badMessage.
    REQUIRE(rig.source.saveDiagnostics(std::string("relativa/informe.md")) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.diagnostics().seq != 0; }));
    const auto& d = rig.source.diagnostics();
    CHECK_FALSE(d.ok);
    CHECK(d.kind == DiagnosticsState::Kind::Save);
    CHECK_FALSE(d.error.empty());
    CHECK(describeDiagnosticsFailure(d).rfind("No se pudo exportar el informe: ", 0) == 0);
    const auto* outcome = rig.outcomeOf("diagnostics.save");
    REQUIRE(outcome != nullptr);
    CHECK(outcome->errorCode == "protocol.badMessage");
    CHECK_FALSE(std::filesystem::exists(std::filesystem::path("relativa") / "informe.md"));
}

TEST_CASE("ws051b engine: diagnosticsReport returns the Markdown text and works in SHOW mode", "[ws051b][protocol]")
{
    SimRig rig;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));

    REQUIRE(rig.source.diagnosticsReport() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.diagnostics().seq != 0; }));
    const auto d = rig.source.diagnostics();
    REQUIRE(d.ok);
    CHECK(d.kind == DiagnosticsState::Kind::Report);
    CHECK(d.text.rfind(kHeader, 0) == 0);
    CHECK(d.text.find("Generado por BacklineDSP") != std::string::npos);

    // Guardar también vale en SHOW y no lo bloquea la fuente.
    REQUIRE(rig.source.saveDiagnostics(std::nullopt) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.diagnostics().seq == d.seq + 1; }));
    CHECK(rig.source.diagnostics().ok);
    CHECK(rig.source.state().showMode);
}

TEST_CASE("ws051b engine: the listener learns about the answer through RackChange::diagnostics", "[ws051b][protocol]")
{
    SimRig rig;
    int notified = 0;
    rig.source.setListener([&](const RackChange& change) { notified += change.diagnostics ? 1 : 0; });
    REQUIRE(rig.source.diagnosticsReport() == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return notified > 0; }));
    CHECK(notified == 1);
}
