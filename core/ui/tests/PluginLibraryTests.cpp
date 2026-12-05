// WS-033: logica de la biblioteca de plugins (sin JUCE): busqueda sin acentos, filtros, orden, favoritos y recientes
// persistidos, catalogo y escaner simulados, lista negra y carga en un hueco. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
std::unique_ptr<MockEngine> loadEngine(EditionLimits limits = kReferenceLimits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::FixtureOnly, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// Carpeta temporal propia de cada prueba; se borra al salir.
struct TempDir
{
    fs::path path;
    explicit TempDir(const char* name)
    {
        path = fs::temp_directory_path() / (std::string("backlinedsp-ws033-") + name);
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::vector<std::string> namesOf(const std::vector<PluginDescription>& catalog, const std::vector<std::size_t>& rows)
{
    std::vector<std::string> names;
    for (const auto r : rows)
        names.push_back(catalog[r].ref.name);
    return names;
}

bool contains(const std::vector<std::string>& v, const std::string& s)
{
    return std::find(v.begin(), v.end(), s) != v.end();
}

/// Avanza el escaneo hasta que termine (con tope) y devuelve el progreso visto en cada paso.
std::vector<int> runScan(MockPluginLibrary& lib)
{
    std::vector<int> seen;
    for (int i = 0; i < 2000 && lib.scanner().running; ++i)
    {
        lib.advance(0.05);
        seen.push_back(lib.scanner().filesDone);
    }
    return seen;
}
} // namespace

TEST_CASE("PluginLibrary: foldText quita acentos y mayusculas", "[ui][plugins]")
{
    CHECK(foldText("Din\xC3\xA1mica") == "dinamica");
    CHECK(foldText("BR\xC3\x9AJULA DSP") == "brujula dsp");
    CHECK(foldText("A\xC3\xB1o") == "ano");
    CHECK(foldText("Stra\xC3\x9F"
                   "e") == "strasse");
    CHECK(foldText("e\xCC\x81") == "e"); // acento combinado (NFD)
    CHECK(foldText("Plain ASCII 123") == "plain ascii 123");
    CHECK(foldText("") == "");
    CHECK(foldText("\xE2\x98\x85 x") == "\xE2\x98\x85 x"); // lo que no sabe plegar pasa tal cual
    CHECK(foldText("ab\xC3") == "ab\xC3");                 // secuencia truncada: no revienta
}

TEST_CASE("PluginLibrary: el catalogo simulado tiene formatos, fabricantes y categorias variados", "[ui][plugins]")
{
    MockPluginLibrary lib;
    const auto& catalog = lib.catalog();
    CHECK(catalog.size() >= 36);
    CHECK(catalog.size() <= 50);
    CHECK(formatsOf(catalog).size() == 3);
    CHECK(vendorsOf(catalog).size() == 8);
    CHECK(categoriesOf(catalog).size() >= 8);
    // Sin uid repetidos dentro de un formato y todos con nombre y fabricante.
    for (std::size_t i = 0; i < catalog.size(); ++i)
    {
        CHECK_FALSE(catalog[i].ref.name.empty());
        CHECK_FALSE(catalog[i].ref.vendor.empty());
        for (std::size_t j = i + 1; j < catalog.size(); ++j)
            CHECK_FALSE((catalog[i].ref.format == catalog[j].ref.format && catalog[i].ref.uid == catalog[j].ref.uid));
    }
    CHECK(lib.blacklist().size() == 2);
}

TEST_CASE("PluginLibrary: categoryLabel traduce las categorias del fabricante", "[ui][plugins]")
{
    PluginDescription d;
    d.category = "Fx|EQ";
    CHECK(categoryLabel(d) == "EQ");
    d.category = "Fx|Dynamics";
    CHECK(categoryLabel(d) == "Din\xC3\xA1mica");
    d.category = "Fx|Reverb|Room";
    CHECK(categoryLabel(d) == "Reverb");
    d.category = "audio-effect";
    CHECK(categoryLabel(d) == "Efecto");
    d.category = "";
    CHECK(categoryLabel(d) == "Otros");
    d.category = "Instrument|Synth";
    CHECK(categoryLabel(d) == "Instrumento");
    d.category = "Fx";
    d.isInstrument = true;
    CHECK(categoryLabel(d) == "Instrumento");
}

TEST_CASE("PluginLibrary: la busqueda ignora acentos y mayusculas y mira nombre y fabricante", "[ui][plugins]")
{
    MockPluginLibrary lib;
    LibraryPrefs prefs;
    LibraryFilter f;

    f.query = "brujula"; // fabricante "Brujula DSP" con tilde
    auto rows = filterPlugins(lib.catalog(), f, prefs);
    REQUIRE_FALSE(rows.empty());
    for (const auto r : rows)
        CHECK(lib.catalog()[r].ref.vendor == "Br\xC3\xBAjula DSP");

    f.query = "DINAMICO"; // "EQ Dinamico" no tiene tilde pero "Dinamica" si: la consulta con o sin ella da lo mismo
    const auto plain = filterPlugins(lib.catalog(), f, prefs);
    f.query = "din\xC3\xA1mico";
    CHECK(filterPlugins(lib.catalog(), f, prefs) == plain);
    CHECK(contains(namesOf(lib.catalog(), plain), "EQ Din\xC3\xA1mico"));

    f.query = "compresor aurora"; // varias palabras: todas deben aparecer (nombre + fabricante)
    rows = filterPlugins(lib.catalog(), f, prefs);
    REQUIRE_FALSE(rows.empty());
    for (const auto r : rows)
        CHECK(lib.catalog()[r].ref.vendor == "Aurora Audio");

    f.query = "zzzz";
    CHECK(filterPlugins(lib.catalog(), f, prefs).empty());
    f.query = "   ";
    CHECK(filterPlugins(lib.catalog(), f, prefs).size() == lib.catalog().size());
}

TEST_CASE("PluginLibrary: cada filtro deja solo lo suyo", "[ui][plugins]")
{
    MockPluginLibrary lib;
    LibraryPrefs prefs;
    const auto& catalog = lib.catalog();

    LibraryFilter byFormat;
    byFormat.format = PluginFormatId::Clap;
    auto rows = filterPlugins(catalog, byFormat, prefs);
    REQUIRE_FALSE(rows.empty());
    CHECK(rows.size() < catalog.size());
    for (const auto r : rows)
        CHECK(catalog[r].ref.format == PluginFormatId::Clap);

    LibraryFilter byVendor;
    byVendor.vendor = "Delta Sonic";
    rows = filterPlugins(catalog, byVendor, prefs);
    REQUIRE_FALSE(rows.empty());
    for (const auto r : rows)
        CHECK(catalog[r].ref.vendor == "Delta Sonic");

    LibraryFilter byCategory;
    byCategory.category = "Reverb";
    rows = filterPlugins(catalog, byCategory, prefs);
    REQUIRE_FALSE(rows.empty());
    for (const auto r : rows)
        CHECK(categoryLabel(catalog[r]) == "Reverb");

    LibraryFilter instruments;
    instruments.category = "Instrumento";
    rows = filterPlugins(catalog, instruments, prefs);
    REQUIRE_FALSE(rows.empty());
    for (const auto r : rows)
        CHECK(catalog[r].isInstrument);

    CHECK_FALSE(LibraryFilter{}.active());
    CHECK(byFormat.active());
}

TEST_CASE("PluginLibrary: los filtros se combinan con AND", "[ui][plugins]")
{
    MockPluginLibrary lib;
    LibraryPrefs prefs;
    const auto& catalog = lib.catalog();

    LibraryFilter f;
    f.format = PluginFormatId::Vst3;
    f.category = "Reverb";
    const auto both = filterPlugins(catalog, f, prefs);
    REQUIRE_FALSE(both.empty());
    for (const auto r : both)
    {
        CHECK(catalog[r].ref.format == PluginFormatId::Vst3);
        CHECK(categoryLabel(catalog[r]) == "Reverb");
    }
    f.vendor = "Horizonte FX";
    f.query = "camara";
    const auto narrow = filterPlugins(catalog, f, prefs);
    REQUIRE(narrow.size() == 1);
    CHECK(catalog[narrow[0]].ref.name == "Reverb C\xC3\xA1mara");

    f.vendor = "Aurora Audio"; // ningun Reverb de Aurora: la combinacion queda vacia
    CHECK(filterPlugins(catalog, f, prefs).empty());
}

TEST_CASE("PluginLibrary: favoritos y recientes se guardan y se leen de la carpeta de datos", "[ui][plugins][prefs]")
{
    TempDir dir("prefs");
    MockPluginLibrary lib;
    const auto& catalog = lib.catalog();
    {
        LibraryPrefs prefs(dir.path);
        CHECK(prefs.persistent());
        CHECK_FALSE(prefs.load()); // todavia no hay archivo
        CHECK(prefs.toggleFavorite(keyOf(catalog[3].ref)));
        CHECK(prefs.toggleFavorite(keyOf(catalog[7].ref)));
        CHECK_FALSE(prefs.toggleFavorite(keyOf(catalog[3].ref))); // quitar
        for (std::size_t i = 0; i < 25; ++i)
            prefs.markUsed(keyOf(catalog[i].ref));
        prefs.markUsed(keyOf(catalog[10].ref)); // repetir lo sube al primer puesto sin duplicar
        CHECK(prefs.recent().size() == LibraryPrefs::kMaxRecent);
        CHECK(prefs.recentRank(keyOf(catalog[10].ref)) == 0);
        CHECK(prefs.recentRank(keyOf(catalog[0].ref)) == -1); // los mas viejos salen
    }
    REQUIRE(fs::exists(dir.path / LibraryPrefs::kFileName));
    LibraryPrefs again(dir.path);
    REQUIRE(again.load());
    CHECK(again.isFavorite(keyOf(catalog[7].ref)));
    CHECK_FALSE(again.isFavorite(keyOf(catalog[3].ref)));
    CHECK(again.favorites().size() == 1);
    CHECK(again.recent().size() == LibraryPrefs::kMaxRecent);
    CHECK(again.recentRank(keyOf(catalog[10].ref)) == 0);
    CHECK(again.recentRank(keyOf(catalog[24].ref)) == 1);
    CHECK_FALSE(fs::exists(dir.path / (std::string(LibraryPrefs::kFileName) + ".tmp")));
}

TEST_CASE("PluginLibrary: sin carpeta las preferencias viven en memoria y un archivo danado no rompe nada",
          "[ui][plugins][prefs]")
{
    MockPluginLibrary lib;
    LibraryPrefs memory;
    CHECK_FALSE(memory.persistent());
    CHECK(memory.toggleFavorite(keyOf(lib.catalog()[0].ref)));
    CHECK(memory.save()); // no hace nada, sin error
    CHECK_FALSE(memory.load());

    TempDir dir("prefs-bad");
    {
        std::ofstream out(dir.path / LibraryPrefs::kFileName, std::ios::binary);
        out << "{ esto no es json";
    }
    LibraryPrefs bad(dir.path);
    CHECK_FALSE(bad.load());
    CHECK(bad.favorites().empty());
    CHECK(bad.recent().empty());
    CHECK(bad.toggleFavorite(keyOf(lib.catalog()[0].ref))); // y se puede seguir usando: reescribe el archivo
    LibraryPrefs fixed(dir.path);
    CHECK(fixed.load());
    CHECK(fixed.favorites().size() == 1);
}

TEST_CASE("PluginLibrary: favoritos y recientes filtran y los recientes se ordenan por uso", "[ui][plugins][prefs]")
{
    MockPluginLibrary lib;
    const auto& catalog = lib.catalog();
    LibraryPrefs prefs;
    prefs.toggleFavorite(keyOf(catalog[5].ref));
    prefs.toggleFavorite(keyOf(catalog[1].ref));
    prefs.markUsed(keyOf(catalog[4].ref));
    prefs.markUsed(keyOf(catalog[9].ref));
    prefs.markUsed(keyOf(catalog[2].ref)); // el mas reciente

    LibraryFilter fav;
    fav.favoritesOnly = true;
    CHECK(filterPlugins(catalog, fav, prefs).size() == 2);

    LibraryFilter recent;
    recent.recentOnly = true;
    const auto rows = filterPlugins(catalog, recent, prefs);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0] == 2);
    CHECK(rows[1] == 9);
    CHECK(rows[2] == 4);

    fav.recentOnly = true; // ambos: ninguno es favorito y reciente a la vez
    CHECK(filterPlugins(catalog, fav, prefs).empty());
}

TEST_CASE("PluginLibrary: el orden es estable aunque el catalogo llegue desordenado", "[ui][plugins]")
{
    MockPluginLibrary lib;
    LibraryPrefs prefs;
    LibraryFilter all;
    const auto expected = [&](const std::vector<PluginDescription>& catalog)
    {
        std::vector<std::string> keys;
        for (const auto r : filterPlugins(catalog, all, prefs))
            keys.push_back(std::string(toString(catalog[r].ref.format)) + "/" + catalog[r].ref.uid);
        return keys;
    };
    const auto base = expected(lib.catalog());
    auto shuffled = lib.catalog();
    std::mt19937 rng(7);
    std::shuffle(shuffled.begin(), shuffled.end(), rng);
    // El mismo nombre en varios formatos (VST3/AU/CLAP) se desempata por formato y uid: el orden no depende de la
    // posicion de entrada.
    CHECK(expected(shuffled) == base);
    CHECK(expected(lib.catalog()) == base); // y repetirlo da lo mismo

    // Orden alfabetico sin acentos: "Armonizador" antes de "Bus Compresor".
    const auto rows = filterPlugins(lib.catalog(), all, prefs);
    for (std::size_t i = 1; i < rows.size(); ++i)
        CHECK(foldText(lib.catalog()[rows[i - 1]].ref.name) <= foldText(lib.catalog()[rows[i]].ref.name));
}

TEST_CASE("PluginLibrary: el escaneo avanza sin retroceder y termina con su resumen", "[ui][plugins][scan]")
{
    MockPluginLibrary lib;
    int notifications = 0;
    lib.setListener([&] { ++notifications; });
    CHECK_FALSE(lib.scanner().running);
    REQUIRE(lib.startScan(true) == CommandResult::Ok);
    CHECK(lib.scanner().running);
    CHECK(lib.scanner().filesTotal == MockPluginLibrary::kFilesFullScan);
    CHECK(lib.startScan(false) == CommandResult::NoChange); // ya hay uno en curso

    const auto seen = runScan(lib);
    REQUIRE_FALSE(seen.empty());
    CHECK(std::is_sorted(seen.begin(), seen.end()));
    CHECK_FALSE(lib.scanner().running);
    CHECK(lib.scanner().filesDone == lib.scanner().filesTotal);
    REQUIRE(lib.scanner().lastSummary.has_value());
    CHECK_FALSE(lib.scanner().lastSummary->cancelled);
    CHECK(lib.scanner().lastSummary->found == static_cast<int>(lib.catalog().size()));
    CHECK(lib.scanner().lastSummary->failed == 2);
    CHECK(lib.scanner().currentFile.empty());
    CHECK(notifications > 3);

    // Sin escaneo en curso, avanzar el reloj no hace nada.
    const int before = notifications;
    CHECK_FALSE(lib.advance(1.0));
    CHECK(notifications == before);

    // Un escaneo rapido tiene menos archivos (el resto sale de la cache).
    REQUIRE(lib.startScan(false) == CommandResult::Ok);
    CHECK(lib.scanner().filesTotal == MockPluginLibrary::kFilesQuickScan);
}

TEST_CASE("PluginLibrary: cancelar detiene el escaneo y lo deja anotado", "[ui][plugins][scan]")
{
    MockPluginLibrary lib;
    CHECK(lib.cancelScan() == CommandResult::NoChange); // nada que cancelar
    REQUIRE(lib.startScan(true) == CommandResult::Ok);
    lib.advance(1.5);
    const int done = lib.scanner().filesDone;
    CHECK(done > 0);
    CHECK(done < lib.scanner().filesTotal);
    CHECK_FALSE(lib.scanner().currentFile.empty());

    CHECK(lib.cancelScan() == CommandResult::Ok);
    CHECK_FALSE(lib.scanner().running);
    CHECK(lib.scanner().filesDone == done); // conserva lo avanzado
    REQUIRE(lib.scanner().lastSummary.has_value());
    CHECK(lib.scanner().lastSummary->cancelled);
    CHECK(lib.cancelScan() == CommandResult::NoChange);
    CHECK_FALSE(lib.advance(1.0)); // ya no avanza
    CHECK(lib.scanner().filesDone == done);

    // Y se puede volver a empezar desde cero.
    REQUIRE(lib.startScan(false) == CommandResult::Ok);
    CHECK(lib.scanner().filesDone == 0);
}

TEST_CASE("PluginLibrary: unblacklist saca el archivo y el siguiente escaneo lo reintenta", "[ui][plugins][scan]")
{
    MockPluginLibrary lib;
    const auto list = lib.blacklist();
    REQUIRE(list.size() == 2);
    const auto before = lib.catalog().size();

    CHECK(lib.unblacklist("C:/no/existe.vst3") == CommandResult::NotFound);
    REQUIRE(lib.unblacklist(list[0].path) == CommandResult::Ok); // el que se recupera
    CHECK(lib.blacklist().size() == 1);
    CHECK(lib.unblacklist(list[0].path) == CommandResult::NotFound);
    CHECK(lib.catalog().size() == before); // hasta escanear no cambia nada

    REQUIRE(lib.unblacklist(list[1].path) == CommandResult::Ok); // el que vuelve a fallar
    CHECK(lib.blacklist().empty());
    REQUIRE(lib.startScan(false) == CommandResult::Ok);
    runScan(lib);
    CHECK(lib.catalog().size() == before + 1);
    REQUIRE(lib.blacklist().size() == 1);
    CHECK(lib.blacklist()[0].path == list[1].path);
    CHECK(lib.scanner().lastSummary->failed == 1);
}

TEST_CASE("PluginLibrary: textos del escaner y de la lista negra", "[ui][plugins][scan]")
{
    ScannerState s;
    CHECK(scanFraction(s) == 0.0);
    CHECK(describeScanProgress(s) == "Preparando el escaneo\xE2\x80\xA6");
    s.running = true;
    s.filesTotal = 40;
    s.filesDone = 10;
    CHECK(scanFraction(s) == 0.25);
    CHECK(describeScanProgress(s) == "Escaneando 10 de 40");
    s.filesDone = 99; // nunca pasa de 1
    CHECK(scanFraction(s) == 1.0);

    ScanSummaryView v{38, 20, 2, false};
    CHECK(describeScanSummary(v) == "38 plugins \xC2\xB7 20 de la cach\xC3\xA9 \xC2\xB7 2 fallaron");
    v.cancelled = true;
    v.failed = 1;
    v.found = 1;
    CHECK(describeScanSummary(v) ==
          "Escaneo cancelado: 1 plugin \xC2\xB7 20 de la cach\xC3\xA9 \xC2\xB7 1 fall\xC3\xB3");

    CHECK(describeBlacklistReason("crashed") == "Se cerr\xC3\xB3 al cargarlo");
    CHECK(describeBlacklistReason("timedOut") == "Tard\xC3\xB3 demasiado en responder");
    CHECK(fileNameOf("C:/Plugins/Raros/Viejo.vst3") == "Viejo.vst3");
    CHECK(fileNameOf("C:\\Plugins\\Viejo.vst3") == "Viejo.vst3");
    CHECK(fileNameOf("solo") == "solo");
    CHECK(describeSidechain(0) == "Sin sidechain");
    CHECK(describeSidechain(1) == "Sidechain mono");
    CHECK(describeSidechain(2) == "Sidechain est\xC3\xA9reo");
}

TEST_CASE("PluginLibrary: addPlugin carga el plugin en el hueco pedido", "[ui][plugins][add]")
{
    auto engine = loadEngine(EditionLimits::unlimited());
    const auto& catalog = engine->catalog();
    const auto ref = catalog[3].ref;
    const auto before = engine->state().channels[0].slots.size();
    REQUIRE(before >= 2);

    REQUIRE(engine->addPlugin(ChannelId{1}, ref, 1) == CommandResult::Ok);
    const auto& slots = engine->state().channels[0].slots;
    REQUIRE(slots.size() == before + 1);
    CHECK(slots[1].label == ref.name);
    CHECK(slots[1].format == std::string(toString(ref.format)));
    CHECK(engine->state().usage.pluginInstances.used == static_cast<int>(engine->session().plugins.size()));

    // Al final (hueco = largo de la cadena) y al principio.
    REQUIRE(engine->addPlugin(ChannelId{1}, catalog[5].ref, static_cast<int>(slots.size())) == CommandResult::Ok);
    CHECK(engine->state().channels[0].slots.back().label == catalog[5].ref.name);
    REQUIRE(engine->addPlugin(ChannelId{2}, catalog[6].ref, 0) == CommandResult::Ok);
    CHECK(engine->state().channels[1].slots.front().label == catalog[6].ref.name);

    // Argumentos incoherentes: nada cambia.
    const auto total = engine->session().plugins.size();
    CHECK(engine->addPlugin(ChannelId{1}, ref, -1) == CommandResult::Invalid);
    CHECK(engine->addPlugin(ChannelId{1}, ref, 99) == CommandResult::Invalid);
    CHECK(engine->addPlugin(ChannelId{77}, ref, 0) == CommandResult::NotFound);
    CHECK(engine->session().plugins.size() == total);
}

TEST_CASE("PluginLibrary: el ancho de sidechain del catalogo pasa al slot cargado", "[ui][plugins][add]")
{
    auto engine = loadEngine(EditionLimits::unlimited());
    const PluginDescription* withKey = nullptr;
    const PluginDescription* withoutKey = nullptr;
    for (const auto& p : engine->catalog())
    {
        if (p.sidechainChannels > 0 && withKey == nullptr)
            withKey = &p;
        if (p.sidechainChannels == 0 && withoutKey == nullptr)
            withoutKey = &p;
    }
    REQUIRE(withKey != nullptr);
    REQUIRE(withoutKey != nullptr);
    REQUIRE(engine->addPlugin(ChannelId{4}, withKey->ref, 0) == CommandResult::Ok);
    CHECK_FALSE(engine->state().channels[3].slots.back().noSidechain);
    REQUIRE(engine->addPlugin(ChannelId{4}, withoutKey->ref, 1) == CommandResult::Ok);
    CHECK(engine->state().channels[3].slots.back().noSidechain);
}

TEST_CASE("PluginLibrary: addPlugin respeta el limite de plugins de Free", "[ui][plugins][add][limits]")
{
    auto engine = loadEngine(); // limites de referencia: 5 plugins
    const auto ref = engine->catalog()[0].ref;
    REQUIRE(engine->session().plugins.size() < 5);
    while (engine->session().plugins.size() < 5) // hasta llenar el cupo
        REQUIRE(engine->addPlugin(ChannelId{4}, ref, 0) == CommandResult::Ok);
    const auto stateBefore = engine->state();
    CHECK(engine->addPlugin(ChannelId{4}, ref, 0) == CommandResult::LimitReached);
    CHECK(engine->addPlugin(ChannelId{1}, ref, 0) == CommandResult::LimitReached);
    CHECK(engine->session().plugins.size() == 5);
    CHECK(engine->state().channels == stateBefore.channels); // el comando rechazado deja todo intacto
}

TEST_CASE("PluginLibrary: addPlugin en modo SHOW devuelve Locked y no cambia nada", "[ui][plugins][add][show]")
{
    auto engine = loadEngine(EditionLimits::unlimited());
    const auto ref = engine->catalog()[0].ref;
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    const auto before = engine->state().channels;
    CHECK(engine->addPlugin(ChannelId{1}, ref, 0) == CommandResult::Locked);
    CHECK(engine->state().channels == before);
    // Escanear y reintentar archivos si estan permitidos en SHOW (no tocan el audio del show).
    CHECK(engine->startScan(false) == CommandResult::Ok);
    CHECK(engine->cancelScan() == CommandResult::Ok);
    CHECK(engine->unblacklist(engine->blacklist()[0].path) == CommandResult::Ok);
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(engine->addPlugin(ChannelId{1}, ref, 0) == CommandResult::Ok);
}

TEST_CASE("PluginLibrary: MockEngine avisa a la biblioteca y anima el escaneo con update", "[ui][plugins][scan]")
{
    auto engine = loadEngine();
    int notifications = 0;
    engine->setLibraryListener([&] { ++notifications; });
    REQUIRE(engine->startScan(true) == CommandResult::Ok);
    double t = 10.0;
    engine->update(t); // el primer update fija el reloj
    for (int i = 0; i < 400 && engine->scanner().running; ++i)
    {
        t += 1.0 / 30.0;
        engine->update(t);
    }
    CHECK_FALSE(engine->scanner().running);
    CHECK(notifications > 5);
    // Un salto largo de reloj (pantalla bloqueada) se recorta: no completa el escaneo de golpe.
    REQUIRE(engine->startScan(true) == CommandResult::Ok);
    engine->update(t + 600.0);
    CHECK(engine->scanner().running);
    engine->setLibraryListener({});
}

TEST_CASE("WS-098: la lista negra de demostracion no ensena rutas de disco del equipo", "[ui][plugins][ws098]")
{
    MockPluginLibrary lib;
    REQUIRE(!lib.blacklist().empty());
    for (const auto& entry : lib.blacklist())
    {
        CHECK(entry.path.find("C:") == std::string::npos);
        CHECK(entry.path.find("/Users/") == std::string::npos);
        CHECK(entry.path.find('\\') == std::string::npos);
    }
}

// WS-230 (b) CA-b1: la interfaz no tiene su propia copia de la regla de la carpeta de datos: llama a la de core.
TEST_CASE("ws230b library prefs directory is the single data directory function of core", "[ws230b][library]")
{
    const auto previousNew = getEnv("BACKLINEDSP_DATA_DIR");
    const auto previousOld = getEnv("WORKSTAGE_DATA_DIR");
    const auto folder = fs::temp_directory_path() / "backlinedsp-ws230b-datos";
    setEnv("BACKLINEDSP_DATA_DIR", folder.string());
    unsetEnv("WORKSTAGE_DATA_DIR");
    CHECK(defaultLibraryPrefsDirectory() == folder);
    CHECK(defaultLibraryPrefsDirectory() == userDataDirectory());
    unsetEnv("BACKLINEDSP_DATA_DIR");
    setEnv("WORKSTAGE_DATA_DIR", folder.string()); // el alias antiguo también llega a la interfaz
    CHECK(defaultLibraryPrefsDirectory() == folder);
    CHECK(defaultLibraryPrefsDirectory() == userDataDirectory());
    // sin variable no hay una regla distinta: es la del sistema, la misma que la del motor
    unsetEnv("WORKSTAGE_DATA_DIR");
    CHECK(defaultLibraryPrefsDirectory() == defaultDataDirectories().current);
    if (previousNew.empty())
        unsetEnv("BACKLINEDSP_DATA_DIR");
    else
        setEnv("BACKLINEDSP_DATA_DIR", previousNew);
    if (previousOld.empty())
        unsetEnv("WORKSTAGE_DATA_DIR");
    else
        setEnv("WORKSTAGE_DATA_DIR", previousOld);
}
