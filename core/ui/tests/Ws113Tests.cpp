// WS-113: lógica pura del panel de edición v3: navegación del panel (valor puro), pestañas de la cadena, selector de
// canal, reparto del ancho de las pestañas, ventanas flotantes (registro con tope, clave y posición recordada), textos
// del ajuste del editor al hueco, preferencias de posición de las ventanas, la orden de la paleta y la simulación de
// WS-115 en MockEngine. Sin JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
namespace fs = std::filesystem;

SlotView slot(std::uint32_t id, const char* label, const char* format = "VST3", bool bypass = false)
{
    SlotView s;
    s.id = PluginId{id};
    s.label = label;
    s.format = format;
    s.bypass = bypass;
    s.uid = std::string("uid-") + std::to_string(id);
    return s;
}

/// Canal 1 con tres plugins (1, 2, 3), canal 2 vacío y canal 3 con un plugin (4).
RackState sampleState()
{
    RackState st;
    ChannelView c1;
    c1.id = ChannelId{1};
    c1.name = "Voz";
    c1.slots = {slot(1, "Pro-Q 4"), slot(2, "TDR Nova", "VST3", true), slot(3, "Pro-C 3", "CLAP")};
    ChannelView c2;
    c2.id = ChannelId{2};
    c2.name = "Bajo";
    ChannelView c3;
    c3.id = ChannelId{3};
    c3.name = "Guitarra";
    c3.colourArgb = 0xFF5AA2FF;
    c3.slots = {slot(4, "Saturn 2")};
    st.channels = {c1, c2, c3};
    return st;
}

fs::path freshDir(const char* tag)
{
    const auto dir =
        fs::temp_directory_path() / (std::string("ws113-") + tag + "-" +
                                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    return dir;
}
} // namespace

// ---- Navegación ---------------------------------------------------------------------------------------------------
TEST_CASE("ws113 nav: el panel recuerda el origen, cuenta los cambios de plugin y al cerrar lo devuelve",
          "[ws113][nav]")
{
    PanelNav nav;
    CHECK_FALSE(nav.open());
    nav.switchTo(PluginId{2}, ChannelId{1}); // sin panel abierto no hace nada
    CHECK_FALSE(nav.open());

    nav.enter(PanelOrigin::Chain, PluginId{1}, ChannelId{1});
    CHECK(nav.open());
    CHECK(nav.origin() == PanelOrigin::Chain);
    CHECK(nav.plugin() == PluginId{1});
    CHECK(nav.switches() == 0);

    nav.switchTo(PluginId{2}, ChannelId{1});
    nav.switchTo(PluginId{2}, ChannelId{1}); // el mismo: no cuenta
    nav.switchTo(PluginId{4}, ChannelId{3});
    CHECK(nav.switches() == 2);
    CHECK(nav.plugin() == PluginId{4});
    CHECK(nav.channel() == ChannelId{3});
    CHECK(nav.origin() == PanelOrigin::Chain); // cambiar de pestaña o canal no cambia el origen

    nav.enter(PanelOrigin::Rack, PluginId{3}, ChannelId{1}); // ya abierto: conserva el origen
    CHECK(nav.origin() == PanelOrigin::Chain);
    nav.setOrigin(PanelOrigin::Rack);
    CHECK(nav.origin() == PanelOrigin::Rack);

    CHECK(nav.close() == PanelOrigin::Rack);
    CHECK_FALSE(nav.open());
    CHECK(nav.switches() == 0);
    CHECK_FALSE(nav.plugin().isValid());
    nav.enter(PanelOrigin::Rack, PluginId{1}, ChannelId{1});
    CHECK(nav.origin() == PanelOrigin::Rack); // una apertura nueva parte del origen que se le dice
}

// ---- Pestañas -----------------------------------------------------------------------------------------------------
TEST_CASE("ws113 tabs: la franja es la cadena del canal con el activo, el bypass y las ventanas flotantes",
          "[ws113][tabs]")
{
    const auto st = sampleState();
    const auto tabs = buildPanelTabs(st, PluginId{2}, {PluginId{3}});
    REQUIRE(tabs.size() == 3);
    CHECK(tabs[0].label == "Pro-Q 4");
    CHECK_FALSE(tabs[0].current);
    CHECK(tabs[1].current);
    CHECK(tabs[1].bypass);
    CHECK(tabs[2].floating);
    CHECK(tabs[2].format == "CLAP");
    CHECK(tabs[0].plugin == PluginId{1});
    // Otro canal: sólo su cadena
    CHECK(buildPanelTabs(st, PluginId{4}, {}).size() == 1);
    // Un plugin que no existe no tiene franja
    CHECK(buildPanelTabs(st, PluginId{99}, {}).empty());
}

TEST_CASE("ws113 tabs: el selector de canal lista todos, marca el actual y el vacio; elegir cae en el mismo slot",
          "[ws113][tabs]")
{
    const auto st = sampleState();
    const auto choices = buildChannelChoices(st, ChannelId{3});
    REQUIRE(choices.size() == 3);
    CHECK(choices[0].number == 1);
    CHECK(choices[1].empty);
    CHECK(choices[2].current);
    CHECK(choices[2].colourArgb == 0xFF5AA2FF);
    CHECK(choices[0].name == "Voz");

    // Mismo índice de slot si existe; si no, el último; un canal vacío no lleva a ningún plugin
    CHECK(pluginForChannelChoice(st, ChannelId{1}, 1) == std::optional<PluginId>(PluginId{2}));
    CHECK(pluginForChannelChoice(st, ChannelId{3}, 2) == std::optional<PluginId>(PluginId{4}));
    CHECK(pluginForChannelChoice(st, ChannelId{1}, 7) == std::optional<PluginId>(PluginId{3}));
    CHECK_FALSE(pluginForChannelChoice(st, ChannelId{2}, 0).has_value());
    CHECK_FALSE(pluginForChannelChoice(st, ChannelId{9}, 0).has_value());
}

TEST_CASE("ws113 tabs: la ventana del selector de canal contiene siempre el actual", "[ws113][tabs]")
{
    CHECK(channelWindowStart(4, 2, 8) == 0); // caben todos
    for (int count = 9; count <= 16; ++count)
        for (int current = 0; current < count; ++current)
        {
            const int start = channelWindowStart(count, current, 8);
            CHECK(start >= 0);
            CHECK(start + 8 <= count);
            CHECK(current >= start);
            CHECK(current < start + 8);
        }
}

TEST_CASE("ws113 tabs: planTabStrip reparte, estrecha y por ultimo desplaza dejando entera la activa", "[ws113][tabs]")
{
    // Caben a su ancho ideal
    auto plan = planTabStrip({100, 150, 120}, 800, 88, 440, 8, 1);
    REQUIRE(plan.tabs.size() == 3);
    CHECK_FALSE(plan.scrolls);
    CHECK(plan.tabs[0].x == 0);
    CHECK(plan.tabs[0].width == 100);
    CHECK(plan.tabs[1].x == 108);
    CHECK(plan.contentWidth == 100 + 8 + 150 + 8 + 120);
    for (const auto& t : plan.tabs)
        CHECK(t.visible);

    // No caben: se estrechan con un tope común, sin pasar de su ancho ni bajar del mínimo
    plan = planTabStrip({300, 300, 300}, 700, 88, 440, 8, 0);
    CHECK_FALSE(plan.scrolls);
    int sum = 0;
    for (const auto& t : plan.tabs)
    {
        CHECK(t.width >= 88);
        CHECK(t.width <= 300);
        sum += t.width;
    }
    CHECK(sum + 16 <= 700);
    CHECK(sum + 16 >= 700 - 3); // aprovecha el ancho

    // Ni al mínimo: se desplaza y la activa queda entera y visible, la que más a la derecha incluida
    std::vector<int> ideal(10, 200);
    for (int current = 0; current < 10; ++current)
    {
        plan = planTabStrip(ideal, 500, 88, 440, 8, current);
        REQUIRE(plan.tabs.size() == 10);
        CHECK(plan.scrolls);
        CHECK(plan.tabs[static_cast<std::size_t>(current)].visible);
        CHECK(plan.offset >= 0);
        CHECK(plan.offset <= plan.contentWidth - 500);
    }
    CHECK(planTabStrip({}, 500, 88, 440, 8, 0).tabs.empty());
}

// ---- Ventanas flotantes -------------------------------------------------------------------------------------------
TEST_CASE("ws113 float: el registro tiene tope de 8, no repite y cierra todas", "[ws113][float]")
{
    FloatingSet set;
    CHECK(set.limit() == 8);
    for (std::uint32_t i = 1; i <= 8; ++i)
        CHECK(set.open(PluginId{i}) == FloatingSet::Result::Opened);
    CHECK(set.full());
    CHECK(set.size() == 8);
    CHECK(set.open(PluginId{3}) == FloatingSet::Result::AlreadyOpen); // ya abierta: no cuenta contra el tope
    CHECK(set.open(PluginId{9}) == FloatingSet::Result::LimitReached);
    CHECK(set.size() == 8);
    CHECK(set.close(PluginId{5}));
    CHECK_FALSE(set.close(PluginId{5}));
    CHECK(set.open(PluginId{9}) == FloatingSet::Result::Opened);
    const auto all = set.closeAll();
    CHECK(all.size() == 8);
    CHECK(set.size() == 0);
    CHECK_FALSE(set.contains(PluginId{9}));
    CHECK(floatingLimitText(8) == "Hay 8 ventanas flotantes: cierra alguna para abrir otra");
}

TEST_CASE("ws113 float: prune quita las ventanas de plugins que ya no estan", "[ws113][float]")
{
    auto st = sampleState();
    FloatingSet set;
    set.open(PluginId{1});
    set.open(PluginId{4});
    CHECK(set.prune(st).empty());
    st.channels[2].slots.clear(); // el plugin 4 se quitó
    const auto gone = set.prune(st);
    REQUIRE(gone.size() == 1);
    CHECK(gone[0] == PluginId{4});
    CHECK(set.contains(PluginId{1}));
    CHECK_FALSE(set.contains(PluginId{4}));
}

TEST_CASE("ws113 float: la clave es formato, uid, canal e indice y no depende del id de instancia", "[ws113][float]")
{
    auto st = sampleState();
    const auto key = floatingKey(st, PluginId{2});
    REQUIRE(key.has_value());
    CHECK(*key == "vst3|uid-2|c1|s1");
    CHECK(*floatingKey(st, PluginId{3}) == "clap|uid-3|c1|s2");
    CHECK(*floatingKey(st, PluginId{4}) == "vst3|uid-4|c3|s0");
    // Otra sesión: los mismos plugins con otros ids de instancia dan la misma clave
    st.channels[0].slots[1].id = PluginId{77};
    CHECK(*floatingKey(st, PluginId{77}) == *key);
    // Sin uid se usa el nombre; sin nada, no hay clave
    st.channels[2].slots[0].uid.clear();
    CHECK(*floatingKey(st, PluginId{4}) == "vst3|Saturn 2|c3|s0");
    st.channels[2].slots[0].label.clear();
    CHECK_FALSE(floatingKey(st, PluginId{4}).has_value());
    CHECK_FALSE(floatingKey(st, PluginId{500}).has_value());
}

TEST_CASE("ws113 float: la ventana vuelve a su sitio si se ve y si no cae en cascada", "[ws113][float]")
{
    const std::vector<FloatRect> areas{{0, 0, 1920, 1040}, {1920, 0, 1280, 760}};
    // Posición recordada a la vista: se respeta
    auto at = planFloatingWindow(FloatRect{300, 200, 900, 600}, 0, 0, areas, 0);
    CHECK(at.x == 300);
    CHECK(at.y == 200);
    // En la segunda pantalla también
    at = planFloatingWindow(FloatRect{2100, 100, 800, 500}, 0, 0, areas, 0);
    CHECK(at.x == 2100);
    // Recordada en una pantalla que ya no está: cascada desde la principal
    at = planFloatingWindow(FloatRect{5000, 200, 900, 600}, 0, 0, areas, 0);
    CHECK(at.x == 40);
    CHECK(at.y == 40);
    at = planFloatingWindow(std::nullopt, 0, 0, areas, 3);
    CHECK(at.x == 40 + 3 * 32);
    CHECK(at.y == 40 + 3 * 32);
    // La cascada da la vuelta a las 8 ventanas
    CHECK(planFloatingWindow(std::nullopt, 0, 0, areas, 8).x == 40);
    // Con tamaño natural conocido, la ventana entera cabe en el área
    at = planFloatingWindow(FloatRect{1700, 900, 900, 600}, 800, 600, areas, 0);
    CHECK(at.x + 800 <= 1920);
    CHECK(at.y + 600 <= 1040);
    // Sin pantallas conocidas (motor sin escritorio): lo recordado tal cual
    CHECK(planFloatingWindow(FloatRect{12, 34, 1, 1}, 0, 0, {}, 0).x == 12);
}

// ---- Ajuste del editor --------------------------------------------------------------------------------------------
TEST_CASE("ws113 fit: los textos dicen al X por ciento o desplazable y nada si cabe", "[ws113][fit]")
{
    CHECK(fitStateOf(1.0, false) == FitState::Natural);
    CHECK(fitStateOf(0.996, false) == FitState::Natural);
    CHECK(fitStateOf(0.8, false) == FitState::Scaled);
    CHECK(fitStateOf(0.5, true) == FitState::Scrollable);
    CHECK(fitStateOf(1.0, true) == FitState::Scrollable);
    CHECK(fitCaption(1.0, false).empty());
    CHECK(fitCaption(0.8, false) == "al 80 %");
    CHECK(fitCaption(0.6000000000000001, false) == "al 60 %");
    CHECK(fitCaption(0.5, true) == "desplazable");
    CHECK(activeTabTitle("Pro-Q 4", "VST3", 1.0, false) == "Pro-Q 4 \xc2\xb7 VST3");
    CHECK(activeTabTitle("Pro-Q 4", "VST3", 0.8, false) == "Pro-Q 4 \xc2\xb7 VST3 \xc2\xb7 al 80 %");
    CHECK(activeTabTitle("Pro-Q 4", "", 0.5, true) == "Pro-Q 4 \xc2\xb7 desplazable");
}

TEST_CASE("ws113 mock: la simulacion de WS-115 publica el tamano natural, escala, recorta y respeta fit none",
          "[ws113][fit][mock]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    const PluginId id{3};
    REQUIRE(engine->pluginDetail(id).hasEditor);
    CHECK_FALSE(engine->pluginDetail(id).editorSize.known); // sin tamaño publicado hasta que el motor lo sepa

    engine->setEditorNaturalSize(id, 1600, 1000);
    const auto size = engine->pluginDetail(id).editorSize;
    CHECK(size.known);
    CHECK(size.width == 1600);
    CHECK(size.height == 1000);
    CHECK_FALSE(size.resizable);

    EditorPlacement hueco;
    hueco.x = 0;
    hueco.y = 0;
    hueco.width = 1256;
    hueco.height = 644;
    hueco.fullscreen = false;
    hueco.frame = EditorFrame::None;
    REQUIRE(engine->openEditor(id, hueco, EditorFocus{}) == CommandResult::Ok);
    auto detail = engine->pluginDetail(id);
    CHECK(detail.placement.scale == Approx(0.6)); // min(1256/1600, 644/1000) = 0,644 -> 0,60
    CHECK_FALSE(detail.placement.clipped);
    CHECK(fitCaption(detail.placement.scale, detail.placement.clipped) == "al 60 %");

    // Un hueco mucho menor: ya ni escalado cabe (0,5 mínimo) y se recorta
    auto small = hueco;
    small.width = 600;
    small.height = 400;
    REQUIRE(engine->showEditorAt(id, small, EditorFocus{}) == CommandResult::Ok);
    detail = engine->pluginDetail(id);
    CHECK(detail.placement.clipped);
    CHECK(detail.placement.scale == Approx(0.5));

    // Ventana flotante: tamaño propio, sin escala (fit none)
    REQUIRE(engine->closeEditor(id) == CommandResult::Ok);
    EditorPlacement flotante;
    flotante.x = 50;
    flotante.y = 60;
    flotante.fullscreen = false;
    flotante.frame = EditorFrame::Native;
    flotante.fit = EditorFit::None;
    REQUIRE(engine->openEditor(id, flotante, EditorFocus{}) == CommandResult::Ok);
    detail = engine->pluginDetail(id);
    CHECK(detail.placement.width == 1600);
    CHECK(detail.placement.height == 1000);
    CHECK(detail.placement.scale == Approx(1.0));
    CHECK(detail.placement.frame == "native");

    // El usuario la arrastra y la cierra con su marco
    engine->simulateEditorMoved(id, 300, 220);
    CHECK(engine->pluginDetail(id).placement.x == 300);
    engine->simulateEditorClosedByUser(id, false);
    CHECK(engine->pluginDetail(id).editor == EditorStatus::Hidden);
    engine->simulateEditorClosedByUser(id, true);
    CHECK(engine->pluginDetail(id).editor == EditorStatus::Closed);
}

// ---- Preferencias -------------------------------------------------------------------------------------------------
TEST_CASE("ws113 prefs: la posicion de cada ventana flotante se guarda por clave y sobrevive a otras preferencias",
          "[ws113][prefs]")
{
    const auto dir = freshDir("pos");
    {
        UiPrefs prefs(dir);
        prefs.density = Density::Touch;
        CHECK_FALSE(prefs.floatPosition("vst3|uid-1|c1|s0").has_value());
        CHECK(prefs.setFloatPosition("vst3|uid-1|c1|s0", {120, 80, 900, 600}));
        CHECK_FALSE(prefs.setFloatPosition("vst3|uid-1|c1|s0", {120, 80, 900, 600})); // igual: nada cambió
        CHECK(prefs.setFloatPosition("vst3|uid-1|c1|s0", {130, 80, 900, 600}));
        CHECK(prefs.setFloatPosition("clap|uid-9|c2|s3", {-1800, 40, 700, 500})); // segunda pantalla a la izquierda
        CHECK_FALSE(prefs.setFloatPosition("", {1, 2, 3, 4}));
        REQUIRE(prefs.save());
    }
    UiPrefs loaded(dir);
    REQUIRE(loaded.load());
    CHECK(loaded.density == Density::Touch);
    const auto a = loaded.floatPosition("vst3|uid-1|c1|s0");
    REQUIRE(a.has_value());
    CHECK(a->x == 130);
    CHECK(a->width == 900);
    const auto b = loaded.floatPosition("clap|uid-9|c2|s3");
    REQUIRE(b.has_value());
    CHECK(b->x == -1800);
    CHECK_FALSE(loaded.floatPosition("otra").has_value());
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("ws113 prefs: se guardan como mucho 128 posiciones y caen las mas viejas", "[ws113][prefs]")
{
    UiPrefs prefs;
    for (std::size_t i = 0; i < UiPrefs::kMaxFloatPositions + 10; ++i)
        prefs.setFloatPosition("k" + std::to_string(i), {static_cast<int>(i), 0, 100, 100});
    CHECK_FALSE(prefs.floatPosition("k0").has_value());
    CHECK_FALSE(prefs.floatPosition("k9").has_value());
    CHECK(prefs.floatPosition("k10").has_value());
    CHECK(prefs.floatPosition("k" + std::to_string(UiPrefs::kMaxFloatPositions + 9)).has_value());
}

// ---- Paleta -------------------------------------------------------------------------------------------------------
TEST_CASE("ws113 palette: Cerrar todas las ventanas solo aparece con ventanas flotantes abiertas", "[ws113][palette]")
{
    const RackState st = sampleState();
    const KeyMap keys = KeyMap::defaults();
    const auto count = [&](int floating)
    {
        const auto commands = buildPaletteCommands(st, true, keys, false, floating);
        int n = 0;
        for (const auto& c : commands)
            n += c.action == PaletteAction::CloseFloating ? 1 : 0;
        return n;
    };
    CHECK(count(0) == 0);
    CHECK(count(1) == 1);
    CHECK(count(5) == 1);
    const auto commands = buildPaletteCommands(st, true, keys, false, 3);
    for (const auto& c : commands)
        if (c.action == PaletteAction::CloseFloating)
            CHECK(c.title.find("(3)") != std::string::npos);
    // También con SHOW activo (es una preferencia de pantalla, no toca el audio)
    auto show = st;
    show.showMode = true;
    int n = 0;
    for (const auto& c : buildPaletteCommands(show, true, keys, false, 2))
        n += c.action == PaletteAction::CloseFloating ? 1 : 0;
    CHECK(n == 1);
}
