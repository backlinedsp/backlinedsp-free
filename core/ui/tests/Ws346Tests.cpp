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
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>
#include <cctype>
#include <string_view>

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

// WS-350: los mnemónicos Alt+letra de la barra de menús salen del idioma activo y la ayuda los nombra. Sin teclas
// reales: se llama a la función que usa el manejador de teclado.
TEST_CASE("ws350 menubar: Alt mnemonics follow the active language and the help names them", "[ws350][menus]")
{
    struct LanguageGuard // vuelve a `es` al salir, también si un CHECK falla
    {
        ~LanguageGuard()
        {
            backlinedsp::i18n::resetForTests();
        }
    } const guard;
    using backlinedsp::ui::menuIndexForMnemonic;
    const char* const titleKeys[4] = {"app.shell.menu.file", "app.shell.menu.view", "app.shell.menu.audio",
                                      "app.shell.menu.help"};
    const auto upperOf = [](std::string s)
    {
        for (auto& c : s)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return s;
    };
    // Para cada idioma: la letra de cada menú aparece en su rótulo real y la ayuda las nombra en el orden de la barra.
    const auto checkLanguage = [&](const std::string& letters)
    {
        const std::string help(help::find("shell.menubar")->text);
        std::size_t last = 0;
        for (int i = 0; i < 4; ++i)
        {
            INFO("menu " << i);
            CHECK(menuIndexForMnemonic(letters[static_cast<std::size_t>(i)]) == i);
            CHECK(upperOf(backlinedsp::i18n::tr(titleKeys[i])).find(letters[static_cast<std::size_t>(i)]) !=
                  std::string::npos);
            const auto pos = help.find(std::string("Alt+") + letters[static_cast<std::size_t>(i)]);
            REQUIRE(pos != std::string::npos);
            CHECK(pos >= last); // en el orden de la barra
            last = pos;
        }
    };
    // Español (sin cambios): Archivo, Ver, Audio, Ayuda = A, V, D, Y
    checkLanguage("AVDY");
    CHECK(menuIndexForMnemonic('a') == 0); // sin distinguir mayúsculas
    CHECK(menuIndexForMnemonic('F') == -1);
    // Inglés: File, View, Audio, Help = F, V, A, H
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    checkLanguage("FVAH");
    CHECK(menuIndexForMnemonic('D') == -1);
    CHECK(menuIndexForMnemonic('Y') == -1);
}

TEST_CASE("ws350 menubar: an invalid catalog value falls back to AVDY", "[ws350][menus]")
{
    using backlinedsp::ui::menuIndexForMnemonic;
    const auto isFallback = [](std::string_view letters)
    {
        INFO(std::string(letters));
        CHECK(menuIndexForMnemonic('A', letters) == 0);
        CHECK(menuIndexForMnemonic('V', letters) == 1);
        CHECK(menuIndexForMnemonic('D', letters) == 2);
        CHECK(menuIndexForMnemonic('Y', letters) == 3);
        CHECK(menuIndexForMnemonic('F', letters) == -1);
        CHECK(menuIndexForMnemonic('H', letters) == -1);
    };
    isFallback("");      // clave ausente
    isFallback("FVA");   // tres letras
    isFallback("FVAHX"); // cinco
    isFallback("FVFH");  // repetidas
    isFallback("FvVH");  // repetidas sin distinguir mayúsculas
    isFallback("F\xC3"
               "AH");   // cuatro bytes, uno no ASCII
    isFallback("F1AH"); // no es letra
    isFallback("\xE2\x9F\xA6"
               "FVAH"
               "\xE2\x9F\xA7"); // marcador «⟦…⟧» de pseudolocalización
    // Un valor válido en minúsculas funciona.
    CHECK(menuIndexForMnemonic('F', "fvah") == 0);
    CHECK(menuIndexForMnemonic('H', "fvah") == 3);
}
