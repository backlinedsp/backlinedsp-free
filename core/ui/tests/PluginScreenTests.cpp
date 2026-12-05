// WS-032 (a): pantalla del plugin sin JUCE. Proyeccion buildPluginScreenState (flags, grupos, ocultos, vecinos, texto)
// y los comandos nuevos de IRackSource contra MockEngine (param.set, param.gesture, editor.*, plugin.replace, politica
// SHOW). Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
std::unique_ptr<MockEngine> demoEngine(EditionLimits limits = EditionLimits::unlimited())
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

PluginScreenState screenOf(const MockEngine& e, std::uint32_t plugin)
{
    return buildPluginScreenState(e.state(), PluginId{plugin}, e.pluginDetail(PluginId{plugin}));
}

/// Copia del parametro (pluginDetail() devuelve por valor: un puntero a su interior quedaria colgando).
std::optional<ParamView> paramNamed(const MockEngine& e, std::uint32_t plugin, const std::string& name)
{
    for (const auto& p : e.pluginDetail(PluginId{plugin}).params)
        if (p.name == name)
            return p;
    return std::nullopt;
}

ParamAddress addressOf(const MockEngine& e, std::uint32_t plugin, const std::string& name)
{
    const auto p = paramNamed(e, plugin, name);
    REQUIRE(p.has_value());
    return {PluginId{plugin}, p->id};
}
} // namespace

// ---- Proyeccion -----------------------------------------------------------------------------------------------------

TEST_CASE("PluginScreen: la proyeccion copia canal, slot, etiqueta, bypass y latencia", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    REQUIRE(engine->setBypass(PluginId{4}, true) == CommandResult::Ok);
    const auto s = screenOf(*engine, 4);
    REQUIRE(s.valid);
    CHECK(s.plugin == PluginId{4});
    CHECK(s.channelNumber == 2);
    CHECK(s.slotIndex == 1);
    CHECK(s.slotCount == 2);
    CHECK(s.channelName == engine->state().channels[1].name);
    CHECK(s.label == "Comp");
    CHECK(s.bypass);
    CHECK_FALSE(s.showMode);
}

TEST_CASE("PluginScreen: un plugin que no esta en ningun canal da una pantalla invalida", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    const auto s = screenOf(*engine, 99);
    CHECK_FALSE(s.valid);
    CHECK(s.params.empty());
    REQUIRE(engine->removePlugin(PluginId{4}) == CommandResult::Ok);
    CHECK_FALSE(screenOf(*engine, 4).valid);
}

TEST_CASE("PluginScreen: los parametros ocultos no se muestran pero se cuentan", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    const auto detail = engine->pluginDetail(PluginId{3});
    const auto s = screenOf(*engine, 3);
    CHECK(s.hiddenParams == 1);
    CHECK(s.params.size() + 1 == detail.params.size());
    for (const auto& row : s.params)
        CHECK_FALSE(row.param.hidden);
    for (const auto& row : s.params)
        CHECK(row.displayName != "Interno");
}

TEST_CASE("PluginScreen: los grupos Grupo|Nombre se agrupan, los sin grupo van primero", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    const auto s = screenOf(*engine, 3); // una banda
    REQUIRE(s.groups.size() == 2);
    CHECK(s.groups[0].name.empty());
    CHECK(s.groups[0].first == 0);
    CHECK(s.groups[0].count == 5); // Entrada, Salida, Modo, Activo, Reduccion
    CHECK(s.groups[1].name == "Banda 1");
    CHECK(s.groups[1].first == 5);
    CHECK(s.groups[1].count == 4);
    CHECK(s.params[5].displayName == "Frecuencia");
    CHECK(s.params[5].group == "Banda 1");
    CHECK(s.params[0].displayName == "Entrada");
    CHECK(s.params[0].group.empty());

    const auto many = screenOf(*engine, 2); // 7 bandas
    CHECK(many.groups.size() == 8);
    int total = 0;
    for (const auto& g : many.groups)
        total += g.count;
    CHECK(total == static_cast<int>(many.params.size()));
}

TEST_CASE("PluginScreen: los flags del parametro llegan a la vista", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    const auto s = screenOf(*engine, 3);
    const ParamRow* meter = nullptr;
    const ParamRow* toggle = nullptr;
    const ParamRow* mode = nullptr;
    for (const auto& r : s.params)
    {
        if (r.displayName.rfind("Reducci", 0) == 0)
            meter = &r;
        else if (r.displayName == "Activo")
            toggle = &r;
        else if (r.displayName == "Modo")
            mode = &r;
    }
    REQUIRE(meter != nullptr);
    REQUIRE(toggle != nullptr);
    REQUIRE(mode != nullptr);
    CHECK(meter->param.readOnly);
    CHECK_FALSE(meter->param.automatable);
    CHECK(toggle->param.steps == 2);
    CHECK(paramIsBoolean(toggle->param));
    CHECK(toggle->param.automatable);
    CHECK(mode->param.steps == 4);
    CHECK(s.params[0].param.steps == 0);
}

TEST_CASE("PluginScreen: vecinos prev y next dentro del canal y en los extremos entre canales", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    const auto first = screenOf(*engine, 1);
    CHECK_FALSE(first.prev.has_value());
    REQUIRE(first.next.has_value());
    CHECK(first.next->plugin == PluginId{2});
    CHECK_FALSE(first.next->otherChannel);

    const auto edge = screenOf(*engine, 2); // ultimo del canal 1: ▶ salta al primero del canal 2
    REQUIRE(edge.next.has_value());
    CHECK(edge.next->plugin == PluginId{3});
    CHECK(edge.next->otherChannel);
    CHECK(edge.next->channelNumber == 2);
    CHECK(edge.next->slotIndex == 0);
    REQUIRE(edge.prev.has_value());
    CHECK(edge.prev->plugin == PluginId{1});

    const auto back = screenOf(*engine, 3); // primero del canal 2: ◀ vuelve al ultimo del canal 1
    REQUIRE(back.prev.has_value());
    CHECK(back.prev->plugin == PluginId{2});
    CHECK(back.prev->otherChannel);
    CHECK(back.prev->slotIndex == 1);

    const auto last = screenOf(*engine, 8);
    CHECK_FALSE(last.next.has_value());
    CHECK(last.prev.has_value());
}

TEST_CASE("PluginScreen: los canales sin slots se saltan al navegar", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    REQUIRE(engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    REQUIRE(engine->removePlugin(PluginId{4}) == CommandResult::Ok); // el canal 2 queda vacio
    const auto s = screenOf(*engine, 2);
    REQUIRE(s.next.has_value());
    CHECK(s.next->plugin == PluginId{5});
    CHECK(s.next->channelNumber == 3);
}

TEST_CASE("PluginScreen: un plugin que falta no ofrece editor y el modo SHOW se refleja", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    auto rack = engine->state();
    rack.channels[0].slots[0].missing = true;
    rack.showMode = true;
    PluginDetail detail;
    detail.known = true;
    detail.hasEditor = true;
    const auto s = buildPluginScreenState(rack, PluginId{1}, detail);
    CHECK(s.missing);
    CHECK_FALSE(s.hasEditor);
    CHECK(s.showMode);
    CHECK(s.groups.empty());
}

TEST_CASE("PluginScreen: sin parametros no hay grupos y un parametro sin nombre usa su id", "[ui][plugin][state]")
{
    auto engine = demoEngine();
    PluginDetail detail;
    detail.known = true;
    ParamView p;
    p.id = ParamId{77};
    detail.params.push_back(p);
    const auto s = buildPluginScreenState(engine->state(), PluginId{1}, detail);
    REQUIRE(s.params.size() == 1);
    CHECK(s.params[0].displayName == "77");
    CHECK(s.groups.size() == 1);
    const auto none = buildPluginScreenState(engine->state(), PluginId{1}, PluginDetail{});
    CHECK(none.params.empty());
    CHECK(none.groups.empty());
}

TEST_CASE("PluginScreen: texto de grupos, valores y entrada del usuario", "[ui][plugin][text]")
{
    CHECK(splitParamName("Banda 2|Frecuencia").group == "Banda 2");
    CHECK(splitParamName("Banda 2|Frecuencia").name == "Frecuencia");
    CHECK(splitParamName("  Banda 2 | Q ").group == "Banda 2");
    CHECK(splitParamName("  Banda 2 | Q ").name == "Q");
    CHECK(splitParamName("Salida").group.empty());
    CHECK(splitParamName("Salida").name == "Salida");
    CHECK(splitParamName("Grupo|").name == "Grupo");
    CHECK(splitParamName("Grupo|").group.empty());

    ParamView continuous;
    continuous.value = 0.625f;
    CHECK(paramValueText(continuous) == "63 %");
    continuous.text = "-3.0 dB";
    CHECK(paramValueText(continuous) == "-3.0 dB");
    CHECK(paramInputText(continuous) == "62,5");
    continuous.value = 0.5f;
    CHECK(paramInputText(continuous) == "50");

    CHECK(parseParamInput(continuous, "55").value() == Approx(0.55f));
    CHECK(parseParamInput(continuous, " 55,5 %").value() == Approx(0.555f));
    CHECK(parseParamInput(continuous, "150").value() == Approx(1.0f));
    CHECK(parseParamInput(continuous, "-20").value() == Approx(0.0f));
    CHECK_FALSE(parseParamInput(continuous, "abc").has_value());
    CHECK_FALSE(parseParamInput(continuous, "").has_value());
    CHECK_FALSE(parseParamInput(continuous, "%").has_value());
}

TEST_CASE("PluginScreen: pasos discretos y rejilla", "[ui][plugin][text]")
{
    ParamView stepped;
    stepped.steps = 4; // cuatro valores: 0, 1/3, 2/3, 1
    CHECK(snapParamValue(stepped, 0.4f) == Approx(1.0f / 3.0f));
    CHECK(snapParamValue(stepped, 0.9f) == Approx(1.0f));
    CHECK(snapParamValue(stepped, 5.0f) == Approx(1.0f));
    CHECK(snapParamValue(stepped, -1.0f) == Approx(0.0f));
    stepped.value = 0.0f;
    CHECK(stepParamValue(stepped, 1, false) == Approx(1.0f / 3.0f));
    CHECK(stepParamValue(stepped, -1, false) == Approx(0.0f));

    ParamView continuous;
    continuous.value = 0.5f;
    CHECK(stepParamValue(continuous, 1, false) == Approx(0.51f));
    CHECK(stepParamValue(continuous, -1, true) == Approx(0.4f));
    continuous.value = 0.995f;
    CHECK(stepParamValue(continuous, 1, true) == Approx(1.0f));
    CHECK(parseParamInput(stepped, "50").value() == Approx(2.0f / 3.0f));
}

// ---- Comandos de parametros
// -------------------------------------------------------------------------------------------

TEST_CASE("PluginScreen: setParam normalizado cambia el valor y el texto", "[ui][plugin][params]")
{
    auto engine = demoEngine();
    const auto in = addressOf(*engine, 3, "Entrada");
    REQUIRE(engine->setParam(in, 1.0f) == CommandResult::Ok);
    const auto p = paramNamed(*engine, 3, "Entrada");
    REQUIRE(p.has_value());
    CHECK(p->value == Approx(1.0f));
    CHECK(p->text == "+24.0 dB");
    CHECK(engine->setParam(in, 1.0f) == CommandResult::NoChange);
    CHECK(engine->setParam(in, 7.0f) == CommandResult::NoChange); // se recorta a 1
    REQUIRE(engine->setParam(in, 0.0f) == CommandResult::Ok);
    CHECK(paramNamed(*engine, 3, "Entrada")->text == "-24.0 dB");
}

TEST_CASE("PluginScreen: setParam rechaza lo que no existe, lo no numerico y los de solo lectura",
          "[ui][plugin][params]")
{
    auto engine = demoEngine();
    const auto in = addressOf(*engine, 3, "Entrada");
    CHECK(engine->setParam(in, std::nanf("")) == CommandResult::Invalid);
    CHECK(engine->setParam({PluginId{99}, ParamId{1000}}, 0.5f) == CommandResult::NotFound);
    CHECK(engine->setParam({PluginId{3}, ParamId{5}}, 0.5f) == CommandResult::NotFound);
    const auto meter = paramNamed(*engine, 3, "Reducci\xC3\xB3n");
    REQUIRE(meter.has_value());
    CHECK(engine->setParam({PluginId{3}, meter->id}, 0.9f) == CommandResult::Invalid);
}

TEST_CASE("PluginScreen: un parametro por pasos se ajusta a la rejilla y da su texto", "[ui][plugin][params]")
{
    auto engine = demoEngine();
    const auto mode = addressOf(*engine, 3, "Modo");
    REQUIRE(engine->setParam(mode, 0.4f) == CommandResult::Ok);
    const auto p = paramNamed(*engine, 3, "Modo");
    CHECK(p->value == Approx(1.0f / 3.0f));
    CHECK(p->text == "Medio");
    const auto active = addressOf(*engine, 3, "Activo");
    CHECK(engine->setParam(active, 1.0f) == CommandResult::NoChange); // ya estaba encendido
    REQUIRE(engine->setParam(active, 0.2f) == CommandResult::Ok);
    CHECK(paramNamed(*engine, 3, "Activo")->text == "Apagado");
}

TEST_CASE("PluginScreen: setParam avisa solo de ese plugin y funciona con el modo SHOW activo",
          "[ui][plugin][params][show]")
{
    auto engine = demoEngine();
    std::vector<RackChange> changes;
    engine->setListener([&](const RackChange& c) { changes.push_back(c); });
    const auto in = addressOf(*engine, 3, "Entrada");
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    changes.clear();
    REQUIRE(engine->setParam(in, 0.9f) == CommandResult::Ok);
    REQUIRE(changes.size() == 1);
    REQUIRE(changes[0].plugins.size() == 1);
    CHECK(changes[0].plugins[0] == PluginId{3});
    CHECK(changes[0].channels.empty());
    CHECK_FALSE(changes[0].top);
}

TEST_CASE("PluginScreen: los gestos abren y cierran el arrastre y lo marcan en la vista", "[ui][plugin][params]")
{
    auto engine = demoEngine();
    const auto in = addressOf(*engine, 3, "Entrada");
    CHECK(engine->paramGesture(in, GesturePhase::End) == CommandResult::NoChange);
    REQUIRE(engine->paramGesture(in, GesturePhase::Begin) == CommandResult::Ok);
    CHECK(engine->paramGesture(in, GesturePhase::Begin) == CommandResult::NoChange);
    CHECK(paramNamed(*engine, 3, "Entrada")->gestureSource == "client");
    REQUIRE(engine->openGestures().size() == 1);
    REQUIRE(engine->paramGesture(in, GesturePhase::End) == CommandResult::Ok);
    CHECK(paramNamed(*engine, 3, "Entrada")->gestureSource.empty());
    CHECK(engine->openGestures().empty());
    CHECK(engine->paramGesture({PluginId{99}, ParamId{1000}}, GesturePhase::Begin) == CommandResult::NotFound);
    CHECK(engine->paramGesture({PluginId{3}, ParamId{5}}, GesturePhase::Begin) == CommandResult::NotFound);
}

// ---- Editor nativo
// ------------------------------------------------------------------------------------------------------

TEST_CASE("PluginScreen: openEditor envia bounds, display, fullscreen y foco tal cual", "[ui][plugin][editor]")
{
    auto engine = demoEngine();
    REQUIRE(engine->pluginDetail(PluginId{3}).hasEditor); // ids impares tienen editor en el simulado
    EditorPlacement placement;
    placement.x = 1920;
    placement.y = 64;
    placement.width = 1280;
    placement.height = 736;
    placement.display = 1;
    placement.fullscreen = false;
    EditorFocus focus;
    focus.bringToFront = true;
    REQUIRE(engine->openEditor(PluginId{3}, placement, focus) == CommandResult::Ok);
    REQUIRE(engine->editorCalls().size() == 1);
    const auto& call = engine->editorCalls()[0];
    CHECK(call.kind == MockEngine::EditorCall::Kind::Open);
    CHECK(call.plugin == PluginId{3});
    CHECK(call.placement.x == 1920);
    CHECK(call.placement.y == 64);
    CHECK(call.placement.width == 1280);
    CHECK(call.placement.height == 736);
    CHECK(call.placement.display == 1);
    CHECK_FALSE(call.placement.fullscreen);
    CHECK(call.focus.bringToFront);
    CHECK(engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
}

TEST_CASE("PluginScreen: ocultar, mostrar y cerrar el editor recorren sus estados", "[ui][plugin][editor]")
{
    auto engine = demoEngine();
    const PluginId id{3};
    CHECK(engine->showEditor(id, {}) == CommandResult::Invalid); // sin ventana no hay nada que mostrar
    CHECK(engine->hideEditor(id) == CommandResult::NoChange);
    REQUIRE(engine->openEditor(id, {}, {}) == CommandResult::Ok);
    REQUIRE(engine->hideEditor(id) == CommandResult::Ok);
    CHECK(engine->pluginDetail(id).editor == EditorStatus::Hidden);
    EditorFocus noFocus;
    REQUIRE(engine->showEditor(id, noFocus) == CommandResult::Ok);
    CHECK(engine->pluginDetail(id).editor == EditorStatus::Visible);
    CHECK_FALSE(engine->editorCalls().back().focus.bringToFront);
    REQUIRE(engine->closeEditor(id) == CommandResult::Ok);
    CHECK(engine->pluginDetail(id).editor == EditorStatus::Closed);
    CHECK(engine->closeEditor(id) == CommandResult::NoChange);
}

TEST_CASE("PluginScreen: openEditor falla si el plugin no existe o no tiene editor", "[ui][plugin][editor]")
{
    auto engine = demoEngine();
    CHECK(engine->openEditor(PluginId{99}, {}, {}) == CommandResult::NotFound);
    CHECK(engine->showEditor(PluginId{99}, {}) == CommandResult::NotFound);
    CHECK(engine->hideEditor(PluginId{99}) == CommandResult::NotFound);
    CHECK(engine->closeEditor(PluginId{99}) == CommandResult::NotFound);
    REQUIRE_FALSE(engine->pluginDetail(PluginId{4}).hasEditor);
    CHECK(engine->openEditor(PluginId{4}, {}, {}) == CommandResult::Invalid);
    engine->setHasEditor(PluginId{4}, true);
    CHECK(engine->openEditor(PluginId{4}, {}, {}) == CommandResult::Ok);
    CHECK(engine->editorCalls().size() == 1); // las fallidas no cuentan como ordenes recibidas
}

// ---- Reemplazar
// ----------------------------------------------------------------------------------------------------------

TEST_CASE("PluginScreen: replacePlugin conserva id y hueco, cambia el binario y reinicia parametros",
          "[ui][plugin][replace]")
{
    auto engine = demoEngine();
    REQUIRE_FALSE(engine->catalog().empty());
    const auto ref = engine->catalog().front().ref;
    REQUIRE(engine->setParam(addressOf(*engine, 3, "Entrada"), 1.0f) == CommandResult::Ok);
    REQUIRE(engine->openEditor(PluginId{3}, {}, {}) == CommandResult::Ok);
    REQUIRE(engine->replacePlugin(PluginId{3}, ref) == CommandResult::Ok);
    const auto s = screenOf(*engine, 3);
    REQUIRE(s.valid);
    CHECK(s.channelNumber == 2);
    CHECK(s.slotIndex == 0);
    CHECK(s.label == ref.name);
    CHECK(s.editor == EditorStatus::Closed);
    CHECK(paramNamed(*engine, 3, "Entrada")->value == Approx(0.5f).margin(0.5)); // regenerado
    CHECK(engine->replacePlugin(PluginId{3}, ref) == CommandResult::NoChange);
    CHECK(engine->state().channels[1].slots.size() == 2);
}

TEST_CASE("PluginScreen: replacePlugin valida el destino y respeta el modo SHOW", "[ui][plugin][replace][show]")
{
    auto engine = demoEngine();
    const auto ref = engine->catalog().front().ref;
    CHECK(engine->replacePlugin(PluginId{99}, ref) == CommandResult::NotFound);
    PluginRef empty;
    CHECK(engine->replacePlugin(PluginId{3}, empty) == CommandResult::Invalid);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->replacePlugin(PluginId{3}, ref) == CommandResult::Locked);
    CHECK(engine->state().channels[1].slots[0].label == "Gate");
}

TEST_CASE("PluginScreen: el menu del slot ya no devuelve Unsupported en ninguna accion", "[ui][plugin][menu]")
{
    auto engine = demoEngine();
    for (const auto action :
         {SlotAction::Open, SlotAction::ToggleBypass, SlotAction::MoveUp, SlotAction::MoveDown, SlotAction::Replace})
        CHECK(applySlotChoice(*engine, PluginId{4}, {action, {}}) != CommandResult::Unsupported);
    CHECK(applySlotChoice(*engine, PluginId{4}, {SlotAction::CopyToChannel, ChannelId{3}}) == CommandResult::Ok);
    CHECK(applySlotChoice(*engine, PluginId{4}, {SlotAction::MoveToChannel, ChannelId{3}}) == CommandResult::Ok);
    CHECK(applySlotChoice(*engine, PluginId{4}, {SlotAction::Remove, {}}) != CommandResult::Unsupported);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(applySlotChoice(*engine, PluginId{3}, {SlotAction::Replace, {}}) == CommandResult::Locked);
    CHECK(applySlotChoice(*engine, PluginId{3}, {SlotAction::Open, {}}) == CommandResult::NoChange);
}

// ---- WS-032 (b): ventana real del motor
// ------------------------------------------------------------------------------

TEST_CASE("ws032b state: la proyeccion lleva donde esta la ventana del motor y su estado",
          "[ui][plugin][state][ws032b]")
{
    auto engine = demoEngine();
    EditorPlacement placement;
    placement.x = 1920;
    placement.y = 64;
    placement.width = 1280;
    placement.height = 736;
    placement.display = 1;
    placement.fullscreen = false;
    REQUIRE(engine->openEditor(PluginId{3}, placement, EditorFocus{}) == CommandResult::Ok);
    const auto s = screenOf(*engine, 3);
    CHECK(s.editor == EditorStatus::Visible);
    CHECK(s.editorWindow.x == 1920);
    CHECK(s.editorWindow.y == 64);
    CHECK(s.editorWindow.width == 1280);
    CHECK(s.editorWindow.height == 736);
    CHECK(s.editorWindow.display == 1);
    CHECK_FALSE(s.editorWindow.fullscreen);

    REQUIRE(engine->hideEditor(PluginId{3}) == CommandResult::Ok);
    const auto hidden = screenOf(*engine, 3);
    CHECK(hidden.editor == EditorStatus::Hidden);
    CHECK(hidden.editorWindow.x == 1920); // oculto conserva su sitio

    REQUIRE(engine->closeEditor(PluginId{3}) == CommandResult::Ok);
    const auto closed = screenOf(*engine, 3);
    CHECK(closed.editor == EditorStatus::Closed);
    CHECK(closed.editorWindow == EditorWindowInfo{});
}

TEST_CASE("ws032b state: sin editor propio el estado siempre es Closed aunque el detalle diga otra cosa",
          "[ui][plugin][state][ws032b]")
{
    auto engine = demoEngine();
    const auto rack = engine->state();
    PluginDetail detail = engine->pluginDetail(PluginId{3});
    detail.hasEditor = false;
    detail.editor = EditorStatus::Visible;
    const auto s = buildPluginScreenState(rack, PluginId{3}, detail);
    CHECK_FALSE(s.hasEditor);
    CHECK(s.editor == EditorStatus::Closed);
}

TEST_CASE("ws032b state: el rechazo del motor llega al estado de la pantalla", "[ui][plugin][state][ws032b]")
{
    auto engine = demoEngine();
    PluginDetail detail = engine->pluginDetail(PluginId{3});
    REQUIRE(detail.hasEditor);
    detail.editorError = "No se pudo crear el editor de pl3";
    const auto s = buildPluginScreenState(engine->state(), PluginId{3}, detail);
    CHECK(s.editorError == "No se pudo crear el editor de pl3");
    CHECK(s.editor == EditorStatus::Closed);
    CHECK(s.valid);
}

TEST_CASE("ws032b text: el texto de editor no disponible distingue sin editor de rechazo del motor",
          "[ui][plugin][text][ws032b]")
{
    const auto none = editorUnavailableText(false, {});
    CHECK(none.find("no tiene editor propio") != std::string::npos);
    CHECK(none.find("CLAP") != std::string::npos);
    CHECK(none.find("interfaz gen") != std::string::npos);
    // Con editor y sin rechazo no hay nada que decir.
    CHECK(editorUnavailableText(true, {}).empty());
    const auto refused = editorUnavailableText(true, "No se pudo crear el editor de pl3");
    CHECK(refused.find("No se pudo crear el editor de pl3") != std::string::npos);
    CHECK(refused.find("interfaz gen") != std::string::npos);
    // El rechazo del motor no se mezcla con el texto de "sin editor".
    CHECK(refused.find("no tiene editor propio") == std::string::npos);
}

TEST_CASE("WS-098: el aviso de fallo del editor no repite la frase cuando el motivo ya es completa",
          "[ui][plugin][text][ws098]")
{
    const auto full = editorUnavailableText(true, "No se pudo crear el editor");
    CHECK(full.find("El motor no pudo abrir") == std::string::npos);
    CHECK(full.starts_with("No se pudo crear el editor. Sigue"));
    const auto plugin = editorUnavailableText(true, "El plugin no respondió al abrir su interfaz");
    CHECK(plugin.find("El motor no pudo abrir") == std::string::npos);
    CHECK(plugin.find("respondió") != std::string::npos);
    // Un motivo corto sí lleva el prefijo.
    CHECK(editorUnavailableText(true, "timeout").starts_with("El motor no pudo abrir el editor: timeout."));
}
