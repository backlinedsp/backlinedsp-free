// WS-259: demostración de uso de la biblioteca de textos (08-funcionamiento). Se ejecuta con
// `ctest -V -R "ws259 demo"`: imprime cada llamada y su resultado. Carpeta de usuario dentro de `build/`.
#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
namespace fs = std::filesystem;

namespace
{
void show(const std::string& what, const std::string& value)
{
    std::cout << "  " << what << " -> " << value << "\n";
}

void writeFile(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}
} // namespace

TEST_CASE("ws259 demo de funcionamiento: tr en es, clave perdida, qps-ploc y catalogo de usuario",
          "[ws259][i18n][demo]")
{
    std::vector<std::string> warnings;
    i18n::setWarningHandler([&warnings](std::string_view m) { warnings.emplace_back(m); });

    std::cout << "\n[1] Sin llamar a setLanguage (idioma: " << i18n::language() << ")\n";
    show("tr(app.rack.channel.remove)", i18n::tr("app.rack.channel.remove"));
    show("tr(app.chain.toPa, latency=\"2,7 ms\")", i18n::tr("app.chain.toPa", {{"latency", "2,7 ms"}}));
    show("tr(app.chain.receives.title, count=1)", i18n::tr("app.chain.receives.title", {{"count", std::int64_t{1}}}));
    show("tr(app.chain.receives.title, count=5)", i18n::tr("app.chain.receives.title", {{"count", std::int64_t{5}}}));

    std::cout << "\n[2] Una clave que falta (dos llamadas, un solo aviso)\n";
    show("tr(app.no.existe)", i18n::tr("app.no.existe"));
    show("tr(app.no.existe) otra vez", i18n::tr("app.no.existe"));
    for (const auto& w : warnings)
        std::cout << "  aviso: " << w << "\n";
    REQUIRE(warnings.size() == 1);

    std::cout << "\n[3] Pseudo-idioma qps-ploc\n";
    REQUIRE(i18n::setLanguage("qps-ploc"));
    show("tr(app.rack.channel.remove)", i18n::tr("app.rack.channel.remove"));
    show("tr(app.chain.toPa, latency=\"2,7 ms\")", i18n::tr("app.chain.toPa", {{"latency", "2,7 ms"}}));
    show("tr(app.chain.toPa) sin argumento", i18n::tr("app.chain.toPa"));

    std::cout << "\n[4] Catalogo de usuario: pisa una clave y anade el gallego (gl)\n";
    const fs::path dir = fs::path(BACKLINEDSP_TEST_SCRATCH_259) / "demo";
    std::error_code ec;
    fs::remove_all(dir, ec);
    writeFile(dir / "app" / "es.json", "{\n  \"app.rack.channel.remove\": \"Eliminar canal\"\n}\n");
    writeFile(dir / "app" / "gl.json", "{\n  \"app.rack.channel.remove\": \"Quitar canle\"\n}\n");
    i18n::setUserDirectory(dir);
    REQUIRE(i18n::setLanguage("es"));
    show("tr(app.rack.channel.remove) en es con carpeta de usuario", i18n::tr("app.rack.channel.remove"));
    for (const auto& l : i18n::available())
        std::cout << "  idioma disponible: " << l.code << " (" << l.nativeName << ") cobertura " << l.coverage << "\n";
    REQUIRE(i18n::setLanguage("gl"));
    show("tr(app.rack.channel.remove) en gl", i18n::tr("app.rack.channel.remove"));
    show("tr(app.rack.channel.remove.short) en gl (cae al es)", i18n::tr("app.rack.channel.remove.short"));
    const std::vector<std::string> system = {"gl-ES", "en-US"};
    show("resolveInitial(sin --lang ni preferencia, sistema gl-ES)",
         i18n::resolveInitial(std::nullopt, std::nullopt, system));
}
