// WS-346: las ayudas («?») salen del catálogo `i18n/help/<idioma>.json`. UN solo test de idioma: cada ayuda de core
// tiene su texto en inglés (distinto del español, sin comillas «» ni marcas de clave sin traducir) y una muestra
// concreta coincide con el catálogo. El español de siempre lo comprueban los tests de WS-154 y compañía, que no
// cambian. Con BACKLINEDSP_TEST_HELP_DUMP=<archivo> el test además vuelca `id<TAB>texto` en español (con \n, \t y
// \\ escapados) para la comparación automática antes/después de `tools/help-extract.py verify` (evidencia de WS-346).
// Ronda 2: la hoja «?» de la Cadena (ChainNodeHelp) sale del mismo catálogo (`help.chainnode.*`); con
// BACKLINEDSP_TEST_CHAINHELP_DUMP=<archivo> se vuelca `clave<TAB>texto` en español, igual que arriba.
// Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
namespace help = backlinedsp::ui::help;
using namespace backlinedsp::ui;

namespace
{
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

std::string escaped(const std::string& s)
{
    std::string out;
    for (const char c : s)
    {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else if (c == '\t')
            out += "\\t";
        else
            out += c;
    }
    return out;
}

/// Todos los textos de la hoja «?» de la Cadena con su clave de catálogo, en el idioma actual.
std::vector<std::pair<std::string, std::string>> chainNodeTexts()
{
    static const char* names[] = {"input", "plugin",   "sum",  "sidechain", "pre",
                                  "bus",   "external", "trim", "output",    "send"};
    std::vector<std::pair<std::string, std::string>> out;
    const auto& all = allNodeHelp();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const std::string base = std::string("help.chainnode.") + names[i] + ".";
        out.emplace_back(base + "title", all[i].title);
        out.emplace_back(base + "short", all[i].shortText);
        out.emplace_back(base + "long", all[i].longText);
        out.emplace_back(base + "diagram", all[i].diagram);
    }
    out.emplace_back("help.chainnode.sheetTitle", helpSheetTitle());
    out.emplace_back("help.chainnode.manual", helpManualText());
    out.emplace_back("help.chainnode.empty", emptyChainText());
    ChainState state;
    ChainNodeView a;
    a.id = backlinedsp::NodeId{1};
    a.label = "Origen";
    ChainNodeView b;
    b.id = backlinedsp::NodeId{2};
    b.label = "Destino";
    state.nodes = {a, b};
    ChainEdgeView e;
    e.from = a.id;
    e.to = b.id;
    out.emplace_back("help.chainnode.cable.between", edgeHoverText(state, e));
    e.to = backlinedsp::NodeId{99};
    out.emplace_back("help.chainnode.cable.generic", edgeHoverText(state, e));
    return out;
}
} // namespace

TEST_CASE("ws346 cada ayuda tiene su texto en ingles distinto del espanol", "[ws346][i18n][help]")
{
    LanguageGuard guard;
    REQUIRE(i18n::language() == "es");

    std::vector<std::pair<std::string, std::string>> spanish;
    for (const auto& e : help::entries())
        spanish.emplace_back(std::string(e.id), std::string(e.text));
    REQUIRE(spanish.size() >= 373);

    if (const auto dump = backlinedsp::getAppEnv("BACKLINEDSP_TEST_HELP_DUMP"); !dump.empty())
    {
        std::ofstream out(dump, std::ios::binary);
        for (const auto& [id, text] : spanish)
            out << id << '\t' << escaped(text) << '\n';
    }

    const auto chainEs = chainNodeTexts();
    if (const auto dump = backlinedsp::getAppEnv("BACKLINEDSP_TEST_CHAINHELP_DUMP"); !dump.empty())
    {
        std::ofstream out(dump, std::ios::binary);
        for (const auto& [key, text] : chainEs)
            out << key << '\t' << escaped(text) << '\n';
    }

    REQUIRE(i18n::setLanguage("en"));
    std::size_t checked = 0;
    for (const auto& [id, es] : spanish)
    {
        INFO(id);
        const auto* entry = help::find(id);
        REQUIRE(entry != nullptr);
        const std::string en(entry->text);
        CHECK(en == i18n::tr("help." + id));
        CHECK(en.size() >= 8);
        CHECK(en != es);                                     // traducida
        CHECK(en.find("\xE2\x9F\xA6") == std::string::npos); // sin «⟦clave⟧» de texto sin traducir
        CHECK(en.find("\xC2\xAB") == std::string::npos);     // sin comillas «»
        CHECK(en.find("\xC2\xBB") == std::string::npos);
        ++checked;
    }
    CHECK(checked == spanish.size());

    // Hoja «?» de la Cadena: lo mismo, en inglés (distinto del español, sin «», el texto corto dentro del límite).
    const auto chainEn = chainNodeTexts();
    REQUIRE(chainEn.size() == chainEs.size());
    for (std::size_t i = 0; i < chainEn.size(); ++i)
    {
        INFO(chainEn[i].first);
        if (chainEn[i].first.size() < 6 || chainEn[i].first.compare(chainEn[i].first.size() - 6, 6, ".title") != 0)
            CHECK(chainEn[i].second !=
                  chainEs[i].second); // los títulos Plugin, Sidechain y Bus son iguales en los dos idiomas
        CHECK(chainEn[i].second.find("\xC2\xAB") == std::string::npos);
        CHECK(chainEn[i].second.find("\xE2\x9F\xA6") == std::string::npos);
        CHECK(chainEn[i].second.find("{from}") == std::string::npos);
    }
    for (const auto& h : allNodeHelp())
        CHECK(utf8Length(h.shortText) <= kHelpShortMaxChars);
    CHECK(chainEn[0].second == "Input");
    CHECK(chainEn[chainEn.size() - 2].second.find("“Origen”") !=
          std::string::npos); // «from» y «to» entran por parámetro

    // Una muestra concreta, tal como está en el catálogo.
    CHECK(std::string(help::find("mode.rack")->text).rfind("Rack: all the channels", 0) == 0);
    CHECK(std::string(help::find("topbar.cue-prev")->text).rfind("Recalls the previous cue.", 0) == 0);
}
