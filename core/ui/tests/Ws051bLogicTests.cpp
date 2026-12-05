// WS-051 (b): lógica pura del informe de diagnóstico exportable y su simulación en MockEngine. Sin JUCE, sin disco.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(std::filesystem::path(BACKLINEDSP_RACK_FIXTURE), MockScenario::Demo, kReferenceLimits,
                                 engine, error));
    return engine;
}
} // namespace

TEST_CASE("ws051b logic: texts, names and folders are pure and stable", "[ws051b][logic]")
{
    CHECK(diagnosticsPrivacyNotice().find("nombre del equipo y rutas de archivos") != std::string::npos);
    CHECK(diagnosticsExportLabel() == "Exportar informe de diagnóstico");
    CHECK(diagnosticsOpenFolderLabel() == "Abrir carpeta");

    std::tm when{};
    when.tm_year = 2026 - 1900;
    when.tm_mon = 9;
    when.tm_mday = 29;
    when.tm_hour = 7;
    when.tm_min = 5;
    when.tm_sec = 3;
    CHECK(suggestedDiagnosticsFileName(when) == "backlinedsp-20261029-070503.md");
    CHECK(suggestedDiagnosticsFileName(when, true) == "backlinedsp-20261029-070503.json");

    CHECK(diagnosticsFolderOf("C:/Users/x/AppData/Local/BacklineDSP/diagnostics/a.md") ==
          "C:/Users/x/AppData/Local/BacklineDSP/diagnostics");
    CHECK(diagnosticsFolderOf("C:\\Users\\x\\a.md") == "C:\\Users\\x");
    CHECK(diagnosticsFolderOf("/a.md") == "/");
    CHECK(diagnosticsFolderOf("a.md").empty());

    DiagnosticsState failed;
    failed.error = "no hay espacio";
    CHECK(describeDiagnosticsFailure(failed) == "No se pudo exportar el informe: no hay espacio");
    CHECK(describeDiagnosticsFailure(DiagnosticsState{}) == "No se pudo exportar el informe: error desconocido");
}

TEST_CASE("ws051b logic: the engine answers are parsed and bad ones are rejected", "[ws051b][logic]")
{
    DiagnosticsState saved;
    REQUIRE(parseDiagnosticsSaved(R"({"path":"C:/d/x.md","bytes":1234,"format":"markdown"})", saved));
    CHECK(saved.path == "C:/d/x.md");
    CHECK(saved.bytes == 1234);
    CHECK(saved.format == "markdown");
    CHECK_FALSE(parseDiagnosticsSaved(R"({"bytes":1})", saved));
    CHECK_FALSE(parseDiagnosticsSaved("no es json", saved));
    CHECK_FALSE(parseDiagnosticsSaved("[]", saved));

    DiagnosticsState report;
    REQUIRE(parseDiagnosticsReport(R"({"format":"json","text":"{}"})", report));
    CHECK(report.text == "{}");
    CHECK(report.format == "json");
    CHECK_FALSE(parseDiagnosticsReport(R"({"format":"markdown"})", report));
    CHECK_FALSE(parseDiagnosticsReport("", report));
}

TEST_CASE("ws051b logic: MockEngine saves with the default or an explicit path, even in SHOW", "[ws051b][logic]")
{
    auto mock = makeMock();
    mock->setDiagnosticsFolder("C:/datos/diagnostics");
    int notified = 0;
    mock->setListener([&](const RackChange& c) { notified += c.diagnostics ? 1 : 0; });

    CHECK(mock->diagnostics().seq == 0);
    REQUIRE(mock->saveDiagnostics(std::nullopt) == CommandResult::Ok);
    CHECK(mock->diagnostics().seq == 1);
    CHECK(mock->diagnostics().ok);
    CHECK(mock->diagnostics().path == "C:/datos/diagnostics/backlinedsp-20261029-120000.md");
    CHECK(notified == 1);

    REQUIRE(mock->saveDiagnostics(std::string("D:/mio/informe.md")) == CommandResult::Ok);
    CHECK(mock->diagnostics().path == "D:/mio/informe.md");
    CHECK(mock->saveDiagnostics(std::string{}) == CommandResult::Invalid); // ruta vacía: no se envía
    CHECK(mock->diagnostics().seq == 2);
    CHECK(mock->diagnosticsSaveCalls() == std::vector<std::string>{"", "D:/mio/informe.md"});

    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    REQUIRE(mock->saveDiagnostics(std::nullopt) == CommandResult::Ok); // SHOW no lo bloquea
    CHECK(mock->diagnostics().ok);
}

TEST_CASE("ws051b logic: MockEngine can fail once and answer a report", "[ws051b][logic]")
{
    auto mock = makeMock();
    mock->failNextDiagnostics("No se pudo escribir el archivo");
    REQUIRE(mock->saveDiagnostics(std::nullopt) == CommandResult::Ok);
    CHECK_FALSE(mock->diagnostics().ok);
    CHECK(mock->diagnostics().error == "No se pudo escribir el archivo");
    REQUIRE(mock->saveDiagnostics(std::nullopt) == CommandResult::Ok); // el fallo era de una sola vez
    CHECK(mock->diagnostics().ok);

    REQUIRE(mock->diagnosticsReport() == CommandResult::Ok);
    CHECK(mock->diagnostics().kind == DiagnosticsState::Kind::Report);
    CHECK(mock->diagnostics().text.rfind("# Informe de diagn", 0) == 0);
}
