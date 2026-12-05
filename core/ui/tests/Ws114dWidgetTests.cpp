// WS-114 (d): el modo Mapping con widgets JUCE sin ventana (nada en el escritorio) sobre MockEngine. Cubre la tabla
// única (fuente, detalle, acción, objetivo y opciones), el filtro por texto, fuente y canal, Aprender, Cancelar y
// Quitar del Program Change de un snapshot y del Pánico (los casos que antes vivían en Ajustes), la captura de la tecla
// de un snapshot con la misma regla que Cues, el estado SHOW (se ve, no se edita; pánico y recall siguen operativos),
// Normal y Táctil sin solapes, y que entrar o salir del modo no manda órdenes de editor ni de aprendizaje. Las
// pulsaciones llaman a los mismos manejadores que un toque; nunca hay entrada simulada del sistema. Nombres de
// TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "Ws144PatchMenu.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->showMode(Mode::Mapping);
        REQUIRE(rack->mappingVisible());
    }
    MappingView& view()
    {
        return *rack->mappingView();
    }
    MappingRowView& row(const std::string& id)
    {
        auto* v = view().rowViewById(id);
        INFO("fila " << id);
        REQUIRE(v != nullptr);
        return *v;
    }
    bool hasRow(const std::string& id)
    {
        return view().rowViewById(id) != nullptr;
    }
    /// La fila de Program Change del snapshot número `index` (0-based) del motor.
    std::string pcRow(std::size_t index) const
    {
        return "sn" + std::to_string(engine->state().snapshots[index].id.value) + ":pc";
    }
    std::string keyRow(std::size_t index) const
    {
        return "sn" + std::to_string(engine->state().snapshots[index].id.value) + ":key";
    }
    /// La demo trae un Program Change en cada snapshot: esto lo quita para que la fila sea un hueco «Sin asignar».
    void clearTrigger(std::size_t index)
    {
        REQUIRE(engine->setSnapshotTrigger(engine->state().snapshots[index].id, std::nullopt) == CommandResult::Ok);
    }
    /// Dos pasos del motor simulado: el aprendizaje "recibe" el mensaje al segundo update().
    void engineLearns()
    {
        engine->update(0.1);
        engine->update(0.2);
    }
    std::string lastNotice() const
    {
        const auto items = alertsprobe::rackNotices(*rack).queue().items();
        return items.empty() ? std::string() : items.back().text;
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

KeyChord plainKey(Key k)
{
    return KeyChord{k, false, false, false};
}
} // namespace

// ---- La tabla -------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: Mapping replaces the other views and the strip highlights it",
                 "[ws114][ws114d][widget]")
{
    Rig r;
    auto& view = *r.rack;
    CHECK(view.currentMode() == Mode::Mapping);
    CHECK(view.currentView() == RackView::MainView::Mapping);
    CHECK(view.modeBar().modeButton(Mode::Mapping).isToggled());
    CHECK_FALSE(view.modeBar().modeBlocked(Mode::Mapping));
    CHECK_FALSE(view.rackVisible());
    CHECK(view.mappingView()->getY() == view.modeBar().getBottom()); // bajo la franja, sin barra inferior
    CHECK(view.mappingView()->getBottom() == view.getHeight());

    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(view.snapshotsVisible());
    CHECK_FALSE(view.mappingVisible());
    view.modeBar().modeButton(Mode::Mapping).onClick();
    CHECK(view.mappingVisible());
    CHECK_FALSE(view.snapshotsVisible());
    view.modeBar().modeButton(Mode::Chain).onClick();
    CHECK_FALSE(view.mappingVisible());
    CHECK(view.chainVisible());
    CHECK(view.runAction("mode:mapping") == "ok");
    CHECK(view.mappingVisible());
    CHECK_FALSE(view.chainVisible());
    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK(view.rackVisible());
    CHECK_FALSE(view.mappingVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: the table has one row per assignment slot with the columns filled in",
                 "[ws114][ws114d][widget]")
{
    Rig r;
    auto& mv = r.view();
    r.clearTrigger(2);
    const auto snapshots = r.engine->state().snapshots.size();
    // pánico + (PC y tecla) por snapshot, más los bindings que no son de recall de un snapshot (la sesión no trae
    // ninguno)
    CHECK(mv.rowCount() == static_cast<int>(1 + 2 * snapshots));
    CHECK(mv.rowView(0)->row().id == "panic");

    const auto first = r.engine->state().snapshots[0];
    REQUIRE(first.trigger.has_value()); // la sesión de ejemplo trae el disparador del primero
    auto& pc = r.row(r.pcRow(0));
    CHECK(pc.row().assigned);
    CHECK(pc.row().sourceText == "Program Change");
    CHECK(pc.row().detail.find("PC ") == 0);
    CHECK(pc.row().actionText == "Recuperar cue");
    CHECK(pc.row().target.find(first.name) != std::string::npos);
    CHECK(pc.learnButton().text() == "Aprender");
    CHECK(pc.removeButton().isEnabled());
    CHECK_FALSE(pc.rangeButton().isVisible()); // el rango es sólo de las filas de parámetro

    auto& placeholder = r.row(r.pcRow(2)); // el tercero no tiene nada
    CHECK_FALSE(placeholder.row().assigned);
    CHECK(placeholder.row().detail == "Sin asignar");
    CHECK_FALSE(placeholder.removeButton().isEnabled());
    CHECK(placeholder.learnButton().isEnabled());

    auto& key = r.row(r.keyRow(0));
    CHECK(key.learnButton().text() == "Asignar");
    CHECK_FALSE(key.removeButton().isEnabled());

    CHECK(mv.countText().contains(juce::String::fromUTF8("asignaci")));
    CHECK(mv.header().lastLine == "Aún no ha llegado ningún mensaje MIDI.");
    CHECK(mv.header().device.find("Sin dispositivo MIDI") == 0);
    CHECK(mv.settingsLink().getTitle().contains(juce::String::fromUTF8("Ajustes")));
    CHECK(mv.settingsLink().text() == juce::String::fromUTF8("Ajustes › MIDI"));
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: the header follows the MIDI device and shows the last message",
                 "[ws114][ws114d][widget]")
{
    Rig r;
    auto& mv = r.view();
    REQUIRE(r.engine->setMidiDevice(r.engine->midiDevices()[1].id) == CommandResult::Ok);
    CHECK(mv.header().indicator == MidiIndicator::Ok);
    CHECK(mv.header().device == "Conectado: " + r.engine->midiDevices()[1].name);
    r.engine->simulateMidi({MidiSourceKind::ControlChange, 1, 7, 64, 0});
    CHECK(mv.header().lastLine == "Último mensaje: CC 7 · canal 1 · valor 64");
    CHECK(mv.settingsLink().isEnabled());
    int opened = 0;
    mv.onOpenSettings = [&] { ++opened; };
    mv.settingsLink().onClick();
    CHECK(opened == 1);
}

// ---- Aprender y quitar (casos migrados de Ajustes)
// ---------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: Aprender waits for the Program Change, shows it and Cancelar disarms",
                 "[ws114][ws114d][widget][learn]")
{
    Rig r;
    auto& mv = r.view();
    r.clearTrigger(2);
    r.clearTrigger(1);
    const auto id = r.pcRow(2);
    REQUIRE_FALSE(r.row(id).row().assigned);
    r.row(id).learnButton().onClick();
    CHECK(r.engine->state().control.learnArmed);
    CHECK(mv.learningRow() == id);
    CHECK(r.row(id).row().learning);
    CHECK(r.row(id).learnButton().text() == "Cancelar");
    CHECK(mv.header().learnLine.find("Esperando MIDI") == 0);
    CHECK(r.row(id).learnButton().isSelected());

    // El motor simulado "recibe" el PC al segundo update(): la fila pasa a ser un binding.
    r.engineLearns();
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK(mv.learningRow().empty());
    CHECK_FALSE(r.hasRow(id)); // el hueco ya no existe: la asignación es un binding
    const auto& bindings = r.engine->state().control.bindings;
    REQUIRE(bindings.size() == 1);
    auto& learned = r.row(bindingIdToString(bindings[0].id));
    CHECK(learned.row().assigned);
    CHECK(learned.row().detail == "PC 1 · canal 1"); // el primer programa libre (el 0 es del primer snapshot)
    CHECK(learned.row().target.find(r.engine->state().snapshots[2].name) != std::string::npos);
    CHECK(learned.learnButton().text() == "Aprender");
    CHECK(learned.removeButton().isEnabled());

    // Cancelar a mitad: la fila queda como estaba.
    const auto other = r.pcRow(1);
    const auto before = r.row(other).row();
    r.row(other).learnButton().onClick();
    CHECK(r.row(other).learnButton().text() == "Cancelar");
    r.row(other).learnButton().onClick();
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK_FALSE(r.row(other).row().learning);
    CHECK(r.row(other).learnButton().text() == "Aprender");
    CHECK(r.row(other).row() == before);
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: Quitar clears the Program Change of its row",
                 "[ws114][ws114d][widget][learn]")
{
    Rig r;
    const auto id = r.pcRow(0);
    REQUIRE(r.row(id).row().assigned);
    REQUIRE(r.row(id).removeButton().isEnabled());
    r.row(id).removeButton().onClick();
    CHECK_FALSE(r.engine->state().snapshots[0].trigger.has_value());
    CHECK_FALSE(r.row(id).row().assigned);
    CHECK(r.row(id).row().detail == "Sin asignar");
    CHECK_FALSE(r.row(id).removeButton().isEnabled()); // nada que quitar
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: the panic row learns a MIDI note and can remove it",
                 "[ws114][ws114d][widget][learn][panic]")
{
    Rig r;
    auto& mv = r.view();
    CHECK(r.row("panic").learnButton().text() == "Aprender");
    CHECK(r.row("panic").learnButton().isEnabled());
    CHECK_FALSE(r.row("panic").row().assigned);
    CHECK_FALSE(r.row("panic").removeButton().isEnabled());

    r.row("panic").learnButton().onClick();
    CHECK(r.row("panic").learnButton().text() == "Cancelar");
    CHECK(r.row("panic").row().learning);

    r.engineLearns(); // el motor simulado "recibe" la nota en el segundo update()
    CHECK(mv.header().learnLine.empty());
    const auto& bindings = r.engine->state().control.bindings;
    REQUIRE(bindings.size() == 1);
    const auto id = bindingIdToString(bindings[0].id);
    CHECK_FALSE(r.hasRow("panic"));
    CHECK(r.row(id).row().kind == MappingRow::Kind::Panic);
    CHECK(r.row(id).row().assigned);
    CHECK(r.row(id).row().detail == "Nota 36 · canal 10");
    CHECK(r.row(id).removeButton().isEnabled());
    CHECK(r.row(id).row().source == MapSource::Note);

    r.row(id).removeButton().onClick();
    CHECK(r.engine->state().control.bindings.empty());
    CHECK(r.hasRow("panic"));
    CHECK_FALSE(r.row("panic").row().assigned);
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: relearning an assigned binding replaces it",
                 "[ws114][ws114d][widget][learn]")
{
    Rig r;
    const auto channel = r.engine->state().channels[0].id;
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = channel;
    REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 30, std::nullopt}, mute, "m") == CommandResult::Ok);
    const auto old = bindingIdToString(r.engine->state().control.bindings[0].id);
    r.row(old).learnButton().onClick();
    REQUIRE(r.engine->state().control.learnArmed);
    r.engineLearns();
    REQUIRE(r.engine->state().control.bindings.size() == 1); // el viejo se fue al llegar el nuevo
    CHECK(bindingIdToString(r.engine->state().control.bindings[0].id) != old);
    CHECK_FALSE(r.hasRow(old));
}

// ---- SHOW -----------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: with SHOW the table is read only; panic and recall keep working",
                 "[ws114][ws114d][widget][show]")
{
    Rig r;
    REQUIRE(r.engine->learnPanic() == CommandResult::Ok);
    r.engineLearns(); // deja una asignación de pánico
    const auto panicId = bindingIdToString(r.engine->state().control.bindings[0].id);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    auto& mv = r.view();
    CHECK(mv.isVisible()); // la tabla se ve
    CHECK_FALSE(mv.editable());
    CHECK(mv.lockText().contains("SHOW"));
    CHECK(mv.rowCount() > 3);
    for (int i = 0; i < mv.rowCount(); ++i)
    {
        auto* v = mv.rowView(i);
        INFO(v->row().id);
        CHECK_FALSE(v->learnButton().isEnabled());
        CHECK_FALSE(v->removeButton().isEnabled());
    }
    // Aunque se les llame, no cambian nada.
    r.row(r.pcRow(0)).learnButton().onClick();
    r.row(r.pcRow(0)).removeButton().onClick();
    r.row(panicId).removeButton().onClick();
    r.row(r.keyRow(0)).learnButton().onClick();
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK_FALSE(mv.isCapturingKey());
    CHECK(r.engine->state().snapshots[0].trigger.has_value());
    CHECK(r.engine->state().control.bindings.size() == 1);
    // El pánico y el recall siguen operativos.
    CHECK(r.engine->setPanic(true) == CommandResult::Ok);
    CHECK(r.engine->recallSnapshot(r.engine->state().snapshots[1].id) == CommandResult::Ok);
    // La tabla sigue viva: un mensaje sigue apareciendo en la cabecera.
    r.engine->simulateMidi({MidiSourceKind::ControlChange, 1, 9, 10, 0});
    CHECK(mv.header().lastLine.find("CC 9") != std::string::npos);
    // Al salir de SHOW se puede editar de nuevo.
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    CHECK(mv.editable());
    CHECK(r.row(r.pcRow(2)).learnButton().isEnabled());
}

// ---- Filtro ---------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: the filter narrows the table by text, source, channel and unassigned",
                 "[ws114][ws114d][widget][filter]")
{
    Rig r;
    auto& mv = r.view();
    const auto all = mv.rowCount();
    const auto channel = r.engine->state().channels[0];
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = channel.id;
    REQUIRE(r.engine->addBinding({MidiSourceKind::Note, 10, 40, std::nullopt}, mute, "m") == CommandResult::Ok);
    CHECK(mv.rowCount() == all + 1);

    mv.setFilterText(juce::String::fromUTF8("PÁNICO"));
    CHECK(mv.rowCount() == 1);
    CHECK(mv.rowView(0)->row().id == "panic");
    CHECK(mv.filterEditor().getText() == juce::String::fromUTF8("PÁNICO"));
    mv.setFilterText({});
    CHECK(mv.rowCount() == all + 1);

    mv.sourceChip(MapSource::Note).onClick();
    CHECK(mv.rowCount() == 1);
    CHECK(mv.rowView(0)->row().source == MapSource::Note);
    CHECK(mv.sourceChip(MapSource::Note).isSelected());
    CHECK_FALSE(mv.allSourcesChip().isSelected());
    mv.sourceChip(MapSource::Note).onClick(); // la misma ficha otra vez quita el filtro
    CHECK(mv.rowCount() == all + 1);
    mv.sourceChip(MapSource::Key).onClick();
    CHECK(mv.rowCount() == static_cast<int>(r.engine->state().snapshots.size()));
    mv.allSourcesChip().onClick();
    CHECK(mv.rowCount() == all + 1);

    // El selector de canal: sólo lo que apunta a ese canal
    // (WS-144: «Canal: Todos ▾», un desplegable en lugar de un chip por canal)
    REQUIRE(mv.channelSelect().options().size() == r.engine->state().channels.size() + 1);
    CHECK(mv.channelSelect().text() == "Canal: Todos");
    CHECK_FALSE(mv.channelSelect().isSelected());
    CHECK(ws144::pickFromMenu(mv.channelSelect(), "1 ").startsWith("1 "));
    CHECK(mv.rowCount() == 1);
    CHECK(mv.rowView(0)->row().channel == channel.id);
    CHECK(mv.channelSelect().isSelected());
    CHECK(mv.channelSelect().text().startsWith("Canal: 1 "));
    int tickedChannels = 0;
    for (const auto& o : mv.channelSelect().options())
        if (o.ticked)
            ++tickedChannels;
    CHECK(tickedChannels == 1);
    CHECK(ws144::pickFromMenu(mv.channelSelect(), "Todos").startsWith("Todos"));
    CHECK(mv.rowCount() == all + 1);
    CHECK_FALSE(mv.channelSelect().isSelected());

    // Sin asignar: oculta los huecos
    mv.unassignedToggle().onClick();
    CHECK_FALSE(mv.unassignedToggle().isSelected());
    for (int i = 0; i < mv.rowCount(); ++i)
        CHECK(mv.rowView(i)->row().assigned);
    mv.unassignedToggle().onClick();
    CHECK(mv.rowCount() == all + 1);

    // Sin resultados
    mv.setFilterText("zzzz");
    CHECK(mv.rowCount() == 0);
    CHECK(mv.emptyText() == juce::String::fromUTF8("Ninguna fila coincide con el filtro."));
    CHECK(r.rack->runAction("mapping:filter:") == "ok");
    CHECK(mv.rowCount() == all + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: the last value received shows on the row of its source",
                 "[ws114][ws114d][widget][value]")
{
    Rig r;
    auto& mv = r.view();
    const auto plugin = r.engine->state().channels[0].slots[0].id;
    const auto detail = r.engine->pluginDetail(plugin);
    REQUIRE_FALSE(detail.params.empty());
    ControlAction a;
    a.kind = ControlActionKind::SetParam;
    a.param = {plugin, detail.params[0].id};
    REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 0, 7, std::nullopt}, a, "p") == CommandResult::Ok);
    const auto id = bindingIdToString(r.engine->state().control.bindings[0].id);
    CHECK(r.row(id).row().lastValue.empty());
    r.engine->simulateMidi({MidiSourceKind::ControlChange, 2, 7, 90, 0});
    CHECK(r.row(id).row().lastValue == "90");
    CHECK(mv.header().lastLine == "Último mensaje: CC 7 · canal 2 · valor 90");
    // El parámetro nombrado sale de pluginDetail
    CHECK(r.row(id).row().target.find(detail.params[0].name) != std::string::npos);
    CHECK(r.row(id).row().hasOptions);
    CHECK(r.row(id).rangeButton().isVisible());
    CHECK(r.row(id).rangeButton().isEnabled());
}

// ---- Captura de la tecla de un snapshot
// --------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: key capture assigns, cancels, rejects reserved keys and clears",
                 "[ws114][ws114d][widget][key]")
{
    Rig r;
    auto& mv = r.view();
    const auto second = r.engine->state().snapshots[1].id;
    const auto id = r.keyRow(1);

    r.row(id).learnButton().onClick();
    CHECK(mv.isCapturingKey());
    CHECK(r.row(id).row().capturing);
    CHECK(r.row(id).learnButton().text() == juce::String::fromUTF8("Pulsa una tecla…"));
    CHECK(mv.keyMessage().contains("Esc"));

    // Esc cancela sin tocar nada
    CHECK(mv.handleCaptureKey(plainKey(Key::Escape)));
    CHECK_FALSE(mv.isCapturingKey());
    CHECK(r.engine->state().snapshots[1].keyTrigger.empty());

    // Una tecla reservada se rechaza con motivo y sigue capturando
    r.row(id).learnButton().onClick();
    CHECK(mv.handleCaptureKey(KeyChord{Key::Space, true, false, false}));
    CHECK(mv.isCapturingKey());
    CHECK_FALSE(mv.keyMessage().isEmpty());

    // F5 se asigna con la misma orden que Cues
    CHECK(mv.handleCaptureKey(plainKey(functionKey(5))));
    CHECK_FALSE(mv.isCapturingKey());
    CHECK(r.engine->state().snapshots[1].keyTrigger == "F5");
    CHECK(r.row(id).row().assigned);
    CHECK(r.row(id).row().detail == "F5");
    CHECK(r.row(id).learnButton().text() == "Cambiar");
    CHECK(r.row(id).removeButton().isEnabled());

    // Quitar
    r.row(id).removeButton().onClick();
    CHECK(r.engine->state().snapshots[1].keyTrigger.empty());
    CHECK_FALSE(r.row(id).row().assigned);
    CHECK_FALSE(mv.handleCaptureKey(plainKey(functionKey(5)))); // fuera de la captura no consume nada

    // Retroceso en captura también quita la tecla
    REQUIRE(r.engine->setSnapshotKeyTrigger(second, "F7") == CommandResult::Ok);
    r.row(id).learnButton().onClick();
    CHECK(mv.handleCaptureKey(plainKey(Key::Backspace)));
    CHECK(r.engine->state().snapshots[1].keyTrigger.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: a key used by another snapshot asks before reassigning",
                 "[ws114][ws114d][widget][key]")
{
    Rig r;
    auto& mv = r.view();
    const auto first = r.engine->state().snapshots[0].id;
    const auto second = r.engine->state().snapshots[1].id;
    REQUIRE(r.engine->setSnapshotKeyTrigger(first, "F6") == CommandResult::Ok);
    r.row(r.keyRow(1)).learnButton().onClick();
    CHECK(mv.handleCaptureKey(plainKey(functionKey(6))));
    CHECK(mv.hasKeyConflict());
    CHECK_FALSE(mv.isCapturingKey());
    CHECK(mv.reassignButton().isVisible());
    CHECK(mv.keyMessage().contains(juce::String::fromUTF8("reasignar")));
    CHECK(r.engine->state().snapshots[1].keyTrigger.empty()); // todavía nada

    mv.reassignCancelButton().onClick();
    CHECK_FALSE(mv.hasKeyConflict());
    CHECK_FALSE(mv.reassignButton().isVisible());
    CHECK(r.engine->state().snapshots[0].keyTrigger == "F6");

    r.row(r.keyRow(1)).learnButton().onClick();
    mv.handleCaptureKey(plainKey(functionKey(6)));
    mv.reassignButton().onClick();
    CHECK(r.engine->state().snapshots[1].keyTrigger == "F6");
    CHECK(r.engine->state().snapshots[0].keyTrigger.empty()); // nunca dos snapshots con la misma tecla
    CHECK(second == r.engine->state().snapshots[1].id);
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: leaving the mode drops a key capture and Touch has no capture",
                 "[ws114][ws114d][widget][key]")
{
    {
        Rig r;
        r.row(r.keyRow(1)).learnButton().onClick();
        REQUIRE(r.view().isCapturingKey());
        r.rack->showMode(Mode::Rack);
        CHECK_FALSE(r.view().isCapturingKey());
    }
    {
        Rig r(Density::Touch, 1366, 768);
        CHECK_FALSE(r.view().keyCaptureAvailable());
        CHECK_FALSE(r.row(r.keyRow(1)).learnButton().isEnabled()); // sin teclado físico no hay captura
        r.row(r.keyRow(1)).learnButton().onClick();
        CHECK_FALSE(r.view().isCapturingKey());
    }
}

// ---- Densidades
// ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114d widget: rows and buttons meet the touch target and nothing overlaps",
                 "[ws114][ws114d][widget][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair{1024, 640}, std::pair{1280, 720}, std::pair{1366, 768}})
        {
            Rig r(d, size.first, size.second);
            auto& mv = r.view();
            // una asignación de parámetro para que aparezca el botón «Rango»
            const auto plugin = r.engine->state().channels[0].slots[0].id;
            const auto detail = r.engine->pluginDetail(plugin);
            ControlAction a;
            a.kind = ControlActionKind::SetParam;
            a.param = {plugin, detail.params[0].id};
            REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt}, a, "p") ==
                    CommandResult::Ok);
            const int minimum = minTouchTarget(d);
            INFO("densidad " << densityName(d) << " " << size.first << "x" << size.second);
            REQUIRE(mv.rowCount() > 3);
            CHECK(MappingRowView::preferredHeight(d) >= minimum);
            for (int i = 0; i < mv.rowCount(); ++i)
            {
                auto* v = mv.rowView(i);
                INFO(v->row().id);
                CHECK(v->getHeight() >= minimum);
                for (auto* b : {&v->learnButton(), &v->removeButton(), &v->rangeButton()})
                {
                    if (!b->isVisible())
                        continue;
                    CHECK(b->getHeight() >= minimum);
                    CHECK(b->getWidth() >= minimum);
                    CHECK(b->getRight() <= v->getWidth());
                    CHECK(b->getX() >= 0);
                }
                CHECK(v->learnButton().getX() >= v->removeButton().getRight());
                if (v->rangeButton().isVisible())
                    CHECK(v->removeButton().getX() >= v->rangeButton().getRight());
                CHECK(v->getRight() <= mv.getWidth());
            }
            for (auto* b : {&mv.unassignedToggle(), &mv.settingsLink(), static_cast<WsButton*>(&mv.channelSelect()),
                            static_cast<WsButton*>(&mv.sourceSelect()), &mv.allSourcesChip()})
                if (b->isVisible())
                {
                    CHECK(b->getHeight() >= minimum);
                    CHECK(b->getRight() <= mv.getWidth());
                }
            CHECK(mv.sourceChipsShown() != mv.sourceSelect().isVisible()); // chips o desplegable, nunca los dos
            if (mv.sourceChipsShown())
                for (const auto src : {MapSource::ProgramChange, MapSource::ControlChange, MapSource::Note,
                                       MapSource::Key, MapSource::Remote})
                    CHECK(mv.sourceChip(src).getHeight() >= minimum);
            // Nunca una tercera fila: todo el filtro en una sola línea, bajo la cabecera y sobre la tabla
            CHECK(mv.channelSelect().getY() == mv.filterEditor().getY());
            CHECK(mv.unassignedToggle().getY() == mv.filterEditor().getY());
            CHECK(mv.channelSelect().getBottom() <= mv.tableTop());
            // El filtro cabe: ancho útil en la ventana más estrecha
            CHECK(mv.filterEditor().getWidth() >= 120);
            CHECK(mv.filterEditor().getHeight() >= minimum);
            CHECK(mv.filterEditor().getRight() <= mv.getWidth());
        }
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: entering and leaving the mode never sends editor or learn orders",
                 "[ws114][ws114d][widget][invariant4]")
{
    for (const bool show : {false, true})
    {
        Rig r;
        if (show)
            REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
        const auto editors = r.engine->editorCalls().size();
        for (int round = 0; round < 3; ++round)
        {
            r.rack->showMode(Mode::Rack);
            r.rack->showMode(Mode::Mapping);
            r.rack->showMode(Mode::Cues);
            r.rack->showMode(Mode::Mapping);
        }
        CHECK(r.engine->editorCalls().size() == editors);
        CHECK_FALSE(r.engine->state().control.learnArmed);
        CHECK(r.engine->state().control.bindings.empty());
        CHECK_FALSE(r.engine->state().panic.on);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: mapping:* actions drive the same handlers as the buttons",
                 "[ws114][ws114d][widget][actions]")
{
    Rig r;
    CHECK(r.rack->runAction("mapping:learn:" + r.pcRow(2)) == "ok");
    CHECK(r.engine->state().control.learnArmed);
    CHECK(r.rack->runAction("mapping:tick:3") == "ok");
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK(r.rack->runAction("mapping:source:cc") == "ok");
    CHECK(r.view().filter().source == MapSource::ControlChange);
    CHECK(r.rack->runAction("mapping:source:all") == "ok");
    CHECK_FALSE(r.view().filter().source.has_value());
    CHECK(r.rack->runAction("mapping:channel:ch1") == "ok");
    CHECK(r.view().filter().channel == ChannelId{1});
    CHECK(r.rack->runAction("mapping:channel:all") == "ok");
    CHECK(r.rack->runAction("mapping:unassigned:0") == "ok");
    CHECK_FALSE(r.view().filter().showUnassigned);
    CHECK(r.rack->runAction("mapping:unassigned:1") == "ok");
    CHECK(r.rack->runAction("mapping:learn:nada") == "fila desconocida");
    CHECK(r.rack->runAction("mapping:source:xx") == "fuente desconocida");
    CHECK(r.rack->runAction("mapping:key:" + r.keyRow(1)) == "ok");
    CHECK(r.rack->runAction("mapping:chord:F5") == "ok");
    CHECK(r.engine->state().snapshots[1].keyTrigger == "F5");
    CHECK(r.rack->runAction("mapping:chord:F6") == "no se está capturando");
    CHECK(r.rack->runAction("mapping:remove:" + r.keyRow(1)) == "ok");
    CHECK(r.engine->state().snapshots[1].keyTrigger.empty());
    r.rack->showMode(Mode::Rack);
    CHECK(r.rack->runAction("mapping:filter:x") == "el modo Mapping no está a la vista");
}

TEST_CASE_METHOD(JuceFixture, "ws114d widget: texts keep their accents (no double encoding)",
                 "[ws114][ws114d][widget][texts]")
{
    Rig r;
    auto& mv = r.view();
    const auto check = [&](const juce::String& s)
    {
        INFO(s.toStdString());
        CHECK_FALSE(s.contains(juce::String::fromUTF8("\xc3\x83"))); // Ã
        CHECK_FALSE(s.contains(juce::String::fromUTF8("\xc3\x82"))); // Â
    };
    check(mv.countText());
    check(mv.lockText());
    check(mv.keyMessage());
    check(mv.settingsLink().text());
    check(mv.unassignedToggle().text());
    for (int i = 0; i < mv.rowCount(); ++i)
    {
        check(mv.rowView(i)->learnButton().text());
        check(mv.rowView(i)->removeButton().text());
        check(mv.rowView(i)->getTitle());
    }
    mv.setFilterText("zzzz");
    check(mv.emptyText());
    r.engine->setShowMode(true);
    check(mv.lockText());
    CHECK(mv.lockText().contains(juce::String::fromUTF8("sólo lectura")));
}

// ---- WS-144: densidad
// ------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws144 widget: the Mapping table starts high and shows ten rows at 1366x768",
                 "[ws114][ws114d][widget][ws144]")
{
    Rig r(Density::Normal, 1366, 768);
    auto& v = r.view();
    const int firstRowY = v.getY() + v.tableTop();
    INFO("primera fila en y = " << firstRowY << ", filas visibles = " << v.visibleRowCount());
    CHECK(firstRowY <= 240);
    CHECK(v.visibleRowCount() >= 10);
    // La tabla llega hasta abajo
    CHECK(v.getBottom() == r.rack->getHeight());
    // Los controles de la cabecera siguen en el objetivo mínimo y dentro de la vista
    const int minimum = minTouchTarget(Density::Normal);
    for (auto* b : {&v.settingsLink(), &v.unassignedToggle()})
    {
        CHECK(b->getHeight() >= minimum);
        CHECK(b->getBottom() <= v.tableTop());
    }
    CHECK(r.view().sourceChipsShown()); // a 1366 caben los chips de fuente junto al texto y al desplegable de canal
    // 1024 px: todo el filtro sigue en una sola fila (la tabla sólo baja la línea del estado MIDI)
    Rig mid(Density::Normal, 1024, 768);
    CHECK(mid.view().sourceChipsShown());
    CHECK(mid.view().getY() + mid.view().tableTop() <= 270);
    CHECK(mid.view().channelSelect().getY() == mid.view().filterEditor().getY());
    // Más estrecha (860 px): las fuentes pasan a «Fuente: Todas ▾»; nunca una tercera fila
    Rig narrow(Density::Normal, 860, 768);
    auto& nv = narrow.view();
    CHECK_FALSE(nv.sourceChipsShown());
    CHECK(nv.sourceSelect().isVisible());
    CHECK(nv.getY() + nv.tableTop() <= 270);
    CHECK(nv.visibleRowCount() >= 8);
    CHECK(nv.channelSelect().getY() == nv.filterEditor().getY());
    CHECK(nv.filterEditor().getWidth() >= 120);
    const auto allRows = nv.rowCount();
    CHECK(ws144::pickFromMenu(nv.sourceSelect(), "Nota").startsWith("Nota"));
    CHECK(nv.filter().source == MapSource::Note);
    CHECK(nv.sourceSelect().text() == "Fuente: Nota");
    CHECK(nv.sourceSelect().isSelected());
    CHECK(ws144::pickFromMenu(nv.sourceSelect(), "Todas").startsWith("Todas"));
    CHECK(nv.rowCount() == allRows);
}
