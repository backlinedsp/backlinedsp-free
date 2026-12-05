// WS-076: arrastrar y soltar en el rack sobre el motor simulado (MockEngine). El arrastre se prueba por la API de JUCE
// (DragAndDropTarget::itemDragMove / itemDropped con SourceDetails construidos en código) y los gestos con MouseEvent
// construidos en código: sin ventanas reales, sin dispositivos y sin entrada simulada del sistema. Nombres de TEST_CASE
// sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeEngine(EditionLimits limits = {})
{
    if (limits.pluginInstances == EditionLimits{}.pluginInstances)
        limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, limits, engine, error));
    return engine;
}

/// Etiquetas de la cadena del canal en la posición `index` de la lista de canales.
std::vector<std::string> labels(MockEngine& e, int index)
{
    std::vector<std::string> out;
    for (const auto& s : e.state().channels[static_cast<std::size_t>(index)].slots)
        out.push_back(s.label);
    return out;
}

int totalPlugins(MockEngine& e)
{
    int n = 0;
    for (const auto& c : e.state().channels)
        n += static_cast<int>(c.slots.size());
    return n;
}

juce::DragAndDropTarget::SourceDetails details(PluginId plugin, ChannelId from, juce::Point<int> where)
{
    return {CardZone::dragDescription(plugin, from), nullptr, where};
}

/// Y de la zona (coordenadas de la zona) en el hueco que sigue a la tarjeta `i`.
int gapAfter(CardZone& zone, std::size_t i)
{
    return zone.cardSpans().at(i).bottom;
}
int centreOf(CardZone& zone, std::size_t i)
{
    const auto s = zone.cardSpans().at(i);
    return (s.top + s.bottom) / 2;
}

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, juce::Point<int> down)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                            down.toFloat(), now, 1, true);
}

struct Rig
{
    explicit Rig(Density density = Density::Normal, EditionLimits limits = {}, int height = 700)
        : engine(makeEngine(limits)), view(*engine, {density, ThemeMode::Dark, false})
    {
        view.setSize(1366, height);
    }
    CardZone& zone(int index)
    {
        return view.column(index)->cards();
    }
    PluginId pluginAt(int channel, int slot)
    {
        return engine->state().channels[static_cast<std::size_t>(channel)].slots[static_cast<std::size_t>(slot)].id;
    }
    ChannelId channelId(int index)
    {
        return engine->state().channels[static_cast<std::size_t>(index)].id;
    }
    std::unique_ptr<MockEngine> engine;
    RackView view;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws076 widget: dragging over a strip draws the insertion line and clears on exit",
                 "[ws076][widgets]")
{
    Rig rig;
    const auto from = rig.pluginAt(1, 0);
    std::vector<std::pair<std::string, bool>> hints;
    rig.view.column(2)->onDropHint = [&](const std::string& t, bool ok) { hints.emplace_back(t, ok); };
    auto& other = rig.zone(2);
    REQUIRE(other.isInterestedInDragSource(details(from, rig.channelId(1), {0, 0})));
    // Arrastrar la primera de ch2 sobre el hueco que sigue a la primera de otra tira (mover entre tiras).
    other.itemDragMove(details(from, rig.channelId(1), {10, gapAfter(other, 0)}));
    CHECK(other.dropPreviewTarget().kind == DropKind::Gap);
    CHECK(other.dropPreviewTarget().index == 1);
    CHECK(other.dropPreviewDecision().valid);
    REQUIRE_FALSE(hints.empty());
    CHECK(hints.back() == std::make_pair(std::string("Mover aquí"), true));
    other.itemDragExit(details(from, rig.channelId(1), {10, 0}));
    CHECK(other.dropPreviewTarget().kind == DropKind::None);
    CHECK(hints.back().first.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: dropping in a gap moves inside the strip and undo restores the order",
                 "[ws076][widgets][move]")
{
    Rig rig;
    auto& zone = rig.zone(1);
    const auto before = labels(*rig.engine, 1);
    REQUIRE(before.size() >= 2);
    const auto first = rig.pluginAt(1, 0);
    // Soltar la primera tras la última: al final de la cadena.
    zone.itemDropped(details(first, rig.channelId(1), {10, 100000}));
    auto after = labels(*rig.engine, 1);
    REQUIRE(after.size() == before.size());
    CHECK(after.back() == before.front());
    CHECK(rig.view.hasUndo());
    CHECK(rig.view.undoText() == "Deshacer: mover «" + before.front() + "»");
    CHECK(rig.view.undoLastOperation());
    CHECK(labels(*rig.engine, 1) == before);
    CHECK_FALSE(rig.view.hasUndo());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: dropping on another strip moves the plugin there",
                 "[ws076][widgets][move]")
{
    Rig rig;
    const auto movedLabels = labels(*rig.engine, 1);
    const auto destBefore = labels(*rig.engine, 2);
    const auto plugin = rig.pluginAt(1, 0);
    // Fuera de las tarjetas, dentro de la tira destino: al final de su cadena (la columna reenvía a su zona).
    rig.view.column(2)->itemDropped(details(plugin, rig.channelId(1), {10, 10}));
    CHECK(labels(*rig.engine, 1).size() == movedLabels.size() - 1);
    auto dest = labels(*rig.engine, 2);
    REQUIRE(dest.size() == destBefore.size() + 1);
    CHECK(dest.back() == movedLabels.front());
    // Deshacer lo devuelve a su sitio de origen.
    CHECK(rig.view.undoLastOperation());
    CHECK(labels(*rig.engine, 1) == movedLabels);
    CHECK(labels(*rig.engine, 2) == destBefore);
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: the copy modifier copies and undo removes only the copy",
                 "[ws076][widgets][copy]")
{
    Rig rig;
    auto& zone = rig.zone(2);
    zone.copyModifier = [] { return true; };
    const auto total = totalPlugins(*rig.engine);
    const auto source = labels(*rig.engine, 1);
    const auto plugin = rig.pluginAt(1, 0);
    zone.itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK(totalPlugins(*rig.engine) == total + 1);
    CHECK(labels(*rig.engine, 1) == source); // el original sigue en su sitio
    CHECK(labels(*rig.engine, 2).back() == source.front());
    CHECK(rig.view.undoText() == "Deshacer: copiar «" + source.front() + "»");
    CHECK(rig.view.undoLastOperation());
    CHECK(totalPlugins(*rig.engine) == total);
    CHECK(labels(*rig.engine, 1) == source);
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: dropping on a card asks first and replaces only after confirming",
                 "[ws076][widgets][replace]")
{
    Rig rig;
    auto& zone = rig.zone(2);
    const auto target = rig.pluginAt(2, 0);
    const auto dragged = rig.pluginAt(1, 0);
    const auto draggedLabel = labels(*rig.engine, 1).front();
    const auto targetLabel = labels(*rig.engine, 2).front();
    zone.itemDragMove(details(dragged, rig.channelId(1), {10, centreOf(zone, 0)}));
    CHECK(zone.dropPreviewTarget().kind == DropKind::Card);
    CHECK(zone.dropPreviewDecision().hint == "Reemplazar");
    zone.itemDropped(details(dragged, rig.channelId(1), {10, centreOf(zone, 0)}));
    REQUIRE(rig.view.dropPanelOpen());
    CHECK(rig.view.dropPanel()->message().contains(targetLabel));
    CHECK(rig.view.dropPanel()->message().contains(draggedLabel));
    CHECK(labels(*rig.engine, 2).front() == targetLabel); // todavía nada
    // Cancelar no cambia nada.
    rig.view.dropPanel()->onCancel();
    CHECK_FALSE(rig.view.dropPanelOpen());
    CHECK(labels(*rig.engine, 2).front() == targetLabel);
    // Confirmar sustituye, conserva el hueco y no es deshacible (plugin.replace no devuelve el estado anterior).
    zone.itemDropped(details(dragged, rig.channelId(1), {10, centreOf(zone, 0)}));
    REQUIRE(rig.view.dropPanelOpen());
    CHECK(rig.view.chooseDropEntry("replace"));
    CHECK(labels(*rig.engine, 2).front() == draggedLabel);
    CHECK(rig.engine->state().channels[2].slots.front().id == target);
    CHECK_FALSE(rig.view.hasUndo());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: leaving the strip or dropping on the dragged card changes nothing",
                 "[ws076][widgets][cancel]")
{
    Rig rig;
    auto& zone = rig.zone(1);
    const auto before = labels(*rig.engine, 1);
    const auto plugin = rig.pluginAt(1, 0);
    // Soltar fuera = el arrastre sale de la zona (itemDragExit) y no llega itemDropped.
    zone.itemDragMove(details(plugin, rig.channelId(1), {10, gapAfter(zone, 1)}));
    zone.itemDragExit(details(plugin, rig.channelId(1), {0, 0}));
    CHECK(labels(*rig.engine, 1) == before);
    CHECK_FALSE(rig.view.hasUndo());
    // Soltar el hueco que ya ocupa el propio plugin: nada.
    zone.itemDropped(details(plugin, rig.channelId(1), {10, 0}));
    CHECK(labels(*rig.engine, 1) == before);
    // Sobre sí mismo (reemplazar): nada, y sin panel.
    zone.itemDropped(details(plugin, rig.channelId(1), {10, centreOf(zone, 0)}));
    CHECK_FALSE(rig.view.dropPanelOpen());
    CHECK(labels(*rig.engine, 1) == before);
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: SHOW rejects every drop with the reason and keeps the rack intact",
                 "[ws076][widgets][show]")
{
    Rig rig;
    REQUIRE(rig.view.runAction("show:1") == "ok");
    std::string reason;
    rig.view.column(2)->onDropRejected = [&](const std::string& r) { reason = r; };
    const auto a = labels(*rig.engine, 1);
    const auto b = labels(*rig.engine, 2);
    const auto plugin = rig.pluginAt(1, 0);
    rig.zone(2).itemDragMove(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK_FALSE(rig.zone(2).dropPreviewDecision().valid);
    rig.zone(2).itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK(reason.find("SHOW") != std::string::npos);
    CHECK(labels(*rig.engine, 1) == a);
    CHECK(labels(*rig.engine, 2) == b);
    // El teclado equivalente también queda bloqueado.
    CHECK_FALSE(rig.view.moveByKeyboard(plugin, MoveDir::Down));
    CHECK(labels(*rig.engine, 1) == a);
    // Y empezar el arrastre desde la tarjeta avisa de que está bloqueado.
    auto* card = rig.zone(1).cardFor(plugin);
    REQUIRE(card != nullptr);
    CommandResult got = CommandResult::Ok;
    rig.zone(1).onResult = [&](CommandResult r) { got = r; };
    bool started = false;
    card->onDragStart = [&](const juce::MouseEvent&) { started = true; };
    card->mouseDown(mouseAt(*card, {20, 20}, {20, 20}));
    card->mouseDrag(mouseAt(*card, {20, 60}, {20, 20}));
    card->mouseUp(mouseAt(*card, {20, 60}, {20, 20}));
    CHECK_FALSE(started);
    CHECK(got == CommandResult::Locked);
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: the edition limit marks the strip as not valid and refuses the copy",
                 "[ws076][widgets][limit]")
{
    EditionLimits limits;
    // El tope es exactamente lo que ya hay en el rack: ninguna copia cabe.
    auto probe = makeEngine();
    limits.pluginInstances = totalPlugins(*probe);
    Rig rig(Density::Normal, limits);
    auto& zone = rig.zone(2);
    zone.copyModifier = [] { return true; };
    std::string reason;
    rig.view.column(2)->onDropRejected = [&](const std::string& r) { reason = r; };
    const auto plugin = rig.pluginAt(1, 0);
    const int total = totalPlugins(*rig.engine);
    zone.itemDragMove(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK_FALSE(zone.dropPreviewDecision().valid);
    zone.itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK(reason.find("Límite de la edición") != std::string::npos);
    CHECK(totalPlugins(*rig.engine) == total);
    // Mover sí cabe.
    zone.copyModifier = [] { return false; };
    zone.itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    CHECK(totalPlugins(*rig.engine) == total);
    CHECK(rig.view.hasUndo());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: in touch density a cross-strip move asks Mover or Copiar",
                 "[ws076][widgets][touch]")
{
    Rig rig(Density::Touch);
    auto& zone = rig.zone(2);
    const auto plugin = rig.pluginAt(1, 0);
    const auto total = totalPlugins(*rig.engine);
    zone.itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    REQUIRE(rig.view.dropPanelOpen());
    CHECK(rig.view.dropPanel()->entries().size() == 2);
    CHECK(rig.view.chooseDropEntry("copy"));
    CHECK(totalPlugins(*rig.engine) == total + 1);
    // Dentro de la misma tira no se pregunta: reordenar es un gesto directo.
    auto& same = rig.zone(1);
    same.itemDropped(details(rig.pluginAt(1, 0), rig.channelId(1), {10, 100000}));
    CHECK_FALSE(rig.view.dropPanelOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: Ctrl arrows move with the keyboard and Ctrl Z undoes",
                 "[ws076][widgets][keyboard]")
{
    Rig rig;
    const auto before = labels(*rig.engine, 1);
    REQUIRE(before.size() >= 2);
    const auto first = rig.pluginAt(1, 0);
    auto* card = rig.zone(1).cardFor(first);
    REQUIRE(card != nullptr);
    const auto ctrl = juce::ModifierKeys::commandModifier;
    CHECK(card->keyPressed(juce::KeyPress(juce::KeyPress::downKey, ctrl, 0)));
    CHECK(labels(*rig.engine, 1)[1] == before[0]);
    CHECK(labels(*rig.engine, 1)[0] == before[1]);
    CHECK(rig.view.keyPressed(juce::KeyPress('z', ctrl, 0)));
    CHECK(labels(*rig.engine, 1) == before);
    // A la tira vecina con Ctrl+derecha y vuelve con Ctrl+Z.
    const auto next = labels(*rig.engine, 2);
    card = rig.zone(1).cardFor(first);
    REQUIRE(card != nullptr);
    CHECK(card->keyPressed(juce::KeyPress(juce::KeyPress::rightKey, ctrl, 0)));
    CHECK(labels(*rig.engine, 2).size() == next.size() + 1);
    CHECK(labels(*rig.engine, 1).size() == before.size() - 1);
    CHECK(rig.view.undoLastOperation());
    CHECK(labels(*rig.engine, 1) == before);
    CHECK(labels(*rig.engine, 2) == next);
    // Sin Ctrl, las flechas no son nuestras.
    card = rig.zone(1).cardFor(first);
    REQUIRE(card != nullptr);
    CHECK_FALSE(card->keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: a mouse drag starts after 8 px and a tap still activates",
                 "[ws076][widgets][gesture]")
{
    Rig rig;
    const auto plugin = rig.pluginAt(1, 0);
    auto* card = rig.zone(1).cardFor(plugin);
    REQUIRE(card != nullptr);
    int started = 0, activated = 0;
    card->onDragStart = [&](const juce::MouseEvent&) { ++started; };
    card->onActivate = [&] { ++activated; };
    // Un toque sin movimiento activa (en el texto: WS-113, un toque en la carátula abre el panel); un movimiento de 3
    // px no arrastra.
    const auto tap = card->layout().text.getCentre();
    card->mouseDown(mouseAt(*card, tap, tap));
    card->mouseDrag(mouseAt(*card, {tap.x + 2, tap.y + 1}, tap));
    card->mouseUp(mouseAt(*card, {tap.x + 2, tap.y + 1}, tap));
    CHECK(started == 0);
    CHECK(activated == 1);
    // Pasados 8 px empieza el arrastre una sola vez y no activa al soltar.
    card->mouseDown(mouseAt(*card, {20, 20}, {20, 20}));
    card->mouseDrag(mouseAt(*card, {20, 40}, {20, 20}));
    card->mouseDrag(mouseAt(*card, {20, 60}, {20, 20}));
    card->mouseUp(mouseAt(*card, {20, 60}, {20, 20}));
    CHECK(started == 1);
    CHECK(activated == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: in touch density the drag needs a 300 ms hold and marks the card",
                 "[ws076][widgets][gesture]")
{
    Rig rig(Density::Touch, {}, 1002);
    rig.view.setSize(1920, 1002);
    const auto plugin = rig.pluginAt(1, 0);
    auto* card = rig.zone(1).cardFor(plugin);
    REQUIRE(card != nullptr);
    int started = 0;
    card->onDragStart = [&](const juce::MouseEvent&) { ++started; };
    // Moverse enseguida es un gesto de desplazamiento: no arrastra.
    card->mouseDown(mouseAt(*card, {20, 20}, {20, 20}));
    card->mouseDrag(mouseAt(*card, {20, 80}, {20, 20}));
    card->mouseUp(mouseAt(*card, {20, 80}, {20, 20}));
    CHECK(started == 0);
    // Manteniendo 300 ms la tarjeta se marca y entonces sí arrastra (el menú sale a los 500 ms).
    card->mouseDown(mouseAt(*card, {20, 20}, {20, 20}));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(380);
    CHECK(card->isArmed());
    card->mouseDrag(mouseAt(*card, {20, 80}, {20, 20}));
    card->mouseUp(mouseAt(*card, {20, 80}, {20, 20}));
    CHECK(started == 1);
    CHECK_FALSE(card->isArmed());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: the source card becomes a dashed gap while dragging", "[ws076][widgets]")
{
    Rig rig;
    const auto plugin = rig.pluginAt(1, 0);
    auto* card = rig.zone(1).cardFor(plugin);
    REQUIRE(card != nullptr);
    CHECK_FALSE(card->isDragging());
    rig.zone(1).setDraggedPlugin(plugin);
    CHECK(card->isDragging());
    // Un reconstruir de la zona (llega un aviso del motor) no pierde el estado.
    rig.zone(1).refresh();
    CHECK(rig.zone(1).cardFor(plugin)->isDragging());
    rig.zone(1).setDraggedPlugin(std::nullopt);
    CHECK_FALSE(rig.zone(1).cardFor(plugin)->isDragging());
}

TEST_CASE_METHOD(JuceFixture, "ws076 widget: undo from the slot menu entry text and a stale entry is dropped",
                 "[ws076][widgets][undo]")
{
    Rig rig;
    const auto plugin = rig.pluginAt(1, 0);
    CHECK(rig.view.column(1)->undoText().empty() == true);
    rig.zone(1).itemDropped(details(plugin, rig.channelId(1), {10, 100000}));
    REQUIRE(rig.view.hasUndo());
    CHECK_FALSE(rig.view.column(1)->undoText().empty());
    // Otro cambio quita el plugin: deshacer avisa y descarta la entrada en vez de hacer algo raro.
    REQUIRE(rig.engine->removePlugin(plugin) == CommandResult::Ok);
    CHECK_FALSE(rig.view.undoLastOperation());
    CHECK_FALSE(rig.view.hasUndo());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws076 widget: opening the plugin panel asks only for the thumbnail of the visible card, once",
                 "[ws076][widgets][thumbnail]")
{
    // WS-113: la franja de identidad (y con ella la miniatura de cabecera) desaparecio; la carátula es el editor.
    // WS-209 (c): la columna de la cadena de la pantalla pide la miniatura de las tarjetas visibles que la publican
    // (una petición, una vez por revisión y ancho); antes abrir el panel no añadía ninguna.
    Rig rig;
    const auto plugin = rig.pluginAt(1, 0);
    rig.engine->setThumbnail(plugin, true);
    const auto before = rig.engine->thumbnailRequestCount();
    rig.view.showPluginScreen(true, plugin);
    REQUIRE(rig.view.pluginScreen() != nullptr);
    CHECK(rig.engine->thumbnailRequestCount() == before + 1);
    // y es la de ESE plugin (la tarjeta visible que publica miniatura), no la de otro
    REQUIRE(rig.engine->thumbnailRequestedPlugins().size() >= 1);
    CHECK(rig.engine->thumbnailRequestedPlugins().back() == plugin);
    rig.view.pluginScreen()->refresh(); // otra lectura del estado: la misma revisión no se vuelve a pedir
    CHECK(rig.engine->thumbnailRequestCount() == before + 1);
}
