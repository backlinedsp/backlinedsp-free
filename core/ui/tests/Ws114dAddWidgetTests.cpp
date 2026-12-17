// WS-114 (d), etapa d2: «Añadir asignación» y el editor del rango del modo Mapping con widgets JUCE sin ventana sobre
// MockEngine. Cubre el flujo de tres pasos para cada acción (acción, objetivo, origen), el aprendizaje desde el panel y
// la entrada manual de un CC o una nota, el fader deshabilitado «En la 1.1» (no se envía nada), la búsqueda de
// parámetros, el canal preseleccionado del selector, el rango con `min`/`max`/`inverted`, el bloqueo con SHOW y los
// textos sin doble codificación. Las pulsaciones llaman a los mismos manejadores que un toque; nunca hay entrada
// simulada del sistema. Nombres de TEST_CASE sólo ASCII.

#include "Ws144PatchMenu.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/MappingPanels.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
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
    MappingAddPanel& add()
    {
        REQUIRE(view().addPanel() != nullptr);
        return *view().addPanel();
    }
    void engineLearns()
    {
        engine->update(0.1);
        engine->update(0.2);
    }
    const ChannelView& channel(std::size_t i) const
    {
        return engine->state().channels[i];
    }
    /// El primer plugin con parámetros del canal `i` y el primero de ellos.
    std::pair<PluginId, ParamView> firstParam(std::size_t i) const
    {
        const auto plugin = engine->state().channels[i].slots[0].id;
        const auto detail = engine->pluginDetail(plugin);
        REQUIRE_FALSE(detail.params.empty());
        return {plugin, detail.params[0]};
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: the action list has eight entries and the fader is disabled for 1.1",
                 "[ws114][ws114d][add][widget]")
{
    Rig r;
    auto& mv = r.view();
    CHECK_FALSE(mv.addOpen());
    CHECK(mv.addButton().isEnabled());
    CHECK(mv.addButton().text() == juce::String::fromUTF8("Añadir asignación"));
    mv.addButton().onClick();
    REQUIRE(mv.addOpen());
    auto& panel = r.add();
    CHECK(panel.step() == MappingAddPanel::Step::Action);
    REQUIRE(panel.entryCount() == 8);
    CHECK(panel.title().contains(juce::String::fromUTF8("¿Qué hace?")));
    CHECK_FALSE(panel.backButton().isVisible()); // no hay paso anterior

    const auto& fader = panel.entries().back();
    CHECK_FALSE(fader.enabled);
    CHECK(fader.text.find("En la 1.1") != std::string::npos);
    CHECK(fader.text.find("Fader") == 0);
    REQUIRE(panel.entryButton(7) != nullptr);
    CHECK_FALSE(panel.entryButton(7)->isEnabled());
    panel.entryButton(7)->onClick(); // aunque se llame, no avanza
    panel.chooseAction(MapAction::Fader);
    CHECK(panel.step() == MappingAddPanel::Step::Action);
    for (int i = 0; i < 7; ++i)
        CHECK(panel.entryButton(i)->isEnabled());

    // Nada se envió: sin bindings y sin aprendizaje
    CHECK(r.engine->state().control.bindings.empty());
    CHECK_FALSE(r.engine->state().control.learnArmed);

    // Cancelar cierra
    panel.cancelButton().onClick();
    CHECK_FALSE(mv.addOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: a parameter assignment by hand with range, then the CC moves it",
                 "[ws114][ws114d][add][widget][param]")
{
    Rig r;
    auto& mv = r.view();
    const auto [plugin, param] = r.firstParam(0);
    const auto channel = r.channel(0).id;
    mv.openAdd();
    auto& p = r.add();

    p.chooseAction(MapAction::Param);
    CHECK(p.step() == MappingAddPanel::Step::Channel);
    CHECK(p.title().contains(juce::String::fromUTF8("¿Qué canal?")));
    CHECK(p.backButton().isVisible());
    REQUIRE(p.entryCount() == static_cast<int>(r.engine->state().channels.size()));
    p.chooseChannel(channel);
    CHECK(p.step() == MappingAddPanel::Step::Plugin);
    REQUIRE(p.entryCount() == static_cast<int>(r.channel(0).slots.size()));
    p.choosePlugin(plugin);
    CHECK(p.step() == MappingAddPanel::Step::Param);
    CHECK(p.entryCount() >= 1);
    p.chooseParam(param.id);
    CHECK(p.step() == MappingAddPanel::Step::Source);
    CHECK(p.draft().action == MapAction::Param);
    CHECK(p.draft().plugin == plugin);
    CHECK(p.draft().param == param.id);

    // Sin número todavía: no se puede añadir, pero sí aprender
    CHECK_FALSE(p.addButton().isEnabled());
    CHECK(p.learnButton().isEnabled());
    CHECK(p.kindButton(MidiSourceKind::ControlChange).isSelected());
    CHECK(p.kindButton(MidiSourceKind::ControlChange).isVisible());
    CHECK(p.kindButton(MidiSourceKind::Note).isVisible());
    CHECK_FALSE(p.kindButton(MidiSourceKind::ProgramChange).isVisible()); // un PC no mueve un parámetro

    p.setKind(MidiSourceKind::ControlChange);
    p.setMidiChannel(0);
    p.setNumber(7);
    p.setRange(0.1f, 0.9f, true);
    CHECK(p.draft().number == 7);
    CHECK(p.addButton().isEnabled());
    CHECK(p.problem().isEmpty());
    p.addButton().onClick();

    REQUIRE(r.engine->state().control.bindings.size() == 1);
    const auto b = r.engine->state().control.bindings[0]; // copia: el motor simulado reconstruye su estado
    CHECK(b.source == MidiSource{MidiSourceKind::ControlChange, 0, 7, std::nullopt});
    CHECK(b.action.kind == ControlActionKind::SetParam);
    CHECK(b.action.param.plugin == plugin);
    CHECK(b.action.param.param == param.id);
    CHECK(b.action.min == 0.1f);
    CHECK(b.action.max == 0.9f);
    CHECK(b.action.inverted);
    CHECK_FALSE(mv.addOpen()); // el panel se cierra al añadir

    // La fila nueva dice lo que hace
    auto* row = mv.rowViewById(bindingIdToString(b.id));
    REQUIRE(row != nullptr);
    CHECK(row->row().actionText == juce::String::fromUTF8("Parámetro de plugin").toStdString());
    CHECK(row->row().options == "10 % a 90 %, invertido");
    CHECK(row->row().detail == "CC 7 · cualquier canal");
    CHECK(row->rangeButton().isVisible());

    // Y el CC mueve el parámetro (el motor simulado hace lo que el real): invertido, 127 -> el mínimo del rango
    r.engine->simulateMidi({MidiSourceKind::ControlChange, 3, 7, 127, 0});
    CHECK(r.engine->pluginDetail(plugin).params[0].value == Catch::Approx(0.1f));
    r.engine->simulateMidi({MidiSourceKind::ControlChange, 3, 7, 0, 0});
    CHECK(r.engine->pluginDetail(plugin).params[0].value == Catch::Approx(0.9f));
    CHECK(mv.rowViewById(bindingIdToString(b.id))->row().lastValue == "0");
}

TEST_CASE_METHOD(JuceFixture,
                 "ws114d add widget: the parameter list searches without accents and says when nothing matches",
                 "[ws114][ws114d][add][widget][param]")
{
    Rig r;
    const auto [plugin, param] = r.firstParam(0);
    r.view().openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Param);
    p.chooseChannel(r.channel(0).id);
    p.choosePlugin(plugin);
    REQUIRE(p.step() == MappingAddPanel::Step::Param);
    const auto all = p.entryCount();
    REQUIRE(all >= 1);
    p.setSearch(juce::String::fromUTF8(param.name.substr(0, 3).c_str()).toUpperCase());
    CHECK(p.entryCount() >= 1);
    CHECK(p.entries()[0].text.find(param.name.substr(0, 3)) != std::string::npos);
    p.setSearch("zzzzzzzz");
    REQUIRE(p.entryCount() == 1);
    CHECK_FALSE(p.entries()[0].enabled);
    CHECK(p.entries()[0].text.find(juce::String::fromUTF8("Ningún").toStdString()) == 0);
    p.entryButton(0)->onClick(); // no es elegible
    CHECK(p.step() == MappingAddPanel::Step::Param);
    CHECK(p.searchEditor().isVisible());
    p.setSearch({});
    CHECK(p.entryCount() == all);

    // Atrás recorre los pasos al revés y Esc hace lo mismo
    p.back();
    CHECK(p.step() == MappingAddPanel::Step::Plugin);
    p.back();
    CHECK(p.step() == MappingAddPanel::Step::Channel);
    CHECK(p.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(p.step() == MappingAddPanel::Step::Action);
    CHECK(r.view().addOpen()); // Esc en el primer paso cierra, no antes
    CHECK(p.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(r.view().addOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: Aprender arms the learn, closes the panel and the new row shows up",
                 "[ws114][ws114d][add][widget][learn]")
{
    Rig r;
    auto& mv = r.view();
    const auto channel = r.channel(1).id;
    mv.openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Mute);
    CHECK(p.step() == MappingAddPanel::Step::Channel);
    p.chooseChannel(channel); // el mute no pide plugin
    CHECK(p.step() == MappingAddPanel::Step::Source);
    CHECK_FALSE(p.draft().plugin.isValid());
    CHECK(p.learnButton().isEnabled());
    p.learnButton().onClick();

    CHECK_FALSE(mv.addOpen());
    CHECK(r.engine->state().control.learnArmed);
    CHECK(mv.learningRow() == "+"); // el binding nuevo todavía no tiene fila
    CHECK(mv.header().learnLine.find("Esperando MIDI") == 0);
    CHECK(mv.cancelLearnButton().isVisible());
    CHECK(mv.cancelLearnButton().isEnabled());

    r.engineLearns(); // el motor simulado "recibe" un CC
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK(mv.learningRow().empty());
    CHECK_FALSE(mv.cancelLearnButton().isVisible());
    REQUIRE(r.engine->state().control.bindings.size() == 1);
    const auto& b = r.engine->state().control.bindings[0];
    CHECK(b.action.kind == ControlActionKind::SetMute);
    CHECK(b.action.channel == channel);
    auto* row = mv.rowViewById(bindingIdToString(b.id));
    REQUIRE(row != nullptr);
    CHECK(row->row().target.find(r.channel(1).name) != std::string::npos);
    CHECK(row->row().options == "Activa desde 64");
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: cancelling the learn started from the panel disarms it",
                 "[ws114][ws114d][add][widget][learn]")
{
    Rig r;
    auto& mv = r.view();
    mv.openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Panic);
    CHECK(p.step() == MappingAddPanel::Step::Source);       // el pánico no pide objetivo
    CHECK(p.kindButton(MidiSourceKind::Note).isSelected()); // por defecto, una nota (pedal momentáneo)
    p.learnButton().onClick();
    REQUIRE(r.engine->state().control.learnArmed);
    mv.cancelLearnButton().onClick();
    CHECK_FALSE(r.engine->state().control.learnArmed);
    CHECK(mv.learningRow().empty());
    CHECK_FALSE(mv.cancelLearnButton().isVisible());
    CHECK(r.engine->state().control.bindings.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: every other action reaches the source step and adds by hand",
                 "[ws114][ws114d][add][widget]")
{
    Rig r;
    auto& mv = r.view();
    const auto snapshot = r.engine->state().snapshots[1].id;
    const auto plugin = r.channel(1).slots[0].id;

    // Recuperar snapshot, con un Program Change a mano
    mv.openAdd();
    {
        auto& p = r.add();
        p.chooseAction(MapAction::RecallSnapshot);
        CHECK(p.step() == MappingAddPanel::Step::Snapshot);
        REQUIRE(p.entryCount() == static_cast<int>(r.engine->state().snapshots.size()));
        p.chooseSnapshot(snapshot);
        CHECK(p.step() == MappingAddPanel::Step::Source);
        CHECK(p.kindButton(MidiSourceKind::ProgramChange).isSelected());
        p.setNumber(42);
        p.setMidiChannel(5);
        p.addButton().onClick();
    }
    // Bypass: canal, plugin y una nota
    mv.openAdd();
    {
        auto& p = r.add();
        p.chooseAction(MapAction::Bypass);
        p.chooseChannel(r.channel(1).id);
        CHECK(p.step() == MappingAddPanel::Step::Plugin);
        p.choosePlugin(plugin);
        CHECK(p.step() == MappingAddPanel::Step::Source); // el bypass no pide parámetro
        p.setKind(MidiSourceKind::Note);
        p.setNumber(40);
        p.addButton().onClick();
    }
    // Siguiente y anterior snapshot: sin objetivo
    for (const auto action : {MapAction::NextSnapshot, MapAction::PreviousSnapshot})
    {
        mv.openAdd();
        auto& p = r.add();
        p.chooseAction(action);
        CHECK(p.step() == MappingAddPanel::Step::Source);
        p.setKind(MidiSourceKind::Note);
        p.setNumber(action == MapAction::NextSnapshot ? 60 : 61);
        p.addButton().onClick();
    }
    const auto& bs = r.engine->state().control.bindings;
    REQUIRE(bs.size() == 4);
    CHECK(bs[0].action == ControlAction{.kind = ControlActionKind::RecallSnapshot, .snapshot = snapshot});
    CHECK(bs[0].source == MidiSource{MidiSourceKind::ProgramChange, 5, 42, std::nullopt});
    CHECK(bs[1].action.kind == ControlActionKind::SetBypass);
    CHECK(bs[1].action.plugin == plugin);
    CHECK(bs[1].source.kind == MidiSourceKind::Note);
    CHECK(bs[2].action.kind == ControlActionKind::StepSnapshot);
    CHECK(bs[2].action.step == 1);
    CHECK(bs[3].action.step == -1);
    // Las cuatro filas están en la tabla con su texto
    CHECK(mv.rowViewById(bindingIdToString(bs[1].id))->row().actionText == "Bypass de plugin");
    CHECK(mv.rowViewById(bindingIdToString(bs[2].id))->row().actionText == "Cue siguiente");
    CHECK(mv.rowViewById(bindingIdToString(bs[3].id))->row().actionText == "Cue anterior");
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: a number out of range is refused and the panel says why",
                 "[ws114][ws114d][add][widget]")
{
    Rig r;
    r.view().openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Mute);
    p.chooseChannel(r.channel(0).id);
    p.setNumber(200);
    CHECK(p.problem() == juce::String::fromUTF8("El número va de 0 a 127."));
    CHECK_FALSE(p.addButton().isEnabled());
    p.addButton().onClick(); // aunque se llame, no envía nada
    CHECK(r.engine->state().control.bindings.empty());
    CHECK(r.view().addOpen());
    p.setNumber(127);
    CHECK(p.problem().isEmpty());
    CHECK(p.addButton().isEnabled());
    p.clearNumber(); // vacío: otra vez falta el número, pero ya no es un error escrito
    CHECK_FALSE(p.draft().number.has_value());
    CHECK_FALSE(p.addButton().isEnabled());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: the channel chosen in the header is the starting point",
                 "[ws114][ws114d][add][widget]")
{
    Rig r;
    auto& mv = r.view();
    REQUIRE(ws144::pickFromMenu(mv.channelSelect(), "2 ").startsWith("2 "));
    REQUIRE(mv.filter().channel == r.channel(1).id);
    mv.openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Mute);
    CHECK(p.step() == MappingAddPanel::Step::Source); // se salta el paso del canal
    CHECK(p.draft().channel == r.channel(1).id);
    p.back();
    CHECK(p.step() == MappingAddPanel::Step::Channel); // y Atrás lo enseña para poder cambiarlo
    p.chooseChannel(r.channel(2).id);
    CHECK(p.draft().channel == r.channel(2).id);

    // Con un parámetro, el canal preseleccionado lleva directo a elegir el plugin
    p.back();
    p.back();
    p.chooseAction(MapAction::Param);
    CHECK(p.step() == MappingAddPanel::Step::Plugin);
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: with SHOW the panels do not open and an open one closes",
                 "[ws114][ws114d][add][widget][show]")
{
    Rig r;
    auto& mv = r.view();
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = r.channel(0).id;
    REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt}, mute, "m") == CommandResult::Ok);
    const auto id = bindingIdToString(r.engine->state().control.bindings[0].id);

    mv.openAdd();
    REQUIRE(mv.addOpen());
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    CHECK_FALSE(mv.addOpen());               // SHOW lo cierra
    CHECK(mv.addButton().getAlpha() < 1.0f); // el botón se ve atenuado
    mv.openAdd();
    CHECK_FALSE(mv.addOpen());
    mv.openRange(mv.rowViewById(id)->row());
    CHECK_FALSE(mv.rangeOpen());
    CHECK(r.engine->state().control.bindings.size() == 1);
    CHECK(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 8, std::nullopt}, mute, "x") ==
          CommandResult::Locked);
    CHECK(r.engine->updateBinding(1, std::nullopt, std::nullopt, std::string("y")) == CommandResult::Locked);
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    CHECK(mv.addButton().getAlpha() == 1.0f);
    mv.openAdd();
    CHECK(mv.addOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: the range editor changes min, max and inverted and can be cancelled",
                 "[ws114][ws114d][range][widget]")
{
    Rig r;
    auto& mv = r.view();
    const auto [plugin, param] = r.firstParam(0);
    ControlAction a;
    a.kind = ControlActionKind::SetParam;
    a.param = {plugin, param.id};
    a.min = 0.2f;
    a.max = 0.8f;
    REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt}, a, "g") == CommandResult::Ok);
    const auto id = bindingIdToString(r.engine->state().control.bindings[0].id);

    auto* row = mv.rowViewById(id);
    REQUIRE(row != nullptr);
    CHECK(row->rangeButton().isEnabled());
    row->rangeButton().onClick();
    REQUIRE(mv.rangeOpen());
    auto& panel = *mv.rangePanel();
    CHECK(panel.minPercent() == 20);
    CHECK(panel.maxPercent() == 80);
    CHECK_FALSE(panel.inverted());
    CHECK(panel.summary() == juce::String::fromUTF8("De 20 % a 80 %"));

    // Cancelar no toca nada
    panel.setMinPercent(0);
    panel.cancelButton().onClick();
    CHECK_FALSE(mv.rangeOpen());
    CHECK(r.engine->state().control.bindings[0].action.min == 0.2f);

    // Aceptar manda la orden de actualizar con el rango nuevo
    mv.rowViewById(id)->rangeButton().onClick();
    REQUIRE(mv.rangeOpen());
    mv.rangePanel()->setMinPercent(10);
    mv.rangePanel()->setMaxPercent(95);
    mv.rangePanel()->invertedButton().onClick();
    CHECK(mv.rangePanel()->inverted());
    CHECK(mv.rangePanel()->summary() == juce::String::fromUTF8("De 10 % a 95 %, invertido"));
    mv.rangePanel()->acceptButton().onClick();
    CHECK_FALSE(mv.rangeOpen());
    const auto& action = r.engine->state().control.bindings[0].action;
    CHECK(action.min == 0.1f);
    CHECK(action.max == 0.95f);
    CHECK(action.inverted);
    CHECK(mv.rowViewById(id)->row().options == "10 % a 95 %, invertido");

    // Un rango al revés se avisa en el resumen, pero se admite (es otra forma de invertir)
    mv.rowViewById(id)->rangeButton().onClick();
    mv.rangePanel()->setMinPercent(90);
    mv.rangePanel()->setMaxPercent(10);
    CHECK(mv.rangePanel()->summary().contains(juce::String::fromUTF8("al revés")));
    // Esc cancela
    CHECK(mv.rangePanel()->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(mv.rangeOpen());
    // Sólo las filas de parámetro tienen rango
    CHECK_FALSE(mv.rowViewById(id) == nullptr);
    mv.openRange(mv.rowViewById("panic")->row());
    CHECK_FALSE(mv.rangeOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws114d add widget: panels fit in every window and keep the touch targets",
                 "[ws114][ws114d][add][widget][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
        for (const auto size : {std::pair{1024, 640}, std::pair{1280, 720}, std::pair{1366, 768}})
        {
            Rig r(d, size.first, size.second);
            auto& mv = r.view();
            const int minimum = minTouchTarget(d);
            INFO("densidad " << densityName(d) << " " << size.first << "x" << size.second);
            const auto [plugin, param] = r.firstParam(0);
            mv.openAdd();
            auto& p = r.add();
            const auto inside = [&](juce::Component& c)
            {
                if (!c.isVisible())
                    return;
                const auto b = c.getBounds();
                CHECK(b.getX() >= p.boxBounds().getX());
                CHECK(b.getRight() <= p.boxBounds().getRight());
                CHECK(b.getY() >= p.boxBounds().getY());
                CHECK(b.getBottom() <= p.boxBounds().getBottom());
            };
            const auto auditButtons = [&]
            {
                for (auto* b : {&p.backButton(), &p.cancelButton(), &p.learnButton(), &p.addButton()})
                {
                    if (!b->isVisible())
                        continue;
                    CHECK(b->getHeight() >= minimum);
                    CHECK(b->getWidth() >= minimum);
                    inside(*b);
                }
            };
            CHECK(p.boxBounds().getWidth() <= mv.getWidth());
            CHECK(p.boxBounds().getHeight() <= mv.getHeight());
            for (int i = 0; i < p.entryCount(); ++i)
                CHECK(p.entryButton(i)->getHeight() >= minimum);
            auditButtons();
            p.chooseAction(MapAction::Param);
            p.chooseChannel(r.channel(0).id);
            p.choosePlugin(plugin);
            CHECK(p.searchEditor().getHeight() >= minimum);
            p.chooseParam(param.id);
            REQUIRE(p.step() == MappingAddPanel::Step::Source);
            auditButtons();
            for (const auto kind : {MidiSourceKind::ControlChange, MidiSourceKind::Note})
            {
                auto& b = p.kindButton(kind);
                CHECK(b.getHeight() >= minimum);
                inside(b);
            }
            inside(p.numberEditor());
            CHECK(p.numberEditor().getHeight() >= minimum);
            // El rango (De/A, invertido) cabe en la caja aun en la ventana más pequeña
            CHECK(p.learnButton().getBottom() <= p.boxBounds().getBottom());
            CHECK(p.backButton().getY() >=
                  p.learnButton().getBottom()); // los botones de abajo no se pisan con los de arriba

            // El editor del rango, igual
            p.cancelButton().onClick();
            ControlAction a;
            a.kind = ControlActionKind::SetParam;
            a.param = {plugin, param.id};
            REQUIRE(r.engine->addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt}, a, "g") ==
                    CommandResult::Ok);
            const auto id = bindingIdToString(r.engine->state().control.bindings[0].id);
            mv.rowViewById(id)->rangeButton().onClick();
            REQUIRE(mv.rangeOpen());
            auto& rp = *mv.rangePanel();
            for (auto* b : {&rp.acceptButton(), &rp.cancelButton(), &rp.invertedButton()})
            {
                CHECK(b->getHeight() >= minimum);
                CHECK(b->getWidth() >= minimum);
                CHECK(b->getBounds().getRight() <= rp.boxBounds().getRight());
                CHECK(b->getBounds().getBottom() <= rp.boxBounds().getBottom());
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws114d add widget: panel texts keep their accents and the panel buttons say what they do",
                 "[ws114][ws114d][add][widget][texts]")
{
    Rig r;
    r.view().openAdd();
    auto& p = r.add();
    const auto noMojibake = [&](const juce::String& s)
    {
        INFO(s.toStdString());
        CHECK_FALSE(s.contains(juce::String::fromUTF8("\xc3\x83")));
        CHECK_FALSE(s.contains(juce::String::fromUTF8("\xc3\x82")));
    };
    noMojibake(p.title());
    for (int i = 0; i < p.entryCount(); ++i)
        noMojibake(p.entryButton(i)->text());
    p.chooseAction(MapAction::Mute);
    p.chooseChannel(r.channel(0).id);
    noMojibake(p.title());
    noMojibake(p.problem());
    for (auto* b : {&p.backButton(), &p.cancelButton(), &p.learnButton(), &p.addButton()})
        noMojibake(b->text());
    CHECK(p.backButton().text() == juce::String::fromUTF8("Atrás"));
    CHECK(p.learnButton().text() == "Aprender");
    CHECK(p.addButton().text() == juce::String::fromUTF8("Añadir"));
    CHECK(p.cancelButton().text() == "Cancelar");
}

TEST_CASE_METHOD(JuceFixture, "ws144 add widget: the parameter list is left aligned and shows twelve rows at 1366x768",
                 "[ws114][ws114d][add][widget][ws144]")
{
    Rig r(Density::Normal, 1366, 768);
    auto& mv = r.view();
    const auto [plugin, param] = r.firstParam(0);
    mv.openAdd();
    auto& p = r.add();
    p.chooseAction(MapAction::Param);
    p.chooseChannel(r.channel(0).id);
    p.choosePlugin(plugin);
    REQUIRE(p.step() == MappingAddPanel::Step::Param);
    INFO("filas visibles = " << p.visibleEntryRows());
    CHECK(p.visibleEntryRows() >= 12);
    REQUIRE(p.entryCount() >= 1);
    CHECK(dynamic_cast<ListRowButton*>(p.entryButton(0)) != nullptr); // texto a la izquierda, no centrado
    const int minimum = minTouchTarget(Density::Normal);
    for (int i = 0; i < p.entryCount(); ++i)
        CHECK(p.entryButton(i)->getHeight() >= minimum);
    // La búsqueda, Atrás y Cancelar comparten la fila de arriba sin solaparse
    CHECK(p.searchEditor().getHeight() >= minimum);
    CHECK_FALSE(p.searchEditor().getBounds().intersects(p.backButton().getBounds()));
    CHECK_FALSE(p.searchEditor().getBounds().intersects(p.cancelButton().getBounds()));
    CHECK_FALSE(p.backButton().getBounds().intersects(p.cancelButton().getBounds()));
    CHECK(p.searchEditor().getY() == p.backButton().getY());
    CHECK(p.searchEditor().getBottom() <= p.boxBounds().getBottom());
}
