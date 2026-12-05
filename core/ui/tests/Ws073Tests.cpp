// WS-073: lógica pura de la tarjeta y el mini-panel sobre datos reales: layoutStrip contra la tabla de topes del
// ADR-0010 (anexo C), miniaturas (base64, peticiones), estado de la tarjeta, parámetros clave del mini-panel y
// preferencias de UI (miniaturas, fijados). Sin JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/StripLayout.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <tuple>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct Row
{
    int hc;
    int nFull, nCompact, nK;
    int tFull, tCompact, tK;
    int cFull, cCompact;
};

// ADR-0010, anexo C, recalculada para el módulo de plugin de WS-180 (b): el alto lleno pasa de ctl + 12 a ctl + 20 (56
// -> 64 en Normal, 68 -> 76 en Táctil, 45 -> 56 en Compacto); las compactas (ctl) no cambian. `k` cambia sólo en Táctil
// donde el módulo más alto deja menos sitio al panel: Táctil pasa de k = 6 a 4 en 917 px y de 8 a 6 en 1002 px (el
// panel crece de 2 en 2 parámetros por fila de 56 + 4 px y el módulo ganó 8 px; Normal no cambia). Touch 640 no existe
// en la tabla (la columna ya no cabe): se salta con tFull = -1.
constexpr Row kTable[] = {
    {640, 3, 5, 0, -1, -1, -1, 5, 8},  {642, 3, 5, 2, 2, 2, 0, 5, 8},      {690, 4, 5, 4, 2, 3, 0, 5, 9},
    {720, 4, 6, 2, 3, 4, 0, 6, 10},    {722, 4, 6, 4, 3, 4, 0, 6, 10},     {786, 5, 7, 6, 3, 4, 2, 7, 11},
    {848, 5, 8, 8, 4, 5, 4, 7, 13},    {882, 6, 8, 8, 4, 6, 4, 8, 13},     {917, 6, 9, 8, 4, 6, 4, 8, 14},
    {1002, 7, 10, 8, 5, 7, 6, 10, 17}, {1362, 12, 17, 8, 9, 12, 8, 16, 27}};

int maxK(const LayoutMetrics& m, int hc, int cardWidth, int items = 10)
{
    std::vector<StripItem> list(static_cast<std::size_t>(items));
    StripLayoutInput in;
    in.clientHeight = hc;
    in.cardWidth = cardWidth;
    in.items = list;
    in.openIndex = 0;
    in.profileParams = 8;
    return layoutStrip(m, in).panelParams;
}
} // namespace

TEST_CASE("ws073 layout: Z, F and the full/compact caps match the ADR table (Normal, Touch, Compact)",
          "[ws073][layout]")
{
    const auto normal = layoutFor(Density::Normal, TextScale::Normal);
    const auto touch = layoutFor(Density::Touch, TextScale::Normal);
    const auto compact = layoutFor(Density::Compact, TextScale::Normal);
    for (const auto& row : kTable)
    {
        INFO("Hc = " << row.hc);
        const int zn = cardZoneHeight(normal, row.hc);
        CHECK(cardCapacity(normal, zn, CardForm::Full) == row.nFull);
        CHECK(cardCapacity(normal, zn, CardForm::Compact) == row.nCompact);
        const int zc = cardZoneHeight(compact, row.hc);
        CHECK(cardCapacity(compact, zc, CardForm::Full) == row.cFull);
        CHECK(cardCapacity(compact, zc, CardForm::Compact) == row.cCompact);
        if (row.tFull >= 0)
        {
            const int zt = cardZoneHeight(touch, row.hc);
            CHECK(cardCapacity(touch, zt, CardForm::Full) == row.tFull);
            CHECK(cardCapacity(touch, zt, CardForm::Compact) == row.tCompact);
        }
    }
}

TEST_CASE("ws073 layout: the mini-panel k of the ADR table comes out of layoutStrip", "[ws073][layout]")
{
    const auto normal = layoutFor(Density::Normal, TextScale::Normal);
    const auto touch = layoutFor(Density::Touch, TextScale::Normal);
    for (const auto& row : kTable)
    {
        INFO("Hc = " << row.hc);
        // 1024 y 1180 px de ancho: una columna; los demás, dos (el ADR calcula la columna k con esos anchos).
        const int width = row.hc == 640 ? 206 : (row.hc == 720 ? 245 : 430);
        CHECK(maxK(normal, row.hc, width) == row.nK);
        if (row.tFull >= 0)
            CHECK(maxK(touch, row.hc, row.hc == 720 ? 229 : 414) == row.tK);
    }
}

TEST_CASE("ws073 layout: all fit full, then all compact, then compact plus +N", "[ws073][layout]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    const int hc = 690; // Z = 273: 4 llenas, 5 compactas
    const auto run = [&](int count)
    {
        std::vector<StripItem> items(static_cast<std::size_t>(count));
        StripLayoutInput in;
        in.clientHeight = hc;
        in.cardWidth = 300;
        in.items = items;
        return layoutStrip(m, in);
    };
    const auto a = run(4);
    CHECK(a.form == CardForm::Full);
    CHECK(a.visible.size() == 4);
    CHECK(a.hidden == 0);
    CHECK_FALSE(a.addTarget); // 4 llenas ocupan 240 + 12 de 273: no queda sitio para «Añadir»

    const auto b = run(5);
    CHECK(b.form == CardForm::Compact);
    CHECK(b.visible.size() == 5);
    CHECK(b.hidden == 0);

    const auto c = run(7);
    CHECK(c.form == CardForm::Compact);
    CHECK(c.visible.size() == 4); // cap(compacta) - 1 = 4
    CHECK(c.hidden == 3);
    CHECK_FALSE(c.addTarget);
    CHECK(c.usedHeight <= c.cardZone);

    const auto none = run(0);
    CHECK(none.visible.empty());
    CHECK(none.hidden == 0);
    CHECK(none.addTarget);
}

TEST_CASE("ws073 layout: pinned plugins stay visible and the open one has priority", "[ws073][layout]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    std::vector<StripItem> items(8);
    items[6].pinned = true;
    items[7].pinned = true;
    StripLayoutInput in;
    in.clientHeight = 690; // cap(compacta) - 1 = 4 visibles
    in.cardWidth = 300;
    in.items = items;
    auto layout = layoutStrip(m, in);
    REQUIRE(layout.visible.size() == 4);
    CHECK(layout.visible == std::vector<int>{0, 1, 6, 7}); // fijados + los primeros de la cadena, en orden de cadena
    CHECK(layout.hidden == 4);

    // Con más fijados que sitio entran los primeros en orden de cadena.
    std::vector<StripItem> all(8);
    for (auto& i : all)
        i.pinned = true;
    in.items = all;
    layout = layoutStrip(m, in);
    CHECK(layout.visible == std::vector<int>{0, 1, 2, 3});

    // La tarjeta abierta va primero aunque no esté fijada.
    in.items = items;
    in.openIndex = 3;
    in.profileParams = 4;
    layout = layoutStrip(m, in);
    REQUIRE(layout.panelParams >= 2);
    CHECK(std::find(layout.visible.begin(), layout.visible.end(), 3) != layout.visible.end());
}

TEST_CASE("ws073 layout: opening a panel never changes F or Z and no panel means the card opens the screen",
          "[ws073][layout]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    std::vector<StripItem> items(5);
    StripLayoutInput in;
    in.clientHeight = 690;
    in.cardWidth = 300;
    in.items = items;
    const auto closed = layoutStrip(m, in);
    in.openIndex = 1;
    const auto open = layoutStrip(m, in);
    CHECK(open.fader == closed.fader);
    CHECK(open.cardZone == closed.cardZone);
    CHECK(open.panelParams == 4);
    CHECK(open.panelColumns == 2);
    CHECK(open.panelHeight == miniPanelHeight(m, 4, 2));
    CHECK(open.usedHeight <= open.cardZone);

    in.profileParams = 1; // WS-074: menos de 2 claves, el toque abre la pantalla
    CHECK(layoutStrip(m, in).panelParams == 0);
    in.profileParams = 4;
    in.clientHeight = 640;
    in.cardWidth = 206;
    CHECK(layoutStrip(m, in).panelParams == 0); // 1024 x 640 en Normal: no cabe ningun panel
}

TEST_CASE("ws073 layout: SHOW removes the add target and +N opens the plugin screen", "[ws073][layout]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal);
    std::vector<StripItem> items(2);
    StripLayoutInput in;
    in.clientHeight = 1002;
    in.cardWidth = 300;
    in.items = items;
    CHECK(layoutStrip(m, in).addTarget);
    in.showMode = true;
    const auto show = layoutStrip(m, in);
    CHECK_FALSE(show.addTarget);
    // WS-114 (b): con SHOW, «+N» también abre la Cadena (en sólo lectura): ya no hay un destino distinto
    // SHOW no recorta nada: el mini-panel sigue operativo.
    in.openIndex = 0;
    CHECK(layoutStrip(m, in).panelParams == 4);
}

// WS-180 (b): sustituye a «header fit of the more button and the thumbnail follows the card width». El módulo de plugin
// no lleva «⋯» ni miniatura del editor, sea cual sea el ancho de la tarjeta.
TEST_CASE("ws073 layout: the card header never carries the more button or the editor thumbnail", "[ws073][layout]")
{
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
    {
        const auto m = layoutFor(density, TextScale::Normal);
        for (int w = 150; w <= 500; ++w)
        {
            const auto fit = cardHeaderFit(m, w);
            CHECK_FALSE(fit.more);
            CHECK_FALSE(fit.thumbnail);
        }
    }
}

TEST_CASE("ws073 layout: miniPanelHeight is border + padding + rows and the columns follow paramMin", "[ws073][layout]")
{
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
    {
        const auto m = layoutFor(density, TextScale::Normal);
        for (int params = 2; params <= 8; ++params)
            for (int columns = 1; columns <= 2; ++columns)
            {
                const int rows = (params + columns - 1) / columns + 1;
                CHECK(miniPanelHeight(m, params, columns) ==
                      1 + 2 * m.stripPad + rows * m.ctl + (rows - 1) * m.cardGap);
            }
        CHECK(miniPanelColumns(m, 2 * m.paramMin + m.gap + 2 * m.stripPad) == 2);
        CHECK(miniPanelColumns(m, 2 * m.paramMin + m.gap + 2 * m.stripPad - 1) == 1);
    }
}

TEST_CASE("ws073 layout: the ADR width table (panel columns; no more button or thumbnail since WS-180 b) holds",
          "[ws073][layout]")
{
    struct Width
    {
        int width;
        bool more, thumbnail;
        int columns;
    };
    // Tabla «Anchos» del diseño: 4 tiras y una salida de 2 medidores, texto Normal. El ancho es el de la columna de
    // tarjetas. WS-180 (b): «⋯» y la miniatura del editor ya no existen en la cabecera (todo `false`); las columnas del
    // mini-panel siguen igual.
    const Width normal[] = {{206, false, false, 1}, {245, false, false, 1}, {270, false, false, 2},
                            {291, false, false, 2}, {310, false, false, 2}, {430, false, false, 2}};
    const Width touch[] = {{229, false, false, 1},
                           {254, false, false, 1},
                           {275, false, false, 1},
                           {294, false, false, 2},
                           {414, false, false, 2}};
    for (const auto& [density, table, count] : {std::tuple{Density::Normal, &normal[0], std::size(normal)},
                                                std::tuple{Density::Touch, &touch[0], std::size(touch)}})
    {
        const auto m = layoutFor(density, TextScale::Normal);
        for (std::size_t i = 0; i < count; ++i)
        {
            INFO(densityName(density) << " " << table[i].width);
            const auto fit = cardHeaderFit(m, table[i].width);
            CHECK(fit.more == table[i].more);
            CHECK(fit.thumbnail == table[i].thumbnail);
            CHECK(miniPanelColumns(m, table[i].width) == table[i].columns);
        }
    }
}

// Sanidad (oculta): imprime las tablas de topes y de anchos tal como salen de layoutStrip, para compararlas con
// ADR-0010, anexo C. Se lanza a mano: backlinedsp-rack-tests "[ws073-table]"
TEST_CASE("ws073 table dump: caps and key parameters from layoutStrip", "[.][ws073-table]")
{
    const auto normal = layoutFor(Density::Normal, TextScale::Normal);
    const auto touch = layoutFor(Density::Touch, TextScale::Normal);
    const auto compact = layoutFor(Density::Compact, TextScale::Normal);
    std::printf(
        "Hc    | Z(N) F(N) | Normal llenas/compactas k | Tactil llenas/compactas k | Compacto llenas/compactas\n");
    for (const auto& row : kTable)
    {
        const int zn = cardZoneHeight(normal, row.hc), zt = cardZoneHeight(touch, row.hc),
                  zc = cardZoneHeight(compact, row.hc);
        const int width = row.hc == 640 ? 206 : (row.hc == 720 ? 245 : 430);
        std::printf("%5d | %4d %4d | %2d / %2d  k=%d            | %2d / %2d  k=%d            | %2d / %2d\n", row.hc, zn,
                    faderHeight(normal, row.hc), cardCapacity(normal, zn, CardForm::Full),
                    cardCapacity(normal, zn, CardForm::Compact), maxK(normal, row.hc, width),
                    cardCapacity(touch, zt, CardForm::Full), cardCapacity(touch, zt, CardForm::Compact),
                    maxK(touch, row.hc, row.hc == 720 ? 229 : 414), cardCapacity(compact, zc, CardForm::Full),
                    cardCapacity(compact, zc, CardForm::Compact));
    }
    SUCCEED();
}

TEST_CASE("ws073 thumbnails: base64 decoding and request width", "[ws073][thumbnail]")
{
    const auto text = decodeBase64("SG9sYSBtdW5kbw==");
    REQUIRE(text);
    CHECK(std::string(text->begin(), text->end()) == "Hola mundo");
    const auto unpadded = decodeBase64("SG9sYQ");
    REQUIRE(unpadded);
    CHECK(std::string(unpadded->begin(), unpadded->end()) == "Hola");
    const auto bytes = decodeBase64("/9j/4AAQ");
    REQUIRE(bytes);
    CHECK(*bytes == std::vector<std::uint8_t>{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10});
    CHECK_FALSE(decodeBase64("SG9sYS*"));
    CHECK_FALSE(decodeBase64("A")); // longitud imposible
    CHECK(decodeBase64("")->empty());

    CHECK(thumbnailRequestWidth(1) == 64);
    CHECK(thumbnailRequestWidth(59) == 128);
    CHECK(thumbnailRequestWidth(75) == 192);
    CHECK(thumbnailRequestWidth(10000) == 640);
}

TEST_CASE("ws073 thumbnails: a request goes out once per revision and again only if more width is needed",
          "[ws073][thumbnail]")
{
    ThumbnailRequests requests;
    const PluginId plugin{3};
    SlotThumbnail published;
    CHECK_FALSE(requests.shouldRequest(plugin, published, 128, true)); // el motor no publica miniatura
    published = {1000, 640, 462, true};
    CHECK(requests.shouldRequest(plugin, published, 128, true));
    CHECK_FALSE(requests.shouldRequest(plugin, published, 128, false)); // preferencia «Miniaturas en el rack» = No
    requests.markRequested(plugin, 1000, 128);
    CHECK_FALSE(requests.shouldRequest(plugin, published, 128, true));
    CHECK_FALSE(requests.shouldRequest(plugin, published, 64, true)); // menos ancho: sirve la que hay
    CHECK(requests.shouldRequest(plugin, published, 192, true));      // la densidad creció: más ancho
    published.revision = 1001;
    CHECK(requests.shouldRequest(plugin, published, 128, true)); // otra revisión
    requests.markRequested(plugin, 1001, 128);
    requests.forget(plugin);
    CHECK(requests.size() == 0);
    CHECK(requests.shouldRequest(plugin, published, 128, true));
}

TEST_CASE("ws073 card: state precedence and reasons come from the real slot", "[ws073][card]")
{
    SlotView slot;
    slot.id = PluginId{1};
    slot.label = "EQ";
    slot.format = "VST3";
    CHECK(cardStateOf(slot, false) == CardState::Active);
    slot.bypass = true;
    CHECK(cardStateOf(slot, false) == CardState::Bypass);
    CHECK(cardStateOf(slot, true) == CardState::Sanitized); // la salida silenciada gana al bypass
    slot.instance = SlotInstance::Loading;
    CHECK(cardStateOf(slot, true) == CardState::Loading);
    slot.instance = SlotInstance::LoadFailed;
    CHECK(cardStateOf(slot, false) == CardState::Failed);
    CHECK(cardReasonOf(slot) == "No se pudo cargar");
    slot.instance = SlotInstance::NotInCatalog;
    CHECK(cardReasonOf(slot) == "No est\xc3\xa1 en el cat\xc3\xa1logo");
    slot.instance = SlotInstance::LayoutUnsupported;
    CHECK(cardReasonOf(slot) == "No admite este ancho de canal");
    slot.instance = SlotInstance::Ready;
    slot.missing = true;
    CHECK(cardStateOf(slot, false) == CardState::Failed);
    CHECK(cardReasonOf(slot) == "Falta el plugin");
    CHECK(cardLatencyOf(slot) < 0.0);
    slot.missing = false;
    slot.active = false;
    slot.instance = SlotInstance::None;
    CHECK(cardStateOf(slot, false) == CardState::Inactive);
    slot.active = true;
    slot.bypass = false;
    slot.instance = SlotInstance::Ready;
    slot.latencyMs = 1.5f;
    CHECK(cardLatencyOf(slot) == 1.5);
    slot.instance = SlotInstance::Loading;
    CHECK(cardLatencyOf(slot) < 0.0);
}

TEST_CASE("ws073 card: non finite blocks only count when the counter rises and expire", "[ws073][card]")
{
    SanitizeTracker tracker;
    const PluginId plugin{5};
    CHECK_FALSE(tracker.update(plugin, 7, 1000)); // el contador viene de antes de abrir la UI
    CHECK_FALSE(tracker.update(plugin, 7, 1100));
    CHECK(tracker.update(plugin, 8, 1200)); // sube: salida silenciada
    CHECK(tracker.anyActive(1300));
    CHECK(tracker.update(plugin, 8, 1200 + SanitizeTracker::kHoldMs - 1));
    CHECK_FALSE(tracker.update(plugin, 8, 1200 + SanitizeTracker::kHoldMs));
    CHECK_FALSE(tracker.anyActive(1200 + SanitizeTracker::kHoldMs));
    tracker.forget(plugin);
    CHECK_FALSE(tracker.active(plugin, 1300));
}

TEST_CASE("ws073 card: mini-panel parameters keep the key order and skip hidden or read only ones", "[ws073][card]")
{
    PluginDetail detail;
    detail.known = true;
    const auto make = [](std::uint32_t id, const char* name, int steps = 0)
    {
        ParamView p;
        p.id = ParamId{id};
        p.name = name;
        p.steps = steps;
        return p;
    };
    detail.params = {make(1, "Entrada"), make(2, "Banda 1|Ganancia"), make(3, "Interno"), make(4, "Reducci\xc3\xb3n"),
                     make(5, "Modo", 3)};
    detail.params[2].hidden = true;
    detail.params[3].readOnly = true;
    const auto params =
        miniPanelParams(detail, {ParamId{5}, ParamId{3}, ParamId{2}, ParamId{4}, ParamId{9}, ParamId{1}}, 8);
    REQUIRE(params.size() == 3);
    CHECK(params[0].id.value == 5);
    CHECK(params[1].id.value == 2);
    CHECK(params[2].id.value == 1);
    CHECK(miniPanelParams(detail, {ParamId{5}, ParamId{2}, ParamId{1}}, 2).size() == 2);
    CHECK(paramDisplayName("Banda 1|Ganancia") == "Ganancia");
    ParamView pan = make(7, "Pan");
    CHECK(paramIsBipolar(pan));
    CHECK_FALSE(paramIsBipolar(make(8, "Gain")));
}

TEST_CASE("ws073 prefs: thumbnails preference and pinned plugins persist per session", "[ws073][prefs]")
{
    const auto dir = fs::temp_directory_path() /
                     ("ws073-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    {
        UiPrefs prefs(dir);
        CHECK_FALSE(prefs.showThumbnails.has_value());
        prefs.showThumbnails = false;
        CHECK(prefs.setPinned("sesion-a", PluginId{3}, true));
        CHECK_FALSE(prefs.setPinned("sesion-a", PluginId{3}, true)); // ya estaba
        CHECK(prefs.setPinned("sesion-a", PluginId{4}, true));
        CHECK(prefs.setPinned("sesion-b", PluginId{3}, true));
        CHECK(prefs.setPinned("sesion-a", PluginId{4}, false));
        CHECK_FALSE(prefs.setPinned("sesion-c", PluginId{9}, false));
        CHECK(prefs.save());
    }
    UiPrefs loaded(dir);
    REQUIRE(loaded.load());
    REQUIRE(loaded.showThumbnails.has_value());
    CHECK_FALSE(*loaded.showThumbnails);
    CHECK(loaded.isPinned("sesion-a", PluginId{3}));
    CHECK_FALSE(loaded.isPinned("sesion-a", PluginId{4}));
    CHECK(loaded.isPinned("sesion-b", PluginId{3}));
    CHECK_FALSE(loaded.isPinned("sesion-z", PluginId{3}));
    CHECK(loaded.pinnedIn("sesion-a").size() == 1);
    CHECK_FALSE(resolveAppearance({}, loaded).showThumbnails);

    // Soltar el último fijado quita la sesión; el tope de sesiones elimina las más antiguas.
    CHECK(loaded.setPinned("sesion-b", PluginId{3}, false));
    CHECK(loaded.pinnedIn("sesion-b").empty());
    for (std::size_t i = 0; i < UiPrefs::kMaxPinSessions + 5; ++i)
        loaded.setPinned("s" + std::to_string(i), PluginId{1}, true);
    CHECK_FALSE(loaded.isPinned("sesion-a", PluginId{3}));
    CHECK(loaded.isPinned("s" + std::to_string(UiPrefs::kMaxPinSessions + 4), PluginId{1}));
    CHECK(resolveAppearance({}, UiPrefs{}).showThumbnails); // sin preferencia, Sí
    std::error_code ec;
    fs::remove_all(dir, ec);
}
