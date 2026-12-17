// WS-300 (i1): extracción de los textos del Rack y de la vista general a claves (`app.rack.*`, `app.overview.*`).
// Lógica pura. Comprueba que (1) toda clave que el código del grupo pide existe en `es`; (2) los textos en español no
// cambian (plurales y plantillas con marcadores); (3) con `qps-ploc` los textos de la lógica del grupo salen entre
// ⟦ ⟧, también en las zonas que el comparador de capturas no vigila (columnas de medidores). Cada test fija el idioma
// él mismo y lo devuelve a `es` al terminar. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/OverviewLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
/// Devuelve la biblioteca al español al salir del caso, pase lo que pase.
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

constexpr const char* kOpen = "\xE2\x9F\xA6";  // «⟦»
constexpr const char* kClose = "\xE2\x9F\xA7"; // «⟧»

bool wrapped(const std::string& text)
{
    return text.rfind(kOpen, 0) == 0 && text.size() >= 3 && text.compare(text.size() - 3, 3, kClose) == 0;
}

bool hasMarks(const std::string& text)
{
    return text.find(kOpen) != std::string::npos && text.find(kClose) != std::string::npos;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

ChannelView input(std::uint32_t id, const std::string& name)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = name;
    return c;
}
} // namespace

TEST_CASE("ws300 i1 toda clave del grupo que el codigo pide existe en es", "[ws300][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex call(R"re(tr\(\s*"(app\.(?:rack|overview)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    int files = 0;
    for (const char* name :
         {"RackView", "ChannelColumn", "StripLogic", "RackLogic", "OutputSection", "OverviewView", "OverviewLogic",
          "BankBar", "BankLogic", "BudgetBarView", "DragLogic", "LevelMeter", "BigMeter", "BigFader", "Fader"})
        for (const auto& dir : {root / "core/ui/src", root / "core/ui/src/rack",
                                root / "core/ui/include/backlinedsp/ui", root / "core/ui/include/backlinedsp/ui/rack"})
            for (const char* ext : {".cpp", ".h"})
            {
                const auto file = dir / (std::string(name) + ext);
                if (!fs::exists(file))
                    continue;
                ++files;
                const auto text = readAll(file);
                for (std::sregex_iterator it(text.begin(), text.end(), call), end; it != end; ++it)
                    keys.insert((*it)[1].str());
            }
    CHECK(files >= 15);
    CHECK(keys.size() > 100); // lee de verdad las fuentes
    for (const auto& key : keys)
    {
        INFO(key);
        CHECK(i18n::has(key));
    }
}

TEST_CASE("ws300 i1 es no cambia: plurales, plantillas y marcadores del Rack", "[ws300][i18n]")
{
    // Vista general
    CHECK(overviewHeading(1, 0) == "1 canal \xC2\xB7 ninguno satur\xC3\xB3");
    CHECK(overviewHeading(22, 1) == "22 canales \xC2\xB7 1 satur\xC3\xB3");
    CHECK(overviewHeading(22, 3) == "22 canales \xC2\xB7 3 saturaron");
    CHECK(overviewButtonName(0, false) == "Todos los canales, vista general");
    CHECK(overviewButtonName(1, true) == "Todos los canales, vista general, 1 satur\xC3\xB3, seleccionado");
    CHECK(overviewButtonName(4, false) == "Todos los canales, vista general, 4 saturaron");
    OverviewTile tile;
    tile.number = 7;
    tile.name = "Voz";
    CHECK(tileAccessibleName(tile, true, true, true) == "Canal 7, Voz, satur\xC3\xB3, en solo, en mute");
    tile.kind = TileKind::Group;
    CHECK(tileAccessibleName(tile, false, false, false) == "Grupo 7, Voz");
    tile.kind = TileKind::Bus;
    CHECK(tileAccessibleName(tile, false, true, false) == "Bus 7, Voz, en mute");
    CHECK(tileMark(true, false) == "M");
    CHECK(tileMark(true, true) == "S");
    CHECK(tileMark(false, false).empty());

    // Bancos
    std::vector<ChannelView> channels;
    for (std::uint32_t i = 1; i <= 8; ++i)
        channels.push_back(input(i, "Ch" + std::to_string(i)));
    const auto banks = computeBanks(channels);
    REQUIRE(banks.size() == 3);
    CHECK(banks[0].spoken == "Banco 1 a 6");
    CHECK(banks[1].spoken == "Banco 7 a 8");
    CHECK(banks.back().label == "Todos");
    CHECK(banks.back().spoken == "Todos los canales, vista general");
    CHECK(bankAccessibleName(banks[0], BankActivity::Clip, {true, true}, true) ==
          "Banco 1 a 6, saturando, con solo, con mute, seleccionado");
    CHECK(markGlyph({true, false}) == "M");

    // Tira: pies de la columna y nombre accesible
    CHECK(outputCaption({}) == "Sal -");
    CHECK(outputCaption({3}) == "Sal 3");
    CHECK(outputCaption({1, 2, 3}) == "Sal 1-3");
    CHECK(outputCaption({1, 3}) == "Sal 1, 3");
    auto group = input(20, "Bateria");
    group.bus = true;
    group.busRole = BusRole::Group;
    CHECK(stripOriginCaption(group, -1, -1) == "GRUPO \xC2\xB7 sin canales");
    group.outSources = {ChannelId{1}};
    CHECK(stripOriginCaption(group, -1, -1) == "GRUPO \xC2\xB7 1 canal");
    group.outSources = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    CHECK(stripOriginCaption(group, -1, -1) == "GRUPO \xC2\xB7 3 canales");
    auto strip = input(2, "Voz");
    strip.in = {1};
    CHECK(sourceCaption(strip, -1) == "Ent 1");
    strip.in = {1, 2};
    CHECK(stripOriginCaption(strip, -1, -1) == "Ent 1-2 \xC2\xB7 est\xC3\xA9reo");
    strip.in = {};
    CHECK(sourceCaption(strip, -1) == "Sin entrada");
    strip.sends = {SendLine{}, SendLine{}};
    CHECK(sendsCaption(strip) == "Env\xC3\xADos: 2");
    CHECK(stripAccessibleName(strip, 2) == "Canal 2: Voz");
    strip.listenInputKnown = true;
    strip.listenInput = true;
    CHECK(stripAccessibleName(strip, 2) == "Canal 2: Voz, escuchando la entrada");
    CHECK(routeShowReason() == "Bloqueado por el modo SHOW: el routing no cambia durante el show");

    // Arrastre y deshacer
    CHECK(pluginLimitReason(3, 4) == "L\xC3\xADmite de la edici\xC3\xB3n: 3/4 plugins");
    RackUndo undo;
    undo.kind = UndoKind::CopyChain;
    undo.count = 1;
    CHECK(undoLabel(undo) == "Deshacer: copiar la cadena (1 plugin)");
    undo.count = 3;
    CHECK(undoLabel(undo) == "Deshacer: copiar la cadena (3 plugins)");
    undo.kind = UndoKind::Move;
    undo.label = "EQ";
    CHECK(undoLabel(undo) == "Deshacer: mover \xC2\xAB"
                             "EQ\xC2\xBB");

    // Resultados estándar
    CHECK(describeResult(CommandResult::NotFound) == "Elemento no encontrado");
    CHECK(describeResult(CommandResult::Locked) == "Bloqueado por el modo SHOW");
    CHECK(describeResult(CommandResult::LimitReached) == "L\xC3\xADmite de la edici\xC3\xB3n alcanzado");
    CHECK(describeResult(CommandResult::Invalid) == "Operaci\xC3\xB3n no v\xC3\xA1lida");
    CHECK(describeResult(CommandResult::Unsupported) == "A\xC3\xBAn no disponible");
}

TEST_CASE("ws300 i1 qps-ploc: la logica del Rack y de la vista general sale entre marcas", "[ws300][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));

    // Vista general (columnas de medidores y botón «Todos»: zonas fuera del comparador de capturas)
    CHECK(wrapped(overviewHeading(22, 0)));
    CHECK(wrapped(overviewHeading(22, 3)));
    CHECK(wrapped(overviewButtonName(2, true)));
    OverviewTile tile;
    tile.number = 3;
    tile.name = "Voz";
    CHECK(wrapped(tileAccessibleName(tile, true, true, true)));
    tile.kind = TileKind::Group;
    CHECK(wrapped(tileAccessibleName(tile, false, false, false)));
    tile.kind = TileKind::Bus;
    CHECK(wrapped(tileAccessibleName(tile, false, false, false)));
    CHECK(wrapped(tileMark(true, false)));
    CHECK(wrapped(tileMark(false, true)));

    // Bancos
    std::vector<ChannelView> channels;
    for (std::uint32_t i = 1; i <= 8; ++i)
        channels.push_back(input(i, "Ch" + std::to_string(i)));
    const auto banks = computeBanks(channels);
    REQUIRE(banks.size() == 3);
    CHECK(wrapped(banks[0].spoken));
    CHECK(wrapped(banks.back().label));
    CHECK(wrapped(banks.back().spoken));
    for (const auto activity : {BankActivity::Silent, BankActivity::Signal, BankActivity::Clip})
        CHECK(wrapped(bankAccessibleName(banks[0], activity, {true, true}, true)));
    CHECK(wrapped(markGlyph({false, true})));

    // Tira
    CHECK(wrapped(outputCaption({})));
    CHECK(wrapped(outputCaption({1, 2})));
    auto group = input(20, "Bateria");
    group.bus = true;
    group.busRole = BusRole::Group;
    CHECK(hasMarks(stripOriginCaption(group, -1, -1)));
    group.outSources = {ChannelId{1}, ChannelId{2}};
    CHECK(hasMarks(stripOriginCaption(group, -1, -1)));
    auto strip = input(2, "Voz");
    CHECK(wrapped(sourceCaption(strip, -1)));
    strip.in = {1, 2};
    CHECK(hasMarks(stripOriginCaption(strip, -1, -1)));
    strip.sends = {SendLine{}};
    CHECK(wrapped(sendsCaption(strip)));
    CHECK(wrapped(stripAccessibleName(strip, 1)));
    strip.listenInputKnown = true;
    strip.listenInput = true;
    CHECK(wrapped(stripAccessibleName(strip, 1)));
    CHECK(wrapped(routeShowReason()));
    CHECK(wrapped(stripListenText(10000, [](const std::string&) { return 1; })));

    // Arrastre
    CHECK(wrapped(pluginLimitReason(3, 4)));
    RackUndo undo;
    undo.kind = UndoKind::CopyChain;
    undo.count = 2;
    CHECK(wrapped(undoLabel(undo)));
    undo.kind = UndoKind::Copy;
    CHECK(wrapped(undoLabel(undo)));
    undo.kind = UndoKind::Move;
    CHECK(wrapped(undoLabel(undo)));

    // Resultados estándar y textos de la barra que salen de RackLogic
    for (const auto result : {CommandResult::NotFound, CommandResult::Locked, CommandResult::LimitReached,
                              CommandResult::Invalid, CommandResult::Unsupported})
        CHECK(wrapped(describeResult(result)));
}

TEST_CASE("ws300 i1 qps-ploc: los motivos de arrastre y del teclado salen entre marcas", "[ws300][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));

    DropInput in;
    in.fromLibrary = true;
    in.target = DropTarget{DropKind::Gap, 0};
    in.toEditable = true;
    in.toActive = true;
    in.pluginsMax = EditionLimits::kUnlimited;
    in.showMode = true;
    auto d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK(wrapped(d.reason));

    in.showMode = false;
    in.toEditable = false;
    d = decideDrop(in);
    CHECK(wrapped(d.reason));

    in.toEditable = true;
    d = decideDrop(in);
    REQUIRE(d.valid);
    CHECK(wrapped(d.hint)); // «Añadir aquí»

    in.target = DropTarget{DropKind::Card, 0};
    in.targetName = "A";
    in.draggedName = "B";
    d = decideDrop(in);
    REQUIRE(d.valid);
    CHECK(wrapped(d.hint)); // «Reemplazar»
    CHECK(wrapped(d.confirmText));
}

TEST_CASE("ws300 i1 ronda 3 las frases de la tira con aviso son plantillas completas", "[ws300][i18n]")
{
    auto strip = input(2, "Voz");
    strip.in = {1};
    CHECK(stripOriginCaption(strip, 4, 4) == "Ent 1 \xC2\xB7 mono");
    strip.in = {1, 2};
    CHECK(stripOriginCaption(strip, 4, 4) == "Ent 1-2 \xC2\xB7 est\xC3\xA9reo");
    strip.in = {1};
    strip.out = {3};
    CHECK(stripOriginCaption(strip, 4, 2) == "Ent 1 \xC2\xB7 Sal 3 no disponible");
    strip.out = {};
    strip.in = {5};
    CHECK(stripOriginCaption(strip, 2, 2) == "Ent 5 \xC2\xB7 no disponible");
    strip.bus = true;
    CHECK(stripOriginCaption(strip, 2, 2) == "BUS \xC2\xB7 Ent 5 \xC2\xB7 no disponible");
    strip.in = {1, 5};
    CHECK(sourceCaption(strip, 2) == "Ent 1, 5 \xC2\xB7 5 no disponible");

    RackState rack;
    auto ch = input(3, "Bajo");
    ch.out = {3};
    auto route = stripRoute(rack, ch, 60, 2);
    CHECK(route.out == "\xE2\x86\x92 Sal 3 \xC2\xB7 no disponible");
    CHECK(route.outShort == "\xE2\x86\x92 Sal 3 \xC2\xB7 n/d");
    CHECK(route.outMissing);
    ch.out = {1};
    route = stripRoute(rack, ch, 60, 2);
    CHECK(route.out == "\xE2\x86\x92 Sal 1");
    CHECK(route.outShort == route.out);
    ch.out = {};
    route = stripRoute(rack, ch, 60, 2);
    CHECK(route.out == "Sin salida");
    CHECK(route.outShort == route.out);

    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    ch.out = {3};
    route = stripRoute(rack, ch, 200, 2);
    CHECK(hasMarks(route.out));
    CHECK(hasMarks(route.outShort));
    strip.bus = false;
    strip.in = {1};
    CHECK(hasMarks(stripOriginCaption(strip, 4, 4)));
}
