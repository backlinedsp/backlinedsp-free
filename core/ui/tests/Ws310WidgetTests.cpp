// WS-310 (l): nombres accesibles y textos de los widgets de Cues y Mapping (la lista y el detalle de cues, la tabla del
// Mapping, el panel «Añadir asignación» y el editor del rango), en `es` (iguales que antes), en `qps-ploc` (entre ⟦ ⟧)
// y en `en` (sin español en los botones). Widgets JUCE sin ventana sobre MockEngine: nada en el escritorio, ninguna
// entrada simulada, ningún dispositivo de audio ni MIDI. Cada test fija el idioma ANTES de construir las vistas (los
// textos se leen al construir) y lo devuelve a `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/MappingPanels.h"
#include "backlinedsp/ui/MappingView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace i18n = backlinedsp::i18n;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

juce::String u(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

bool wrapped(const juce::String& text)
{
    INFO(text);
    return text.startsWith(u("\xE2\x9F\xA6")) && text.endsWith(u("\xE2\x9F\xA7"));
}

bool hasLetters(const juce::String& text)
{
    for (auto c : text)
        if (juce::CharacterFunctions::isLetter(c))
            return true;
    return false;
}

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

/// Nombres accesibles, descripciones y textos de botón del árbol de componentes.
void collect(juce::Component& root, std::vector<juce::String>& titles, std::vector<juce::String>& descriptions,
             std::vector<juce::String>& texts)
{
    if (root.getTitle().isNotEmpty())
        titles.push_back(root.getTitle());
    if (root.getDescription().isNotEmpty())
        descriptions.push_back(root.getDescription());
    if (auto* b = dynamic_cast<WsButton*>(&root))
        texts.push_back(b->text());
    if (auto* s = dynamic_cast<SelectButton*>(&root))
        texts.push_back(s->text());
    for (auto* child : root.getChildren())
        collect(*child, titles, descriptions, texts);
}

bool has(const std::vector<juce::String>& list, const juce::String& wanted)
{
    return std::find(list.begin(), list.end(), wanted) != list.end();
}

/// La vista de Cues sobre la sesión de demostración (3 cues; el primero, activo).
struct CuesRig
{
    explicit CuesRig(Density d = Density::Normal) : engine(makeEngine()), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, 720);
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult, const juce::String& text) { lastOk = text; };
        view.onStatus = [this](const juce::String& text, NoticeClass) { status = text; };
        view.refresh();
    }
    ~CuesRig()
    {
        engine->setListener({});
    }
    std::unique_ptr<MockEngine> engine;
    SnapshotsView view;
    juce::String lastOk, status;
};

/// La vista de Mapping sobre la misma sesión.
struct MappingRig
{
    explicit MappingRig(Density d = Density::Normal) : engine(makeEngine()), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1366, 768);
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult, const juce::String& text) { lastOk = text; };
        view.onStatus = [this](const juce::String& text, NoticeClass) { status = text; };
        view.refresh();
    }
    ~MappingRig()
    {
        engine->setListener({});
    }
    std::unique_ptr<MockEngine> engine;
    MappingView view;
    juce::String lastOk, status;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws310 l es: Cues conserva sus textos y nombres accesibles", "[ws310][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::language() == "es");
    CuesRig r;
    auto& v = r.view;
    CHECK(v.getTitle() == "Cues");
    // El primero es el activo y la sesión de demostración tiene cambios desde su recall.
    CHECK(v.selectedIndex() == 0);
    CHECK(v.selectedIsActive());
    const auto changed = v.diff().total;
    REQUIRE(changed == 2);
    CHECK(v.recallButton().text() == "Recall (2 cambios)");
    CHECK(v.recallButton().getTitle() == "Recall del cue seleccionado, 2 cambios");
    CHECK(v.updateButton().text() == "Actualizar con estos cambios");
    CHECK(v.updateButton().getTitle() == "Actualizar cue con estos cambios");
    CHECK(v.diffHeading() == u("Cambios desde el recall (2)"));
    // Tras el recall no queda nada por cambiar.
    v.recallSelected();
    CHECK(v.diff().empty());
    CHECK(v.recallButton().text() == "Recall");
    CHECK(v.recallButton().getTitle() == "Recall del cue seleccionado");
    CHECK(v.updateButton().text() == "Actualizar");
    CHECK(v.updateButton().getTitle() == "Actualizar cue con el estado actual");
    CHECK(v.diffHeading() == "Sin cambios desde el recall");
    CHECK(v.triggersToggle().text() == u("Disparadores \xC2\xB7 ocultar"));
    CHECK(v.keyButton().text() == "Sin tecla");
    CHECK(v.keyButton().getTitle() == "Tecla de disparo del cue: sin tecla. Pulsa para elegir otra");
    CHECK(v.noColourButton().text() == "Sin color");
    CHECK(v.noColourButton().getTitle() == "Quitar el color del cue");
    CHECK(v.keyClearButton().getTitle() == "Quitar la tecla de disparo del cue");
    CHECK(v.keyReassignButton().getTitle() == "Quitar la tecla al otro cue y asignarla a este");
    CHECK(v.keyReassignButton().text() == "Reasignar");
    CHECK(v.keyCancelButton().text() == "Cancelar");
    CHECK(v.showAllButton().text() == "Mostrar todo");
    CHECK(v.deleteButton().getTitle() == "Borrar cue");
    CHECK(v.keyMessage().isEmpty());

    // Otro cue: cambios por hacer.
    v.select(2);
    const auto n = v.diff().total;
    REQUIRE(n > 1);
    CHECK(v.recallButton().text() == "Recall (" + juce::String(n) + " cambios)");
    CHECK(v.recallButton().getTitle() == "Recall del cue seleccionado, " + juce::String(n) + " cambios");
    CHECK(v.diffHeading() == u("Qu\xC3\xA9 cambiar\xC3\xA1 (") + juce::String(n) + ")");
    CHECK(v.updateButton().text() == "Actualizar");
    v.setShowAll(true);
    CHECK(v.showAllButton().text() == "Mostrar menos");
    v.setShowAll(false);
    CHECK(v.showAllButton().text() == "Mostrar todo");

    // Nombres accesibles del resto del árbol.
    std::vector<juce::String> titles, descriptions, texts;
    collect(v, titles, descriptions, texts);
    CHECK(has(titles, "Guardar nuevo cue"));
    CHECK(has(titles, "Cue anterior"));
    CHECK(has(titles, "Cue siguiente"));
    CHECK(has(titles, "Nuevo nombre del cue"));
    CHECK(has(titles, "Color 1"));
    CHECK(has(titles, "Color 8"));
    CHECK(has(titles, "Canal: menos 1"));
    CHECK(has(titles, "Canal: mas 1"));
    CHECK(has(titles, "Programa: menos 10"));
    CHECK(has(titles, "Programa: mas 10"));
    CHECK(has(descriptions, "Canal 1"));
    CHECK(has(texts, "Guardar nuevo"));
    CHECK(has(texts, "Renombrar"));
    CHECK(has(texts, "Aceptar"));
    CHECK(has(texts, "Asignar"));
    CHECK(has(texts, "Quitar"));
    CHECK(has(texts, "Quitar tecla"));
    CHECK(has(descriptions, "seleccionado"));
    CHECK(has(titles, "Recall 1: " + juce::String::fromUTF8(r.engine->state().snapshots[0].name.c_str())));

    // La fila: nombre y descripción (activo/seleccionado) con su disparador.
    v.select(0);
    CHECK(v.row(0)->getTitle().startsWith("Cue 1: "));
    CHECK(v.row(0)->getDescription() == "activo. seleccionado. Program Change: canal 1, programa 0");
    CHECK(v.row(1)->getDescription() == "Program Change: canal 1, programa 1");
    v.select(1);
    CHECK(v.row(0)->getDescription() == "activo. Program Change: canal 1, programa 0");
    CHECK(v.row(1)->getDescription() == "seleccionado. Program Change: canal 1, programa 1");

    // Resultados de las acciones.
    v.setColourIndex(0);
    CHECK(r.lastOk == "Color cambiado");
    v.clearColour();
    CHECK(r.lastOk == "Color quitado");
    v.commitRename("Estribillo");
    CHECK(r.lastOk == "Cue renombrado");
    v.commitRename("   ");
    CHECK(r.status == u("El nombre no puede estar vac\xC3\xADo"));
    v.recallSelected();
    CHECK(r.lastOk == "Recall: Estribillo");
    v.updateSelected();
    CHECK(r.lastOk == "Cue actualizado con el estado actual");
    v.setPendingChannel(1);
    v.setPendingProgram(1);
    v.assignTrigger();
    CHECK(r.lastOk == "Program Change asignado");
    v.select(0);
    v.setPendingChannel(1);
    v.setPendingProgram(1);
    v.assignTrigger();
    CHECK(r.lastOk == u("Program Change asignado (tambi\xC3\xA9n lo usa el cue 2)"));
    v.clearTrigger();
    CHECK(r.lastOk == "Program Change quitado");
    v.saveNew();
    CHECK(r.lastOk == "Cue guardado");
    v.deleteSelected();
    CHECK(r.lastOk == "Cue borrado");
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: la tecla de disparo de un cue dice lo mismo que antes", "[ws310][widget]")
{
    const LanguageGuard guard;
    {
        CuesRig r;
        auto& v = r.view;
        CHECK(v.keyMessage().isEmpty());
        v.beginKeyCapture();
        REQUIRE(v.isCapturingKey());
        CHECK(v.keyMessage() == u("Esc cancela \xC2\xB7 Retroceso quita la tecla"));
        CHECK(v.keyButton().text() == u("Pulsa una tecla\xE2\x80\xA6"));
        // Una reservada se rechaza con motivo y sigue capturando.
        v.handleCaptureKey(*parseKeyChord("ctrl+Space"));
        // El nombre de la tecla («Ctrl+Space») viene de `keyChordLabel`, que no es de este grupo.
        CHECK(v.keyMessage() ==
              u("Ctrl+Space est\xC3\xA1 reservada por la app. Prueba con una tecla de funci\xC3\xB3n (F1 a F12) o una "
                "letra. Esc cancela."));
        v.handleCaptureKey(*parseKeyChord("F5"));
        CHECK(r.lastOk == "Tecla asignada: F5");
        CHECK(v.keyButton().text() == "Tecla: F5");
        CHECK(v.keyButton().getTitle() == "Tecla de disparo del cue: F5. Pulsa para elegir otra");
        // La misma otra vez y la repetida en otro cue.
        v.beginKeyCapture();
        v.handleCaptureKey(*parseKeyChord("F5"));
        CHECK(r.status == "Esa ya es la tecla de este cue");
        v.select(1);
        v.beginKeyCapture();
        v.handleCaptureKey(*parseKeyChord("F5"));
        REQUIRE(v.hasKeyConflict());
        CHECK(v.keyMessage().startsWith(u("Ya la usa 1 \xC2\xB7 ")));
        CHECK(v.keyMessage().endsWith(u(": \xC2\xBFreasignar?")));
        v.confirmKeyReassign();
        CHECK(r.lastOk.startsWith(u("Tecla reasignada: F5 (antes la usaba \xC2\xAB")));
        CHECK(r.lastOk.endsWith(u("\xC2\xBB)")));
        v.clearKey();
        CHECK(r.lastOk == "Tecla quitada");
    }
    {
        // SHOW: el motor responde bloqueado y el mensaje lo dice.
        CuesRig r;
        r.engine->setShowMode(true);
        r.view.refresh();
        CHECK(r.view.keyMessage() == "Bloqueado por el modo SHOW");
    }
    {
        // Táctil: sin teclado físico.
        CuesRig r(Density::Touch);
        CHECK(r.view.keyMessage() == u("Sin teclado f\xC3\xADsico no se puede capturar la tecla"));
        CHECK(r.view.keyButton().getTitle() ==
              u("Tecla de disparo del cue: sin tecla. Asignarla requiere un teclado f\xC3\xADsico, no disponible en "
                "modo T\xC3\xA1"
                "ctil"));
        r.view.beginKeyCapture();
        CHECK(r.status == u("La tecla se asigna con un teclado f\xC3\xADsico: en modo T\xC3\xA1"
                            "ctil no hay captura."));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws310 l qps-ploc: Cues sale entre marcas en nombres y botones", "[ws310][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    CuesRig r;
    auto& v = r.view;
    v.select(2);
    std::vector<juce::String> titles, descriptions, texts;
    collect(v, titles, descriptions, texts);
    CHECK(titles.size() > 40);
    for (const auto& t : titles)
        CHECK(wrapped(t));
    for (const auto& d : descriptions)
        CHECK(wrapped(d));
    for (const auto& t : texts)
        if (hasLetters(t))
            CHECK(wrapped(t));
    CHECK(wrapped(v.diffHeading()));
    CHECK(wrapped(v.recallButton().text()));
    CHECK(wrapped(v.updateButton().text()));
    CHECK(wrapped(v.triggersToggle().text()));
    CHECK(wrapped(v.keyButton().text()));
    v.beginKeyCapture();
    CHECK(wrapped(v.keyMessage()));
    v.handleCaptureKey(*parseKeyChord("ctrl+Space"));
    CHECK(wrapped(v.keyMessage()));
    v.setColourIndex(1);
    CHECK(wrapped(r.lastOk));
    v.saveNew();
    CHECK(wrapped(r.lastOk));
    v.commitRename("  ");
    CHECK(wrapped(r.status));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l en: Cues no deja botones en espanol", "[ws310][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CuesRig r;
    auto& v = r.view;
    v.select(2);
    // Una muestra por plantilla de valor inglés: el architect revisa el resto del inglés (tarea q).
    // WS-308: una sola comprobación exacta por caso (abajo); los demás textos leen el valor del catálogo.
    CHECK(v.recallButton().text() ==
          juce::String::fromUTF8(i18n::tr("app.cues.recall.changes", {{"count", v.diff().total}}).c_str()));
    std::vector<juce::String> titles, descriptions, texts;
    collect(v, titles, descriptions, texts);
    const auto spanish = u("\xC3\xA1\xC3\xA9\xC3\xAD\xC3\xB3\xC3\xBA\xC3\xB1\xC2\xBF\xC2\xA1");
    for (const auto& t : texts)
    {
        INFO(t);
        CHECK_FALSE(t.containsAnyOf(spanish));
    }
    for (const auto& t : descriptions)
    {
        INFO(t);
        CHECK_FALSE(t.containsAnyOf(spanish));
    }
    CHECK(v.diffHeading().startsWith("What will change ("));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: Mapping conserva sus textos y nombres accesibles", "[ws310][widget]")
{
    const LanguageGuard guard;
    MappingRig r;
    auto& v = r.view;
    CHECK(v.getTitle() == "Mapping");
    CHECK(v.countText() == "3 asignaciones");
    CHECK(v.allSourcesChip().text() == "Todas");
    CHECK(v.allSourcesChip().getTitle() == "Mostrar todas las fuentes");
    CHECK(v.sourceChip(MapSource::ProgramChange).text() == "PC");
    CHECK(v.sourceChip(MapSource::ProgramChange).getTitle() == "Filtrar por Program Change");
    CHECK(v.sourceChip(MapSource::ControlChange).getTitle() == "Filtrar por CC");
    CHECK(v.sourceChip(MapSource::Note).text() == "Nota");
    CHECK(v.sourceChip(MapSource::Remote).getTitle() == "Filtrar por OSC");
    CHECK(v.unassignedToggle().text() == "Sin asignar");
    CHECK(v.unassignedToggle().getTitle() == "Mostrar u ocultar las filas sin asignar");
    CHECK(v.settingsLink().text() == u("Ajustes \xE2\x80\xBA MIDI"));
    CHECK(v.settingsLink().getTitle() == u("Abrir Ajustes, secci\xC3\xB3n MIDI: dispositivo de entrada"));
    CHECK(v.addButton().text() == u("A\xC3\xB1"
                                    "adir asignaci\xC3\xB3n"));
    CHECK(v.addButton().getTitle() ==
          u("A\xC3\xB1"
            "adir una asignaci\xC3\xB3n de mando: par\xC3\xA1metro, bypass, mute, cue o p\xC3\xA1nico"));
    CHECK(v.sourceSelect().text() == "Fuente: Todas");
    CHECK(v.channelSelect().text() == "Canal: Todos");
    CHECK(v.filterEditor().getTitle() == "Filtrar las asignaciones por texto");
    CHECK(v.lockText().isEmpty());
    CHECK(v.emptyText().isEmpty());

    v.setSourceFilter(MapSource::ControlChange);
    CHECK(v.sourceSelect().text() == "Fuente: CC");
    v.setSourceFilter(std::nullopt);
    const auto channel = r.engine->state().channels[0];
    v.setChannelFilter(channel.id);
    CHECK(v.channelSelect().text() == "Canal: 1 " + juce::String::fromUTF8(channel.name.c_str()));
    v.setChannelFilter(std::nullopt);
    v.setFilterText("zzzz");
    CHECK(v.emptyText() == "Ninguna fila coincide con el filtro.");
    v.setFilterText({});

    // Una fila: nombre accesible y botones (el hueco del pánico es la primera).
    auto* row = v.rowView(0);
    REQUIRE(row != nullptr);
    CHECK(row->row().id == "panic");
    CHECK(row->getTitle() == u("\xE2\x80\x94, Sin asignar, P\xC3\xA1nico \xC2\xB7 Bypass global"));
    CHECK(row->learnButton().text() == "Aprender");
    CHECK(row->learnButton().getTitle() == u("Aprender: P\xC3\xA1nico \xC2\xB7 Bypass global"));
    CHECK(row->removeButton().text() == "Quitar");
    CHECK(row->removeButton().getTitle() == u("Quitar: P\xC3\xA1nico \xC2\xB7 Bypass global"));
    CHECK(row->rangeButton().text() == "Rango");
    CHECK(row->rangeButton().getTitle() == u("Rango: P\xC3\xA1nico \xC2\xB7 Bypass global"));
    // Una fila de tecla: Asignar, y Cancelar mientras captura.
    auto* key = v.rowViewById("sn" + std::to_string(r.engine->state().snapshots[0].id.value) + ":key");
    REQUIRE(key != nullptr);
    CHECK(key->learnButton().text() == "Asignar");
    v.beginKeyCapture(key->row());
    CHECK(v.keyMessage() == u("Pulsa la tecla \xC2\xB7 Esc cancela \xC2\xB7 Retroceso quita la tecla"));
    CHECK(v.rowViewById(key->row().id)->learnButton().text() == u("Pulsa una tecla\xE2\x80\xA6"));
    v.handleCaptureKey(*parseKeyChord("ctrl+Space"));
    CHECK(v.keyMessage().endsWith(" Esc cancela."));
    v.handleCaptureKey(*parseKeyChord("F5"));
    CHECK(r.lastOk == "Tecla asignada: F5");
    CHECK(v.rowViewById(key->row().id)->learnButton().text() == "Cambiar");
    v.remove(v.rowViewById(key->row().id)->row());
    CHECK(r.lastOk == "Tecla quitada");
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: Mapping en SHOW y sin enlace dice lo mismo que antes", "[ws310][widget]")
{
    const LanguageGuard guard;
    MappingRig r;
    r.engine->setShowMode(true);
    r.view.refresh();
    CHECK(
        r.view.lockText() ==
        u("Modo SHOW activo: la tabla es de s\xC3\xB3lo lectura. El p\xC3\xA1nico, el recall y las asignaciones que ya "
          "tienes siguen funcionando."));
    CHECK(r.view.header().device.find("Sin dispositivo MIDI") == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: el panel Anadir asignacion y el rango dicen lo mismo que antes",
                 "[ws310][widget]")
{
    const LanguageGuard guard;
    MappingRig r;
    auto& v = r.view;
    v.openAdd();
    auto* p = v.addPanel();
    REQUIRE(p != nullptr);
    CHECK(p->getTitle() == u("A\xC3\xB1"
                             "adir asignaci\xC3\xB3n"));
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBFQu\xC3\xA9 hace?"));
    REQUIRE(p->entryCount() == 8);
    CHECK(p->entryButton(0)->text() ==
          u("Par\xC3\xA1metro de plugin  \xC2\xB7  Un mando o fader MIDI mueve un par\xC3\xA1metro de un plugin"));
    CHECK(p->entryButton(0)->getTitle() ==
          u("Par\xC3\xA1metro de plugin. Un mando o fader MIDI mueve un par\xC3\xA1metro de un plugin"));
    CHECK(p->entries()[7].text == "Fader de canal  \xC2\xB7  En la 1.1");
    CHECK(p->entryButton(7)->text() ==
          u("Fader de canal  \xC2\xB7  En la 1.1  \xC2\xB7  Un fader MIDI mueve la ganancia de un canal"));
    CHECK(p->entryButton(7)->getTitle() ==
          u("Fader de canal  \xC2\xB7  En la 1.1. Un fader MIDI mueve la ganancia de un canal"));
    CHECK(p->backButton().text() == u("Atr\xC3\xA1s"));
    CHECK(p->cancelButton().text() == "Cancelar");

    // Pasos: cue, canal, plugin, parámetro y origen.
    p->chooseAction(MapAction::RecallSnapshot);
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBFQu\xC3\xA9 cue?"));
    REQUIRE(p->entryCount() == 3);
    CHECK(p->entries()[0].text.rfind("1 \xC2\xB7 ", 0) == 0);
    p->back();
    p->chooseAction(MapAction::Param);
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBFQu\xC3\xA9 canal?"));
    const auto channel = r.engine->state().channels[0];
    p->chooseChannel(channel.id);
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBFQu\xC3\xA9 plugin?"));
    p->choosePlugin(channel.slots[0].id);
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBFQu\xC3\xA9 par\xC3\xA1metro?"));
    p->setSearch("zzzzzzzz");
    REQUIRE(p->entryCount() == 1);
    CHECK(p->entries()[0].text == u("Ning\xC3\xBAn par\xC3\xA1metro coincide con la b\xC3\xBAsqueda"));
    p->setSearch({});
    p->chooseParam(r.engine->pluginDetail(channel.slots[0].id).params[0].id);
    CHECK(p->title() == u("A\xC3\xB1"
                          "adir asignaci\xC3\xB3n \xC2\xB7 \xC2\xBF"
                          "Con qu\xC3\xA9 mensaje?"));
    CHECK(p->kindButton(MidiSourceKind::ControlChange).text() == "CC");
    CHECK(p->kindButton(MidiSourceKind::Note).text() == "Nota");
    CHECK(p->kindButton(MidiSourceKind::ProgramChange).text() == "Program Change");
    CHECK(p->kindButton(MidiSourceKind::ControlChange).getTitle() == "Mensaje CC (mando o fader)");
    CHECK(p->kindButton(MidiSourceKind::Note).getTitle() == u("Mensaje de nota (bot\xC3\xB3n o pedal)"));
    CHECK(p->learnButton().text() == "Aprender");
    CHECK(p->learnButton().getTitle() == u("Aprender: mueva el mando o toque la nota"));
    CHECK(p->addButton().text() == u("A\xC3\xB1"
                                     "adir"));
    CHECK(p->addButton().getTitle() == u("A\xC3\xB1"
                                         "adir con el mensaje escrito"));
    CHECK(p->problem().isEmpty());
    p->setNumber(300);
    CHECK(p->problem() == u("El n\xC3\xBAmero va de 0 a 127."));
    p->setNumber(11);
    p->addButton().onClick();
    CHECK(r.lastOk == u("Asignaci\xC3\xB3n a\xC3\xB1"
                        "adida"));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: el editor del rango resume el rango como antes", "[ws310][widget]")
{
    const LanguageGuard guard;
    MappingRangePanel panel;
    MappingRow row;
    row.control.min = 0.1f;
    row.control.max = 0.9f;
    panel.open(row);
    CHECK(panel.getTitle() == u("Rango del par\xC3\xA1metro"));
    CHECK(panel.summary() == "De 10 % a 90 %");
    panel.setInverted(true);
    CHECK(panel.summary() == "De 10 % a 90 %, invertido");
    panel.setMinPercent(100);
    panel.setMaxPercent(20);
    CHECK(panel.summary() == u("De 100 % a 20 %, invertido \xC2\xB7 el rango va al rev\xC3\xA9s a prop\xC3\xB3sito"));
    panel.setInverted(false);
    CHECK(panel.summary() == u("De 100 % a 20 % \xC2\xB7 el rango va al rev\xC3\xA9s a prop\xC3\xB3sito"));
    CHECK(panel.acceptButton().text() == "Aceptar");
    CHECK(panel.cancelButton().text() == "Cancelar");
    CHECK(panel.invertedButton().text() == "Invertido");
    CHECK(panel.invertedButton().getTitle() == u("Invertido: el mando al m\xC3\xA1ximo da el valor \xC2\xAB"
                                                 "de\xC2\xBB"));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l qps-ploc: Mapping sale entre marcas en nombres y botones", "[ws310][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    MappingRig r;
    auto& v = r.view;
    std::vector<juce::String> titles, descriptions, texts;
    collect(v, titles, descriptions, texts);
    CHECK(titles.size() > 30);
    for (const auto& t : titles)
        CHECK(wrapped(t));
    for (const auto& t : texts)
        if (hasLetters(t))
            CHECK(wrapped(t));
    CHECK(wrapped(v.countText()));
    CHECK(wrapped(v.sourceSelect().text()));
    CHECK(wrapped(v.channelSelect().text()));
    v.setFilterText("zzzz");
    CHECK(wrapped(v.emptyText()));
    v.setFilterText({});
    r.engine->setShowMode(true);
    v.refresh();
    CHECK(wrapped(v.lockText()));
    r.engine->setShowMode(false);
    v.refresh();
    v.openAdd();
    auto* p = v.addPanel();
    REQUIRE(p != nullptr);
    CHECK(wrapped(p->title()));
    for (int i = 0; i < p->entryCount(); ++i)
    {
        CHECK(wrapped(p->entryButton(i)->text()));
        CHECK(wrapped(p->entryButton(i)->getTitle()));
    }
    p->chooseAction(MapAction::Mute);
    CHECK(wrapped(p->title()));
    p->chooseChannel(r.engine->state().channels[0].id);
    CHECK(wrapped(p->title()));
    CHECK(wrapped(p->learnButton().text()));
    p->setNumber(300);
    CHECK(wrapped(p->problem()));
    CHECK(wrapped(p->kindButton(MidiSourceKind::Note).text()));

    MappingRangePanel panel;
    MappingRow row;
    panel.open(row);
    CHECK(wrapped(panel.getTitle()));
    CHECK(wrapped(panel.summary()));
    CHECK(wrapped(panel.acceptButton().text()));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l en: Mapping no deja botones en espanol", "[ws310][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    MappingRig r;
    auto& v = r.view;
    // WS-308: una sola comprobación exacta por caso (el plural del recuento); el resto lee el valor del catálogo.
    CHECK(v.sourceSelect().text() == juce::String::fromUTF8(i18n::tr("app.mapping.source.selectAll").c_str()));
    CHECK(v.channelSelect().text() == juce::String::fromUTF8(i18n::tr("app.mapping.channel.selectAll").c_str()));
    CHECK(v.countText() == "3 mappings");
    std::vector<juce::String> titles, descriptions, texts;
    collect(v, titles, descriptions, texts);
    const auto spanish = u("\xC3\xA1\xC3\xA9\xC3\xAD\xC3\xB3\xC3\xBA\xC3\xB1\xC2\xBF\xC2\xA1");
    for (const auto& t : texts)
    {
        INFO(t);
        CHECK_FALSE(t.containsAnyOf(spanish));
    }
    v.openAdd();
    auto* p = v.addPanel();
    REQUIRE(p != nullptr);
    CHECK(p->title() == juce::String::fromUTF8(i18n::tr("app.mapping.add.step.action").c_str()));
    for (int i = 0; i < p->entryCount(); ++i)
        CHECK_FALSE(p->entryButton(i)->text().containsAnyOf(spanish));
}

TEST_CASE_METHOD(JuceFixture, "ws310 l es: avisos del borrado y de la lista vacia de Cues", "[ws310][widget]")
{
    const LanguageGuard guard;
    CuesRig r;
    auto& v = r.view;
    // Un toque corto en «Borrar» enseña la pista de mantener pulsado.
    v.deleteButton().pressAt(1000);
    v.deleteButton().releaseAt(1100);
    CHECK(r.status == u("Mant\xC3\xA9n pulsado 1 s para borrar el cue"));
    // Sin cues no hay selección: las acciones lo dicen.
    while (!r.engine->state().snapshots.empty())
        REQUIRE(r.engine->deleteSnapshot(r.engine->state().snapshots.back().id) == CommandResult::Ok);
    v.refresh();
    r.status = {};
    v.recallSelected();
    CHECK(r.status == u("No hay ning\xC3\xBAn cue seleccionado"));
    CHECK(v.diffHeading().isEmpty());
}
