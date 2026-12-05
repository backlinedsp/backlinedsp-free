// Condicion 9 de la QA de WS-252: el informe de diagnostico conserva el `reason` de los avisos que lo llevan
// (`solo.cleared`, `listen.unavailable`), tanto en el JSON como en la tabla de Markdown, y no inventa uno en los demas.
// Prueba pura del constructor del informe (sin motor). Nombres de TEST_CASE en ASCII.

#include "engine/DiagnosticsReport.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
DiagnosticsHost hostWithReasons()
{
    DiagnosticsHost host;
    host.product = "BacklineDSP";
    host.appVersion = "1.2.3";
    host.notices.push_back({1000, "notice", "warning", "solo.cleared", "Se han quitado los solos", "listenChanged"});
    host.notices.push_back(
        {2000, "notice", "warning", "listen.unavailable", "La escucha no esta disponible", "missingChannels"});
    host.notices.push_back({3000, "notice", "warning", "plugin.latencyDiffers", "Sin motivo"});
    return host;
}
} // namespace

TEST_CASE("ws252 report reason: the JSON report keeps the reason only on the notices that carry one",
          "[ws252][ws051][reason]")
{
    const auto report = buildDiagnosticsReport(json::object(), hostWithReasons(), true);
    const auto& notices = report.at("notices");
    REQUIRE(notices.size() == 3);
    CHECK(notices[0].at("reason") == "listenChanged");
    CHECK(notices[1].at("reason") == "missingChannels");
    CHECK_FALSE(notices[2].contains("reason"));
}

TEST_CASE("ws252 report reason: the Markdown table shows the reason next to the message", "[ws252][ws051][reason]")
{
    const auto text = renderDiagnosticsMarkdown(buildDiagnosticsReport(json::object(), hostWithReasons(), true));
    CHECK(text.find("Se han quitado los solos (motivo: listenChanged)") != std::string::npos);
    CHECK(text.find("La escucha no esta disponible (motivo: missingChannels)") != std::string::npos);
    CHECK(text.find("Sin motivo (motivo") == std::string::npos);
}
