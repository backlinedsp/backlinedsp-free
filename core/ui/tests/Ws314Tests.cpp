// WS-314 (k2 + i3): los textos de la biblioteca de plugins y de las plantillas (lógica pura) salen del catálogo. Cada
// clave que usa el código del grupo existe en `es` y en `en`; el español sale carácter a carácter como antes en todas
// las variantes de cada plantilla; con `qps-ploc` los textos salen entre ⟦ ⟧; con `en` no queda español (una muestra
// exacta por caso, leída del catálogo). Cada test fija el idioma él mismo y el guardián lo restaura. Nombres de
// TEST_CASE sólo ASCII.
#include "ChainTestSupport.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace chain_test;

namespace
{
// Archivos del grupo de WS-314 sin texto en español escrito (relativos a la raíz del repositorio). Quedan fuera,
// declarados: los nombres por defecto del grupo p («Canal», «plantilla» como nombre de archivo).
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/PluginLibraryView.cpp",
    "core/ui/src/rack/PluginLibraryLogic.cpp",
    "core/ui/src/LibraryCard.cpp",
    "core/ui/src/rack/LibraryDrawerLogic.cpp",
    "core/ui/src/RackTemplates.cpp",
    "core/ui/src/rack/TemplateLogic.cpp",
    "core/ui/include/backlinedsp/ui/PluginLibraryView.h",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests(); // cada caso parte de `es` explícito
        i18n::setLanguage("es");
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

/// Un texto pseudotraducido: entre ⟦ ⟧.
void checkWrapped(const std::string& text)
{
    INFO(text);
    CHECK(text.rfind("\xE2\x9F\xA6", 0) == 0);
    CHECK(text.size() > 6);
    CHECK(text.compare(text.size() - 3, 3, "\xE2\x9F\xA7") == 0);
}

PluginDescription plugin(const char* category, bool instrument = false, int samples48k = -1, bool varies = false)
{
    PluginDescription p;
    p.ref.name = "Prueba";
    p.ref.uid = "uid";
    p.ref.vendor = "Acme";
    p.category = category;
    p.isInstrument = instrument;
    p.latencySamples48k = samples48k;
    p.latencyVariesWithBuffer = varies;
    return p;
}

const TextMeasure eightPerByte = [](const std::string& s) { return static_cast<float>(s.size()) * 8.0f; };
} // namespace

TEST_CASE("ws314 k2 i3 claves: toda clave que usa el codigo del grupo existe en es y en en", "[ws314][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex literal(R"re("(app\.(?:library|templates)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        REQUIRE_FALSE(text.empty());
        for (auto it = std::sregex_iterator(text.begin(), text.end(), literal); it != std::sregex_iterator(); ++it)
            keys.insert((*it)[1]);
    }
    CHECK(keys.size() >= 150);
    const LanguageGuard guard;
    for (const char* lang : {"es", "en"})
    {
        REQUIRE(i18n::setLanguage(lang));
        for (const auto& key : keys)
        {
            INFO(lang << " " << key);
            // Una clave con plural existe como `_one` / `_other`.
            CHECK((i18n::has(key) || i18n::has(key + "_other")));
        }
    }
}

TEST_CASE("ws314 k2 i3 lint: no queda texto en espanol escrito en el codigo del grupo", "[ws314][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    // Palabras españolas que no pueden aparecer dentro de un literal (los ids y las claves son ASCII sin ellas).
    const std::vector<std::string> words = {
        "Cerrar",    "Quitar",   "Buscar",    "Escane",      "Elige",      "Anadir",   "Sustitu",     "Colecci",
        "Plantilla", "Latencia", "Favorit",   "Recientes",   "Fabricante", "Cancelar", "Reintentar",  "Aplicar",
        "Guardar",   "Copiar",   "permitido", "presupuesto", "muestras",   "Faltan",   "plugins que", "El canal"};
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        std::size_t i = 0;
        while (i < text.size())
        {
            const char c = text[i];
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
            {
                while (i < text.size() && text[i] != '\n')
                    ++i;
                continue;
            }
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
            {
                const auto end = text.find("*/", i + 2);
                i = end == std::string::npos ? text.size() : end + 2;
                continue;
            }
            if (c == '\'' && i + 2 < text.size())
            {
                i += text[i + 1] == '\\' ? 4 : 3;
                continue;
            }
            if (c != '"')
            {
                ++i;
                continue;
            }
            std::string lit;
            for (++i; i < text.size() && text[i] != '"'; ++i)
            {
                if (text[i] == '\\' && i + 1 < text.size())
                    lit += text[i++];
                lit += text[i];
            }
            ++i;
            // Las claves, las rutas de `#include` y el símbolo «×» (U+00D7) del botón de cerrar: no es una letra.
            if (lit.rfind("app.", 0) == 0 || lit.rfind("backlinedsp/", 0) == 0 || lit == "\\xc3\\x97")
                continue;
            INFO(file << ": «" << lit << "»");
            CHECK(lit.find("\\xc3") == std::string::npos);
            CHECK(lit.find("\\xC3") == std::string::npos);
            for (const auto& w : words)
                CHECK(lit.find(w) == std::string::npos);
            for (const unsigned char ch : lit)
                if (ch == 0xC3) // lead byte de las letras con tilde del español
                    CHECK(lit == "no es una letra con tilde");
        }
    }
}

TEST_CASE("ws314 k2 es: categorias, colecciones y carpetas dicen lo mismo que antes", "[ws314][i18n]")
{
    const LanguageGuard guard;
    CHECK(categoryLabel(plugin("")) == "Otros");
    CHECK(categoryLabel(plugin("Instrument|Synth")) == "Instrumento");
    CHECK(categoryLabel(plugin("Fx", true)) == "Instrumento");
    CHECK(categoryLabel(plugin("audio-effect")) == "Efecto");
    CHECK(categoryLabel(plugin("Fx")) == "Efecto");
    CHECK(categoryLabel(plugin("Fx|")) == "Efecto");
    CHECK(categoryLabel(plugin("Fx|EQ")) == "EQ");
    CHECK(categoryLabel(plugin("Fx|Dynamics")) == "Din\xC3\xA1mica");
    CHECK(categoryLabel(plugin("Fx|Reverb")) == "Reverb");
    CHECK(categoryLabel(plugin("Fx|Delay")) == "Delay");
    CHECK(categoryLabel(plugin("Fx|Distortion")) == "Distorsi\xC3\xB3n");
    CHECK(categoryLabel(plugin("Fx|Filter")) == "Filtro");
    CHECK(categoryLabel(plugin("Fx|Modulation")) == "Modulaci\xC3\xB3n");
    CHECK(categoryLabel(plugin("Fx|Pitch Shift")) == "Tono");
    CHECK(categoryLabel(plugin("Fx|Analyzer")) == "Analizador");
    CHECK(categoryLabel(plugin("Fx|Tools")) == "Utilidades");
    CHECK(categoryLabel(plugin("Fx|Rareza")) == "Rareza"); // el dato del plugin no se traduce

    CHECK(describeCollectionResult(CollectionResult::Ok).empty());
    CHECK(describeCollectionResult(CollectionResult::NoChange).empty());
    CHECK(describeCollectionResult(CollectionResult::Empty) == "Escribe un nombre para la colecci\xC3\xB3n");
    CHECK(describeCollectionResult(CollectionResult::Duplicate) == "Ya existe una colecci\xC3\xB3n con ese nombre");
    CHECK(describeCollectionResult(CollectionResult::TooLong) ==
          "El nombre es demasiado largo (m\xC3\xA1ximo 40 caracteres)");
    CHECK(describeCollectionResult(CollectionResult::NotFound) == "Esa colecci\xC3\xB3n ya no existe");

    Collection voz;
    voz.id = "c1";
    voz.name = "Voz";
    for (const char* uid : {"a", "b", "c", "d"})
        voz.items.push_back({PluginKey{PluginFormatId::Vst3, uid}, uid});
    std::vector<PluginDescription> catalog;
    for (const char* uid : {"a", "b", "c", "d"})
    {
        auto p = plugin("Fx");
        p.ref.uid = uid;
        catalog.push_back(p);
    }
    CHECK(collectionLabel(voz, catalog) == "Voz (4)");
    catalog.pop_back();
    catalog.pop_back();
    CHECK(collectionLabel(voz, catalog) == "Voz (2 de 4)");

    CHECK(describeFolderStatus(FolderStatus::Ok).empty());
    CHECK(describeFolderStatus(FolderStatus::Missing) == "No se encuentra (\xC2\xBF"
                                                         "disco desconectado?)");
    CHECK(describeFolderStatus(FolderStatus::NotAFolder) == "No es una carpeta");
    CHECK(describeFolderStatus(FolderStatus::Unreadable) == "Sin permiso de lectura");

    CHECK(describeAddFolderResult(AddFolderResult::Added) == "Carpeta a\xC3\xB1"
                                                             "adida");
    CHECK(describeAddFolderResult(AddFolderResult::Duplicate) == "Esa carpeta ya est\xC3\xA1 en la lista");
    CHECK(describeAddFolderResult(AddFolderResult::Empty) == "No se indic\xC3\xB3 ninguna carpeta");
    CHECK(describeAddFolderResult(AddFolderResult::Missing) == "La carpeta no existe");
    CHECK(describeAddFolderResult(AddFolderResult::NotAFolder) == "Eso no es una carpeta");
    CHECK(describeAddFolderResult(AddFolderResult::Unreadable) == "No se puede leer esa carpeta");
}

TEST_CASE("ws314 k2 es: escaner, lista negra, sidechain, latencia y presupuesto dicen lo mismo que antes",
          "[ws314][i18n]")
{
    const LanguageGuard guard;
    ScannerState s;
    CHECK(describeScanProgress(s) == "Preparando el escaneo\xE2\x80\xA6");
    s.filesTotal = 40;
    s.filesDone = 10;
    CHECK(describeScanProgress(s) == "Escaneando 10 de 40");

    CHECK(describeScanSummary(ScanSummaryView{38, 20, 2, false}) ==
          "38 plugins \xC2\xB7 20 de la cach\xC3\xA9 \xC2\xB7 2 fallaron");
    CHECK(describeScanSummary(ScanSummaryView{1, 0, 0, false}) == "1 plugin \xC2\xB7 0 de la cach\xC3\xA9");
    CHECK(describeScanSummary(ScanSummaryView{1, 1, 1, false}) ==
          "1 plugin \xC2\xB7 1 de la cach\xC3\xA9 \xC2\xB7 1 fall\xC3\xB3");
    CHECK(describeScanSummary(ScanSummaryView{1, 20, 1, true}) ==
          "Escaneo cancelado: 1 plugin \xC2\xB7 20 de la cach\xC3\xA9 \xC2\xB7 1 fall\xC3\xB3");
    CHECK(describeScanSummary(ScanSummaryView{0, 0, 0, true}) ==
          "Escaneo cancelado: 0 plugins \xC2\xB7 0 de la cach\xC3\xA9");
    CHECK(describeScanSummary(ScanSummaryView{5, 2, 3, true}) ==
          "Escaneo cancelado: 5 plugins \xC2\xB7 2 de la cach\xC3\xA9 \xC2\xB7 3 fallaron");

    CHECK(describeBlacklistReason("crashed") == "Se cerr\xC3\xB3 al cargarlo");
    CHECK(describeBlacklistReason("timedOut") == "Tard\xC3\xB3 demasiado en responder");
    CHECK(describeBlacklistReason("otra") == "No se pudo cargar");
    CHECK(describeSidechain(-1) == "Sin sidechain");
    CHECK(describeSidechain(0) == "Sin sidechain");
    CHECK(describeSidechain(1) == "Sidechain mono");
    CHECK(describeSidechain(2) == "Sidechain est\xC3\xA9reo");

    CHECK(latencyDetailText(plugin("Fx"), 48000.0) == "sin medir");
    CHECK(latencyDetailText(plugin("Fx", false, 32), 48000.0) == "0,7 ms (32 muestras a 48 kHz)");
    CHECK(latencyDetailText(plugin("Fx", false, 32), 44100.0) == "0,7 ms (29 muestras a 44,1 kHz)");
    CHECK(latencyDetailText(plugin("Fx", false, 32, true), 48000.0) ==
          "0,7 ms (32 muestras a 48 kHz) \xC2\xB7 var\xC3\xAD"
          "a con el buffer");
    CHECK(latencyFilterText(3.0) == "\xE2\x89\xA4 3,0 ms");
    CHECK(latencyFilterText(std::nullopt) == "Cualquiera");

    const auto under = checkInsertLatency(5.0f, 3.0, plugin("Fx", false, 48));
    CHECK(insertWarningText(under).empty());
    CHECK(insertPreviewText(under) == "Canal: 3,0 ms + 1,0 ms = 4,0 ms de 5,0 ms");
    const auto over = checkInsertLatency(5.0f, 4.2, plugin("Fx", false, 101));
    CHECK(insertWarningText(over) == "Superar\xC3\xA1 el presupuesto de 5,0 ms: 6,3 ms");
    CHECK(insertPreviewText(over) == "Canal: 4,2 ms + 2,1 ms = 6,3 ms de 5,0 ms");

    CHECK(budgetBar(5.0f, 3.4).word == "dentro");
    CHECK(budgetBar(5.0f, 3.4).text == "3,4 / 5,0 ms");
    CHECK(budgetBar(5.0f, 4.0).word == "cerca del l\xC3\xADmite");
    CHECK(budgetBar(5.0f, 6.3).word == "excede");
    CHECK(budgetBar(0.0f, 3.0).word.empty());
    CHECK(latencyBudgetChoiceText(0.0f) == "Sin presupuesto");
    CHECK(latencyBudgetChoiceText(5.0f) == "5,0 ms");
}

TEST_CASE("ws314 k2 es: cajon de la biblioteca (filtros, familia y parametros clave) igual que antes", "[ws314][i18n]")
{
    const LanguageGuard guard;
    CHECK(filtersButtonText(0) == "Filtros");
    CHECK(filtersButtonText(3) == "Filtros (3)");
    CHECK(libraryCardMeta(plugin("Fx|EQ")) == "Acme \xC2\xB7 EQ");
    auto noVendor = plugin("Fx|Reverb");
    noVendor.ref.vendor.clear();
    CHECK(libraryCardMeta(noVendor) == "Reverb");

    LibraryPrefs prefs;
    const PluginKey key{PluginFormatId::Vst3, "uid-1"};
    prefs.setKeyParams(key, {ParamId{7}});
    const auto chips = previewKeyChips(prefs, key, nullptr);
    REQUIRE(chips.labels.size() == 1);
    CHECK(chips.labels[0] == "Par\xC3\xA1metro " + toString(ParamId{7}));
}

TEST_CASE("ws314 i3 es: resumen, plan de copia y resultados de plantilla dicen lo mismo que antes", "[ws314][i18n]")
{
    const LanguageGuard guard;
    CHECK(transferSummary(3, 4.1, 48000.0) == "3 plugins \xC2\xB7 4,1 ms a 48 kHz");
    CHECK(transferSummary(1, 0.7, 44100.0) == "1 plugin \xC2\xB7 0,7 ms a 44,1 kHz");
    CHECK(transferSummary(2, -1.0, 48000.0) == "2 plugins");
    CHECK(transferSummary(1, -1.0, 48000.0) == "1 plugin");
    const auto pieces = transferSummaryPieces(3, 4.1, 48000.0);
    REQUIRE(pieces.size() == 2);
    CHECK(pieces[0] == "3 plugins");
    CHECK(pieces[1] == "4,1 ms a 48 kHz");
    CHECK(transferSummaryPieces(1, -1.0, 48000.0) == std::vector<std::string>{"1 plugin"});

    CHECK(describeTemplateResult(TemplateResult::Ok).empty());
    CHECK(describeTemplateResult(TemplateResult::NoChange).empty());
    CHECK(describeTemplateResult(TemplateResult::Empty) == "Escribe un nombre para la plantilla");
    CHECK(describeTemplateResult(TemplateResult::Duplicate) == "Ya existe una plantilla con ese nombre");
    CHECK(describeTemplateResult(TemplateResult::TooLong) ==
          "El nombre es demasiado largo (m\xC3\xA1ximo 60 caracteres)");
    CHECK(describeTemplateResult(TemplateResult::NotFound) == "Esa plantilla ya no existe");
    CHECK(describeTemplateResult(TemplateResult::IoError) == "No se pudo escribir en la carpeta de plantillas");
    CHECK(describeTemplateResult(TemplateResult::NotAChain) ==
          "Ese archivo no parece una cadena de Reaper (.RfxChain)");

    auto e = makeEngine();
    auto st = e->state();
    const auto source = *chainSource(st, ch(1));
    CHECK(planTransfer(st, source, ch(99), TransferMode::Append).blockReason == "No permitido: el canal ya no existe");
    CHECK(planTransfer(st, source, ch(1), TransferMode::Append).blockReason ==
          "No permitido: el origen y el destino son el mismo canal");
    CHECK(planTransfer(st, TransferSource{}, ch(4), TransferMode::Append).blockReason ==
          "No permitido: no hay plugins que copiar");
    auto show = st;
    show.showMode = true;
    CHECK(planTransfer(show, source, ch(4), TransferMode::Append).blockReason ==
          "No permitido: el modo SHOW bloquea cargar plugins");
    auto inactive = st;
    for (auto& c : inactive.channels)
        if (c.id == ch(4))
            c.active = false;
    CHECK(planTransfer(inactive, source, ch(4), TransferMode::Append).blockReason ==
          "No permitido: el canal est\xC3\xA1 fuera de la edici\xC3\xB3n");
    auto limited = makeEngine(kReferenceLimits);
    CHECK(planTransfer(limited->state(), *chainSource(limited->state(), ch(1)), ch(4), TransferMode::Append)
              .blockReason == "No permitido: la edici\xC3\xB3n admite 5 plugins y quedar\xC3\xAD"
                              "an 7");

    auto session = makeSession();
    makeParallel(session.channels[1]);
    MockEngine parallel(std::move(session), EditionLimits::unlimited());
    CHECK(planTransfer(parallel.state(), *chainSource(parallel.state(), ch(1)), ch(2), TransferMode::Append)
              .blockReason == "No permitido: el canal tiene routing libre; ed\xC3\xADtalo en la vista Cadena");

    st.latencyBudgetMs = 3.0f;
    for (auto& c : st.channels)
        for (auto& s : c.slots)
            s.latencyMs = 2.0f;
    CHECK(planTransfer(st, *chainSource(st, ch(1)), ch(4), TransferMode::Append).budgetWarning ==
          "Superar\xC3\xA1 el presupuesto de 3,0 ms: 4,0 ms");
}

TEST_CASE("ws314 i3 es: recortar la fila de plantilla y el titulo por piezas es igual que por texto", "[ws314][i18n]")
{
    const LanguageGuard guard;
    const auto pieces = transferSummaryPieces(3, 4.1, 48000.0);
    const auto summary = transferSummary(3, 4.1, 48000.0);
    for (const float width : {2000.0f, 400.0f, 300.0f, 240.0f, 180.0f, 120.0f, 60.0f})
    {
        INFO(width);
        for (const std::string name : {"Voz base", "Plantilla de voz principal del cantante"})
            CHECK(fitTemplateRow(name, pieces, "2026-11-06", width, eightPerByte) ==
                  fitTemplateRow(name, summary, "2026-11-06", width, eightPerByte));
        CHECK(fitTemplateRow("Voz base", pieces, "", width, eightPerByte) ==
              fitTemplateRow("Voz base", summary, "", width, eightPerByte));
    }
    // El título con el nombre como marcador acorta igual que el de prefijo y sufijo.
    const auto make = [](const std::string& label) { return "Copiar la cadena de " + label + " a\xE2\x80\xA6"; };
    for (const float width : {1000.0f, 300.0f, 250.0f, 200.0f, 190.0f, 100.0f})
    {
        INFO(width);
        for (const std::string name : {"2 \xC2\xB7 Voz principal", "4 \xC2\xB7 Compresor de bus principal", "1"})
            CHECK(fitTitleWithName(make, name, "Copiar la cadena a\xE2\x80\xA6", width, eightPerByte) ==
                  fitTitleWithName("Copiar la cadena de ", name, " a\xE2\x80\xA6", "Copiar la cadena a\xE2\x80\xA6",
                                   width, eightPerByte));
    }
}

TEST_CASE("ws314 k2 i3 qps-ploc: los textos del grupo salen entre corchetes de pseudotraduccion", "[ws314][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    checkWrapped(categoryLabel(plugin("Fx|Reverb")));
    checkWrapped(describeCollectionResult(CollectionResult::Duplicate));
    checkWrapped(describeFolderStatus(FolderStatus::Missing));
    checkWrapped(describeAddFolderResult(AddFolderResult::Added));
    checkWrapped(describeScanProgress(ScannerState{}));
    checkWrapped(describeBlacklistReason("crashed"));
    checkWrapped(describeSidechain(2));
    checkWrapped(latencyFilterText(std::nullopt));
    checkWrapped(latencyBudgetChoiceText(0.0f));
    checkWrapped(budgetBar(5.0f, 6.3).word);
    checkWrapped(filtersButtonText(2));
    checkWrapped(describeTemplateResult(TemplateResult::NotFound));
    for (const auto& piece : transferSummaryPieces(3, 4.1, 48000.0))
        checkWrapped(piece);
    auto e = makeEngine();
    checkWrapped(planTransfer(e->state(), *chainSource(e->state(), ch(1)), ch(99), TransferMode::Append).blockReason);
}

TEST_CASE("ws314 k2 i3 en: la biblioteca y las plantillas salen en ingles (una muestra por caso)", "[ws314][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    // Una comprobación exacta, leída del catálogo; el resto, que no sea el español.
    CHECK(describeFolderStatus(FolderStatus::Missing) == i18n::tr("app.library.folder.status.missing"));
    CHECK(describeAddFolderResult(AddFolderResult::Duplicate) != "Esa carpeta ya est\xC3\xA1 en la lista");
    CHECK(describeCollectionResult(CollectionResult::Empty) != "Escribe un nombre para la colecci\xC3\xB3n");
    CHECK(describeScanProgress(ScannerState{}) != "Preparando el escaneo\xE2\x80\xA6");
    CHECK(describeScanSummary(ScanSummaryView{38, 20, 2, true}) !=
          "Escaneo cancelado: 38 plugins \xC2\xB7 20 de la cach\xC3\xA9 \xC2\xB7 2 fallaron");
    CHECK(describeBlacklistReason("timedOut") != "Tard\xC3\xB3 demasiado en responder");
    CHECK(describeSidechain(2) != "Sidechain est\xC3\xA9reo");
    CHECK(latencyDetailText(plugin("Fx", false, 32), 48000.0) != "0,7 ms (32 muestras a 48 kHz)");
    CHECK(latencyBudgetChoiceText(0.0f) != "Sin presupuesto");
    CHECK(budgetBar(5.0f, 6.3).word != "excede");
    CHECK(categoryLabel(plugin("Fx|Dynamics")) != "Din\xC3\xA1mica");
    CHECK(filtersButtonText(3) != "Filtros (3)");
    CHECK(describeTemplateResult(TemplateResult::Duplicate) != "Ya existe una plantilla con ese nombre");
    CHECK(transferSummary(3, 4.1, 48000.0) != "3 plugins \xC2\xB7 4,1 ms a 48 kHz");
    auto e = makeEngine();
    CHECK(planTransfer(e->state(), *chainSource(e->state(), ch(1)), ch(99), TransferMode::Append).blockReason ==
          i18n::tr("app.templates.block.notFound"));
}
