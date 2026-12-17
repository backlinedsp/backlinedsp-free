// WS-114 (c): el modo Canales con widgets JUCE sin ventana (nada en el escritorio) sobre MockEngine. Cubre la lista con
// medidores, la ficha (nombre, color con los guardados conservados, trim, mute/solo, entrada y salida, envíos, orden
// atenuado hasta WS-135, quitar con confirmación), «+ Canal» y «+ Bus» con los límites de la edición, la subpestaña
// Dispositivo (la antigua pantalla I/O), el estado SHOW (se ve todo; patch, dispositivo y estructura bloqueados;
// nombre, color, trim, mute y solo operativos), Normal y Táctil sin solapes, y que entrar o salir del modo no manda
// órdenes de editor ni de aprendizaje. Las pulsaciones llaman a los mismos manejadores que un toque; nunca hay entrada
// simulada del sistema. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "IoTestSupport.h"
#include "Ws144PatchMenu.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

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
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768,
                 EditionLimits limits = EditionLimits::unlimited(), MockScenario scenario = MockScenario::Demo)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->showMode(Mode::Channels);
        REQUIRE(rack->channelsVisible());
    }
    ChannelsView& view()
    {
        return *rack->channelsView();
    }
    ChannelId id(std::size_t index) const
    {
        return engine->state().channels.at(index).id;
    }
    const ChannelView& channel(std::size_t index) const
    {
        return engine->state().channels.at(index);
    }
    /// El último motivo que salió en la línea de motivo (WS-253 a: lo que antes era el último aviso flotante).
    std::string lastNotice() const
    {
        const auto items = alertsprobe::rackNotices(*rack).queue().items();
        return items.empty() ? std::string() : items.back().text;
    }
    /// La última confirmación descartada («Canal renombrado…»: ya no se muestra, pero deja rastro para las pruebas).
    std::string lastConfirmed() const
    {
        return alertsprobe::rackNotices(*rack).lastConfirmed();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

bool mojibake(const juce::String& text)
{
    return text.contains(juce::String::fromUTF8("\xC3\x83")) || text.contains(juce::String::fromUTF8("\xC3\x82"));
}

/// Los controles de la ficha que se ven, para comprobar tamaños y solapes (todos hijos de la misma ficha).
std::vector<juce::Component*> cardControls(ChannelsView& v)
{
    std::vector<juce::Component*> out;
    const auto add = [&](juce::Component* c)
    {
        if (c->isVisible())
            out.push_back(c);
    };
    add(&v.renameButton());
    for (int i = 0; i < 12; ++i)
        add(&v.swatch(i));
    add(&v.customSwatch());
    add(&v.customColourButton());
    add(&v.trimDownButton());
    add(&v.trimUpButton());
    add(&v.trimResetButton());
    add(&v.muteButton());
    add(&v.soloButton());
    add(&v.inputSelect());
    add(&v.outputSelect());
    add(&v.openChainButton());
    add(&v.moveUpButton());
    add(&v.moveDownButton());
    add(&v.removeButton());
    return out;
}
} // namespace

// ---- El modo y la lista ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Canales replaces the other views and the strip highlights it",
                 "[ws114][ws114c][widget]")
{
    Rig r;
    auto& view = *r.rack;
    CHECK(view.currentMode() == Mode::Channels);
    CHECK(view.currentView() == RackView::MainView::Channels);
    CHECK(view.modeBar().modeButton(Mode::Channels).isToggled());
    CHECK_FALSE(view.modeBar().modeBlocked(Mode::Channels));
    CHECK_FALSE(view.rackVisible());
    CHECK(view.channelsView()->getY() == view.modeBar().getBottom()); // bajo la franja, sin barra inferior
    CHECK(view.channelsView()->getBottom() == view.getHeight());
    CHECK(view.channelsView()->tab() == ChannelsTab::Channels);

    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK(view.snapshotsVisible());
    CHECK_FALSE(view.channelsVisible());
    view.modeBar().modeButton(Mode::Channels).onClick();
    CHECK(view.channelsVisible());
    CHECK_FALSE(view.snapshotsVisible());
    view.modeBar().modeButton(Mode::Mapping).onClick();
    CHECK(view.mappingVisible());
    CHECK_FALSE(view.channelsVisible());
    CHECK(view.runAction("mode:channels") == "ok");
    CHECK(view.channelsVisible());
    CHECK_FALSE(view.mappingVisible());
    CHECK(view.runAction("view:channels") == "ok");
    CHECK(view.channelsVisible());
    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK(view.rackVisible());
    CHECK_FALSE(view.channelsVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the list has one row per channel and the card follows the selection",
                 "[ws114][ws114c][widget][list]")
{
    Rig r;
    auto& v = r.view();
    REQUIRE(v.rowCount() == static_cast<int>(r.engine->state().channels.size()));
    CHECK(v.rowCount() == 5); // el escenario Demo trae el 5.º canal
    for (int i = 0; i < v.rowCount(); ++i)
    {
        INFO(i);
        CHECK(v.rowView(i)->channelId() == r.id(static_cast<std::size_t>(i)));
        CHECK(v.rowView(i)->row().name == r.channel(static_cast<std::size_t>(i)).name);
        CHECK(v.rowView(i)->row().number == i + 1);
        CHECK_FALSE(mojibake(v.rowView(i)->getTitle()));
    }
    CHECK(v.selected() == r.id(0)); // el primero al entrar
    CHECK(v.rowView(0)->isSelected());
    CHECK_FALSE(v.rowView(1)->isSelected());
    CHECK(v.cardTitle().startsWith("Canal 1"));
    CHECK(v.cardTitle().contains("Voz principal"));

    v.rowView(2)->activate(); // un toque en la fila
    CHECK(v.selected() == r.id(2));
    CHECK(v.rowView(2)->isSelected());
    CHECK_FALSE(v.rowView(0)->isSelected());
    CHECK(v.cardTitle().contains("Bajo DI"));
    CHECK(r.rack->runAction("channels:select:" + juce::String(toString(r.id(1)))) == "ok");
    CHECK(v.selected() == r.id(1));
    CHECK(r.rack->runAction("channels:select:nada") == "canal desconocido");
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the list meters follow the engine on every tick",
                 "[ws114][ws114c][widget][list][meters]")
{
    Rig r;
    auto& v = r.view();
    for (int i = 0; i < v.rowCount(); ++i)
        CHECK(v.rowView(i)->level() <= kMinDb + 1.0f);
    CHECK(r.rack->runAction("channels:tick:30") == "ok");
    bool anyMoved = false;
    for (int i = 0; i < v.rowCount(); ++i)
        anyMoved = anyMoved || v.rowView(i)->level() > kMinDb + 1.0f;
    CHECK(anyMoved);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the row marks mute and solo and the count reflects the Free limit",
                 "[ws114][ws114c][widget][list]")
{
    Rig r(Density::Normal, 1366, 768, kReferenceLimits);
    auto& v = r.view();
    CHECK(v.rowView(3)->row().mute); // Bus FX viene en mute en la sesion de ejemplo
    CHECK_FALSE(v.rowView(0)->row().mute);
    REQUIRE(r.engine->setSolo(r.id(0), true) == CommandResult::Ok);
    CHECK(v.rowView(0)->row().solo);
    CHECK_FALSE(v.rowView(4)->row().active); // el 5.º canal queda fuera del limite de Free
    CHECK(v.rowView(4)->getAlpha() < 1.0f);
}

// ---- Nombre ---------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Renombrar opens an entry, validates and renames",
                 "[ws114][ws114c][widget][name]")
{
    Rig r;
    auto& v = r.view();
    CHECK_FALSE(v.entryOpen());
    v.renameButton().onClick();
    REQUIRE(v.entryOpen());
    CHECK(v.entryPanel().name() == "Voz principal");
    CHECK(v.entryPanel().title().contains("Renombrar"));

    // Un nombre vacío se rechaza con motivo y el panel sigue abierto
    v.entryPanel().setName("   ");
    CHECK_FALSE(v.entryPanel().submit());
    CHECK(v.entryPanel().error().startsWith("Escribe"));
    CHECK(v.entryOpen());
    CHECK(r.channel(0).name == "Voz principal");
    // Demasiado largo
    v.entryPanel().setName(juce::String::repeatedString("x", 41));
    CHECK_FALSE(v.entryPanel().submit());
    CHECK(v.entryPanel().error().contains("40"));
    // Un nombre válido, con acentos, se aplica y cierra
    v.entryPanel().setName(juce::String::fromUTF8("  Coro \xC3\xB1\xC3\xA1  "));
    CHECK(v.entryPanel().submit());
    CHECK_FALSE(v.entryOpen());
    CHECK(r.channel(0).name == "Coro \xC3\xB1\xC3\xA1");
    CHECK(v.rowView(0)->row().name == "Coro \xC3\xB1\xC3\xA1");
    CHECK(v.cardTitle().contains(juce::String::fromUTF8("Coro \xC3\xB1\xC3\xA1")));
    CHECK(r.lastConfirmed().find("renombrado") != std::string::npos); // confirmación: no se muestra (WS-253 a)

    // Cancelar no toca nada
    v.renameButton().onClick();
    v.entryPanel().setName("Otro");
    v.entryPanel().cancel();
    CHECK_FALSE(v.entryOpen());
    CHECK(r.channel(0).name == "Coro \xC3\xB1\xC3\xA1");
    // Por accion
    CHECK(r.rack->runAction("channels:rename:Directo 1") == "ok");
    CHECK(r.channel(0).name == "Directo 1");
    CHECK(r.rack->runAction("channels:rename:") == "sin cambios");
    CHECK(r.rack->runAction("channels:renameopen") == "ok");
    CHECK(r.rack->runAction("channels:entry:Voz principal") == "ok");
    CHECK(r.channel(0).name == "Voz principal");
}

// ---- Color ----------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the saved colour is kept as custom and a palette swatch replaces it",
                 "[ws114][ws114c][widget][colour]")
{
    Rig r;
    auto& v = r.view();
    const auto saved = r.channel(0).colourArgb; // #E0A030: de la sesion, fuera de las paletas
    REQUIRE(saved == 0xFFE0A030u);
    CHECK(v.customSwatch().isVisible());
    CHECK(v.customSwatch().isChosen());
    CHECK(v.customSwatch().colour() == saved);
    for (int i = 0; i < 12; ++i)
        CHECK_FALSE(v.swatch(i).isChosen());
    // Abrir la ficha y cerrarla no cambia el color guardado
    v.rowView(1)->activate();
    v.rowView(0)->activate();
    CHECK(r.channel(0).colourArgb == saved);

    // Elegir la muestra 5 de la paleta del tema
    const auto palette = channelPalette(v.theme().mode());
    v.swatch(4).activate();
    CHECK(r.channel(0).colourArgb == (palette[4] | 0xFF000000u));
    CHECK(v.swatch(4).isChosen());
    CHECK_FALSE(v.customSwatch().isVisible());
    CHECK(v.rowView(0)->row().colourArgb == (palette[4] | 0xFF000000u));
    CHECK(r.lastConfirmed().find("Color") != std::string::npos); // confirmación: no se muestra (WS-253 a)

    // Otro color: #RRGGBB a mano
    v.customColourButton().onClick();
    REQUIRE(v.entryOpen());
    CHECK(v.entryPanel().name().toStdString() == colourHex(r.channel(0).colourArgb));
    v.entryPanel().setName("no es un color");
    CHECK_FALSE(v.entryPanel().submit());
    CHECK(v.entryPanel().error().contains("#E0A030"));
    v.entryPanel().setName("#102030");
    CHECK(v.entryPanel().submit());
    CHECK(r.channel(0).colourArgb == 0xFF102030u);
    CHECK(v.customSwatch().isChosen());
    CHECK(v.customSwatch().colour() == 0xFF102030u);
    CHECK(r.rack->runAction("channels:colour:2") == "ok");
    CHECK(r.channel(0).colourArgb == (palette[1] | 0xFF000000u));
    CHECK(r.rack->runAction("channels:colour:#E0A030") == "ok");
    CHECK(r.channel(0).colourArgb == 0xFFE0A030u);
    CHECK(r.rack->runAction("channels:colour:13") == "muestra desconocida");
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: switching the theme does not remap a saved colour",
                 "[ws114][ws114c][widget][colour]")
{
    Rig r;
    const auto before = r.channel(0).colourArgb;
    r.rack->setThemeMode(ThemeMode::Light);
    CHECK(r.channel(0).colourArgb == before);
    CHECK(r.rack->channelsView()->customSwatch().colour() == before);
    CHECK(r.rack->channelsView()->customSwatch().isChosen());
    r.rack->setThemeMode(ThemeMode::Dark);
    CHECK(r.channel(0).colourArgb == before);
}

// ---- Trim, mute y solo ----------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: trim steps by half a dB, resets to zero and stops at the ends",
                 "[ws114][ws114c][widget][trim]")
{
    Rig r;
    auto& v = r.view();
    CHECK(r.channel(0).gainDb == 0.0f);
    v.trimUpButton().onClick();
    CHECK(r.channel(0).gainDb == 0.5f);
    v.trimUpButton().onClick();
    v.trimUpButton().onClick();
    CHECK(r.channel(0).gainDb == 1.5f);
    v.trimDownButton().onClick();
    CHECK(r.channel(0).gainDb == 1.0f);
    CHECK(v.trimResetButton().getAlpha() == 1.0f);
    v.trimResetButton().onClick();
    CHECK(r.channel(0).gainDb == 0.0f);
    CHECK(v.trimResetButton().getAlpha() < 1.0f);                // nada que reiniciar
    CHECK(r.lastConfirmed().find("Fader") != std::string::npos); // confirmación: no se muestra (WS-253 a)
    CHECK(r.rack->runAction("channels:trim:-3") == "ok");
    CHECK(r.channel(0).gainDb == -1.5f);
    CHECK(r.rack->runAction("channels:trim:reset") == "ok");
    CHECK(r.channel(0).gainDb == 0.0f);
    // Tope superior
    REQUIRE(r.engine->setTrimDb(r.id(0), 6.0f) == CommandResult::Ok);
    CHECK(v.trimUpButton().getAlpha() < 1.0f);
    v.trimUpButton().onClick();
    CHECK(r.channel(0).gainDb == 6.0f);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: mute and solo toggle the selected channel",
                 "[ws114][ws114c][widget][mute]")
{
    Rig r;
    auto& v = r.view();
    CHECK_FALSE(v.muteButton().isSelected());
    v.muteButton().onClick();
    CHECK(r.channel(0).mute);
    CHECK(v.muteButton().isSelected());
    CHECK(v.rowView(0)->row().mute);
    v.soloButton().onClick();
    CHECK(r.channel(0).solo);
    CHECK(v.soloButton().isSelected());
    v.muteButton().onClick();
    v.soloButton().onClick();
    CHECK_FALSE(r.channel(0).mute);
    CHECK_FALSE(r.channel(0).solo);
    CHECK(r.rack->runAction("channels:mute") == "ok");
    CHECK(r.channel(0).mute);
    CHECK(r.rack->runAction("channels:solo") == "ok");
    CHECK(r.channel(0).solo);
}

// ---- Patch ----------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: input and output selectors mirror the device and set the patch by menu",
                 "[ws114][ws114c][widget][patch][ws144]")
{
    Rig r;
    auto& v = r.view();
    const auto ports = static_cast<int>(r.engine->state().io.inputNames.size());
    REQUIRE(ports >= 4);
    // «Sin entrada», un mono por canal físico y los pares 1-2, 3-4...
    CHECK(static_cast<int>(v.inputOptions().size()) == 1 + ports + ports / 2);
    CHECK(static_cast<int>(v.outputOptions().size()) ==
          1 + static_cast<int>(r.engine->state().io.outputNames.size()) +
              static_cast<int>(r.engine->state().io.outputNames.size()) / 2);
    CHECK(v.inputSelect().text() == "Ent 1"); // el canal 1 recibe la entrada 1
    CHECK(v.outputSelect().text() == "Sal 1");
    CHECK(v.inputSelect().getTitle().contains("Entrada del canal"));

    const auto lines = ws144::readMenu(v, true);
    REQUIRE(lines.size() == v.inputOptions().size());
    int ticked = 0;
    for (const auto& line : lines)
        if (line.ticked)
        {
            ++ticked;
            CHECK(line.text.startsWith("Ent 1"));
        }
    CHECK(ticked == 1);
    // La entrada 2 la usa el canal 2: el menú lo dice con su nombre
    bool saidInUse = false;
    for (const auto& line : lines)
        if (line.text.startsWith("Ent 2") && line.text.contains(r.channel(1).name))
            saidInUse = true;
    CHECK(saidInUse);

    // Elegir sustituye el patch: la entrada 3 y el canal 1 deja la 1
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    CHECK(portsText(r.channel(0).in) == "3");
    CHECK(v.inputSelect().text() == "Ent 3");
    CHECK(v.rowView(0)->row().patchText.find("Ent 3") != std::string::npos);
    // Un par estéreo
    CHECK(ws144::pickFromMenu(v, true, "Ent 3-4").startsWith("Ent 3-4"));
    CHECK(portsText(r.channel(0).in) == "3-4");
    CHECK(v.inputSelect().text() == "Ent 3-4");
    (void)ws144::pickFromMenu(v, false, "Sal 1-2");
    // WS-166 (b): pasar de «Sal 1» a «Sal 1-2» une dos grupos de salidas y cambia su latencia: el aviso previo se abre
    // y «Cambiar» manda la orden (antes la mandaba la propia elección).
    REQUIRE(v.confirmOpen());
    CHECK(portsText(r.channel(0).out) == "1");
    v.confirmPanel().onChoose("route-latency-apply");
    CHECK(portsText(r.channel(0).out) == "1-2");
    CHECK(v.outputSelect().text() == "Sal 1-2");
    // Elegir lo que ya está no cambia nada
    CHECK(ws144::pickFromMenu(v, false, "Sal 1-2").startsWith("Sal 1-2"));
    CHECK(portsText(r.channel(0).out) == "1-2");
    // Sin entrada
    CHECK(ws144::pickFromMenu(v, true, "Sin entrada") == "Sin entrada");
    CHECK(r.channel(0).in.empty());
    CHECK(v.inputSelect().text() == "Sin entrada");
    // Cancelar el menú no toca el patch
    v.outputSelect().menuRunner = [](juce::PopupMenu, std::function<void(int)> done) { done(0); };
    v.outputSelect().onClick();
    v.outputSelect().menuRunner = nullptr;
    CHECK(portsText(r.channel(0).out) == "1-2");
    // Las acciones de captura siguen alternando un canal físico
    CHECK(r.rack->runAction("channels:in:4") == "ok");
    CHECK(portsText(r.channel(0).in) == "4");
    CHECK(r.rack->runAction("channels:out:1") == "ok");
    CHECK(portsText(r.channel(0).out) == "2");
}

TEST_CASE_METHOD(JuceFixture, "ws144 widget: a 32 in 32 out device offers 32 mono and 16 stereo options per side",
                 "[ws114][ws114c][widget][patch][ws144]")
{
    Rig r;
    auto& v = r.view();
    AudioDeviceDescription d;
    d.backend = "Simulado";
    d.inputDevice = d.outputDevice = "Interfaz simulada de 32 canales";
    for (int i = 1; i <= 32; ++i)
    {
        d.inputNames.push_back("Input " + std::to_string(i));
        d.outputNames.push_back("Output " + std::to_string(i));
    }
    d.sampleRates = {48000.0};
    d.bufferSizes = {64};
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 64;
    REQUIRE(r.engine->selectAudioDevices(d) == CommandResult::Ok);
    v.refresh();
    REQUIRE(v.inputOptions().size() == 1 + 32 + 16);
    REQUIRE(v.outputOptions().size() == 1 + 32 + 16);
    const auto lines = ws144::readMenu(v, true);
    CHECK(lines.size() == 49);
    // Elegir una entrada alta y un par alto
    CHECK(ws144::pickFromMenu(v, true, "Ent 17").startsWith("Ent 17"));
    CHECK(portsText(r.channel(0).in) == "17");
    CHECK(ws144::pickFromMenu(v, false, "Sal 31-32").startsWith("Sal 31-32"));
    CHECK(portsText(r.channel(0).out) == "31-32");
    CHECK(v.outputSelect().text() == "Sal 31-32");
    // El menú dibujado fuera de pantalla cabe en 768 px repartiéndose en columnas
    auto preview = v.patchMenuPreview(true, 700);
    REQUIRE(preview != nullptr);
    CHECK(preview->getHeight() <= 700);
    CHECK(preview->columns() >= 3);
    // Cada fila del menú es un objetivo táctil
    const auto target = minTouchTarget(Density::Normal);
    CHECK(preview->getHeight() >= target * 10);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: a bus has outputs but no physical inputs and says why",
                 "[ws114][ws114c][widget][patch][bus]")
{
    Rig r;
    auto& v = r.view();
    REQUIRE(r.engine->addBus("Bus FX 2", 2) == CommandResult::Ok);
    v.refresh();
    const auto busId = r.engine->state().channels.back().id;
    v.selectChannel(busId);
    CHECK(v.cardTitle().startsWith("Bus "));
    CHECK_FALSE(v.inputSelect().isVisible());
    CHECK(v.inputOptions().empty());
    CHECK(v.outputSelect().isVisible());
    CHECK(v.outputSelect().text() == "Sal 1-2"); // un bus nuevo sale por 1 y 2
    CHECK(v.rowView(v.rowCount() - 1)->row().bus);
    CHECK(v.rowView(v.rowCount() - 1)->row().patchText.find("Bus") == 0);
}

// ---- Añadir y quitar ------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: + Canal and + Bus add, select the new one and respect the limit",
                 "[ws114][ws114c][widget][add]")
{
    Rig r(Density::Normal, 1366, 768, EditionLimits::unlimited(), MockScenario::FixtureOnly);
    auto& v = r.view();
    CHECK(v.rowCount() == 4);
    v.addChannelButton().onClick();
    CHECK(v.rowCount() == 5);
    CHECK(v.selected() == r.engine->state().channels.back().id); // el nuevo queda seleccionado
    CHECK(r.engine->state().channels.back().name == "Canal 5");
    CHECK(r.lastConfirmed().find(juce::String::fromUTF8("añadido").toStdString()) !=
          std::string::npos); // confirmación: no se muestra (WS-253 a)
    v.addBusButton().onClick();
    CHECK(v.rowCount() == 6);
    CHECK(r.engine->state().channels.back().bus);
    CHECK(v.selected() == r.engine->state().channels.back().id);
    CHECK(r.rack->runAction("channels:add") == "ok");
    CHECK(v.rowCount() == 7);
    CHECK(r.rack->runAction("channels:addbus") == "ok");
    CHECK(v.rowCount() == 8);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Free stops at four channels and explains it",
                 "[ws114][ws114c][widget][add][limit]")
{
    Rig r(Density::Normal, 1366, 768, kReferenceLimits, MockScenario::FixtureOnly);
    auto& v = r.view();
    REQUIRE(v.rowCount() == 4);
    CHECK_FALSE(v.addPlan(false).allowed());
    CHECK(v.addChannelButton().getAlpha() < 1.0f);
    CHECK(v.addBusButton().getAlpha() < 1.0f);
    v.addChannelButton().onClick();
    CHECK(v.rowCount() == 4);
    CHECK(r.lastNotice().find("Free") != std::string::npos);
    CHECK(r.lastNotice().find("4 canales") != std::string::npos);
    v.addBusButton().onClick();
    CHECK(v.rowCount() == 4);
    CHECK(r.rack->runAction("channels:add") == "ok");
    CHECK(v.rowCount() == 4);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Quitar asks first, keeps on Mantener and removes on Quitar",
                 "[ws114][ws114c][widget][remove]")
{
    Rig r(Density::Normal, 1366, 768, EditionLimits::unlimited(), MockScenario::FixtureOnly);
    auto& v = r.view();
    // WS-197: el canal 1 ya no es fijo: lleva plugins, asi que pide confirmacion; Mantener lo deja
    CHECK(v.removeButton().getAlpha() == 1.0f);
    v.removeButton().onClick();
    REQUIRE(v.confirmOpen());
    CHECK_FALSE(v.confirmRemove(false));
    CHECK_FALSE(v.confirmOpen());
    CHECK(v.rowCount() == 4);

    REQUIRE(r.engine->addChannel("Extra") == CommandResult::Ok);
    v.refresh();
    const auto extra = r.engine->state().channels.back().id;
    v.selectChannel(extra);
    CHECK(v.removeButton().getAlpha() == 1.0f);
    v.removeButton().onClick();
    REQUIRE(v.confirmOpen());
    CHECK(v.confirmPanel().title().contains("Extra"));
    // Mantener
    CHECK_FALSE(v.confirmRemove(false));
    CHECK_FALSE(v.confirmOpen());
    CHECK(v.rowCount() == 5);
    // Quitar
    v.removeButton().onClick();
    REQUIRE(v.confirmOpen());
    CHECK(v.confirmRemove(true));
    CHECK_FALSE(v.confirmOpen());
    CHECK(v.rowCount() == 4);
    CHECK(v.selected() == r.id(3));                                    // la selección pasa al vecino
    CHECK(r.lastConfirmed().find("quitado") != std::string::npos);     // confirmación: no se muestra (WS-253 a)
    CHECK(r.rack->runAction("channels:confirm:yes") == "sin cambios"); // ya no hay nada que confirmar
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: removing a bus with sends tells what goes with it",
                 "[ws114][ws114c][widget][remove]")
{
    Rig r(Density::Normal, 1366, 768, EditionLimits::unlimited(), MockScenario::FixtureOnly);
    auto& v = r.view();
    REQUIRE(r.engine->addBus("Bus de prueba", 2) == CommandResult::Ok);
    const auto bus = r.engine->state().channels.back().id;
    REQUIRE(r.engine->addSend(r.id(0), SendTarget::toBus(bus), false) == CommandResult::Ok);
    v.refresh();
    v.selectChannel(bus);
    v.removeButton().onClick();
    REQUIRE(v.confirmOpen());
    CHECK(v.confirmPanel().message().contains("Voz principal"));
    CHECK(r.rack->runAction("channels:confirm:no") == "sin cambios");
    CHECK_FALSE(v.confirmOpen());
}

// ---- Orden ----------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws114c widget: the order controls are dimmed with a reason until the engine has channel.move",
                 "[ws114][ws114c][widget][move]")
{
    Rig r;
    auto& v = r.view();
    r.engine->setSupportsChannelMove(false);
    v.refresh();
    CHECK(v.moveDownButton().getAlpha() < 1.0f);
    CHECK(v.moveUpButton().getAlpha() < 1.0f);
    CHECK(v.movePlan().reason == "Mover canales llegará en una versión posterior");
    const auto order = r.channel(0).id;
    v.moveDownButton().onClick();
    CHECK(r.channel(0).id == order); // no se envia nada
    CHECK(r.lastNotice() == "Mover canales llegará en una versión posterior");

    // Con el soporte activo, mueve y la selecci\xC3\xB3n sigue al canal
    r.engine->setSupportsChannelMove(true);
    v.refresh();
    CHECK(v.moveUpButton().getAlpha() < 1.0f); // el primero no sube
    CHECK(v.moveDownButton().getAlpha() == 1.0f);
    v.moveDownButton().onClick();
    CHECK(r.channel(1).id == order);
    CHECK(v.selected() == order);
    CHECK(v.rowView(1)->isSelected());
    CHECK(v.cardTitle().startsWith("Canal 2"));
    v.moveUpButton().onClick();
    CHECK(r.channel(0).id == order);
    CHECK(r.rack->runAction("channels:move:+1") == "ok");
    CHECK(r.channel(1).id == order);
}

// ---- Editar los envios en la Cadena ---------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the sends are listed and the button opens the Chain of that channel",
                 "[ws114][ws114c][widget][sends]")
{
    Rig r(Density::Normal, 1366, 768, EditionLimits::unlimited(), MockScenario::FixtureOnly);
    auto& v = r.view();
    REQUIRE(r.engine->addBus("Bus FX 2", 2) == CommandResult::Ok);
    const auto bus = r.engine->state().channels.back().id;
    REQUIRE(r.engine->addSend(r.id(1), SendTarget::toBus(bus), true) == CommandResult::Ok);
    v.refresh();
    v.selectChannel(r.id(1));
    REQUIRE_FALSE(r.channel(1).sends.empty());
    v.openChainButton().onClick();
    CHECK(r.rack->chainVisible());
    CHECK(r.rack->currentMode() == Mode::Chain);
    CHECK(r.rack->chainView()->channel() == r.id(1));
}

// ---- Dispositivo (la antigua pantalla I/O) --------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the Dispositivo tab hosts the old I/O screen without its close button",
                 "[ws114][ws114c][widget][device]")
{
    Rig r;
    auto& view = *r.rack;
    auto& v = r.view();
    CHECK(v.deviceView() == nullptr);
    CHECK_FALSE(view.ioVisible());
    v.tabButton(ChannelsTab::Device).onClick();
    REQUIRE(v.deviceView() != nullptr);
    CHECK(v.tab() == ChannelsTab::Device);
    CHECK(v.deviceShown());
    CHECK(view.ioVisible());
    CHECK(view.ioView() == v.deviceView());
    CHECK(view.currentView() == RackView::MainView::Io);
    CHECK(view.currentMode() == Mode::Channels);
    CHECK(view.modeBar().modeButton(Mode::Channels).isToggled());
    CHECK(v.deviceView()->embedded());
    CHECK(v.deviceView()->getBottom() <= v.getHeight());
    CHECK(v.deviceView()->getY() >= v.tabButton(ChannelsTab::Device).getBottom() - 1);
    CHECK(v.tabButton(ChannelsTab::Device).isSelected());
    CHECK_FALSE(v.tabButton(ChannelsTab::Channels).isSelected());

    // Lo que hacia la pantalla I/O sigue funcionando desde aqui: tasa, buffer y patch
    CHECK(view.runAction("io:rate:96000") == "ok");
    CHECK(view.runAction("io:buffer:128") == "ok");
    CHECK(r.engine->state().sampleRate == 96000.0);
    CHECK(r.engine->state().bufferSize == 128);
    CHECK(view.runAction("io:in:1:5") == "ok");
    CHECK(portsText(r.channel(0).in) == "1, 5");
    CHECK(v.deviceView()->patch().inputs().cellAssigned(5, 0));

    // Volver a la lista
    v.tabButton(ChannelsTab::Channels).onClick();
    CHECK(v.tab() == ChannelsTab::Channels);
    CHECK_FALSE(view.ioVisible());
    CHECK(view.channelsVisible());
    CHECK(v.rowView(0)->isVisible());
    CHECK(view.runAction("channels:tab:device") == "ok");
    CHECK(view.ioVisible());
    CHECK(view.runAction("channels:tab:nada") == "subpestaña desconocida");
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: view:io, the output section and the palette land on Canales Dispositivo",
                 "[ws114][ws114c][widget][device][alias]")
{
    Rig r;
    auto& view = *r.rack;
    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK(view.runAction("view:io") == "ok");
    CHECK(view.ioVisible());
    CHECK(view.currentMode() == Mode::Channels);
    CHECK(view.channelsView()->tab() == ChannelsTab::Device);
    view.modeBar().modeButton(Mode::Rack).onClick();
    CHECK_FALSE(view.ioVisible());
    CHECK(view.runAction("output") == "ok"); // un toque en la seccion de salida
    CHECK(view.ioVisible());
    view.modeBar().modeButton(Mode::Rack).onClick();
    // «mode:channels» abre la lista, no Dispositivo
    CHECK(view.runAction("mode:channels") == "ok");
    CHECK(view.channelsView()->tab() == ChannelsTab::Channels);
    CHECK_FALSE(view.ioVisible());
    // Pulsar Canales estando en Canales no cambia la subpestaña
    view.runAction("channels:tab:device");
    view.modeBar().modeButton(Mode::Channels).onClick();
    CHECK(view.channelsView()->tab() == ChannelsTab::Device);
    // Cambiar de modo oculta tambien Dispositivo
    view.modeBar().modeButton(Mode::Cues).onClick();
    CHECK_FALSE(view.ioVisible());
    CHECK_FALSE(view.channelsVisible());
}

// ---- SHOW por contenido ---------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws114c widget: with SHOW everything is visible, structure and patch are locked, name colour trim mute solo work",
    "[ws114][ws114c][widget][show]")
{
    Rig r;
    auto& view = *r.rack;
    auto& v = r.view();
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    CHECK(v.showLocked());
    CHECK_FALSE(v.rights().patch);
    CHECK_FALSE(v.rights().structure);
    CHECK_FALSE(view.modeBar().modeBlocked(Mode::Channels));
    CHECK(view.channelsVisible());
    CHECK(v.rowCount() == 5); // se ve todo

    // Bloqueado: patch, estructura y orden
    const auto inBefore = r.channel(0).in;
    CHECK(ws144::readMenu(v, true).empty()); // con SHOW el menú no se abre
    CHECK(r.channel(0).in == inBefore);
    CHECK(r.lastNotice().find("SHOW") != std::string::npos);
    CHECK(v.inputSelect().getAlpha() < 1.0f);
    CHECK(v.outputSelect().getAlpha() < 1.0f);
    v.setPatch(true, {4});
    CHECK(r.channel(0).in == inBefore);
    v.addChannelButton().onClick();
    CHECK(v.rowCount() == 5);
    v.addBusButton().onClick();
    CHECK(v.rowCount() == 5);
    CHECK(v.addChannelButton().getAlpha() < 1.0f);
    v.selectChannel(r.id(4));
    v.removeButton().onClick();
    CHECK_FALSE(v.confirmOpen());
    CHECK(v.rowCount() == 5);
    CHECK(v.removeButton().getAlpha() < 1.0f);
    CHECK_FALSE(v.movePlan().enabled());
    CHECK(v.movePlan().reason.find("SHOW") != std::string::npos);
    v.moveUpButton().onClick();
    CHECK(r.channel(4).id == v.selected());

    // Operativo
    v.selectChannel(r.id(0));
    v.renameButton().onClick();
    REQUIRE(v.entryOpen());
    v.entryPanel().setName("En directo");
    CHECK(v.entryPanel().submit());
    CHECK(r.channel(0).name == "En directo");
    v.swatch(2).activate();
    CHECK(r.channel(0).colourArgb != 0xFFE0A030u);
    v.trimUpButton().onClick();
    CHECK(r.channel(0).gainDb == 0.5f);
    v.muteButton().onClick();
    v.soloButton().onClick();
    CHECK(r.channel(0).mute);
    CHECK(r.channel(0).solo);
    CHECK(v.muteButton().getAlpha() == 1.0f);
    CHECK(v.renameButton().getAlpha() == 1.0f);

    // Dispositivo tambien se ve, con sus controles atenuados (los pone IoView)
    v.tabButton(ChannelsTab::Device).onClick();
    REQUIRE(v.deviceView() != nullptr);
    CHECK(v.deviceView()->showLocked());
    CHECK(view.runAction("io:rate:96000") == "ok");
    CHECK(r.engine->state().sampleRate == 48000.0); // el motor responde Locked

    // Al apagar SHOW todo vuelve a ser editable
    REQUIRE(r.engine->setShowMode(false) == CommandResult::Ok);
    v.tabButton(ChannelsTab::Channels).onClick();
    CHECK_FALSE(v.showLocked());
    CHECK(v.rights().patch);
    v.addChannelButton().onClick();
    CHECK(v.rowCount() == 6);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: entering and leaving the mode sends no editor or learn command",
                 "[ws114][ws114c][widget][show][invariant4]")
{
    for (const bool show : {false, true})
    {
        Rig r;
        auto& view = *r.rack;
        if (show)
            REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
        const auto opened = r.engine->editorCalls().size();
        for (int round = 0; round < 3; ++round)
            for (const auto mode : {Mode::Chain, Mode::Channels, Mode::Cues, Mode::Channels, Mode::Mapping, Mode::Rack})
                view.modeBar().modeButton(mode).onClick();
        view.runAction("mode:channels");
        view.runAction("channels:tab:device");
        view.runAction("mode:rack");
        CHECK(r.engine->editorCalls().size() == opened);
        CHECK(r.engine->state().showMode == show);
        CHECK_FALSE(r.engine->state().panic.on);
        CHECK_FALSE(r.engine->state().control.learnArmed);
    }
}

// ---- Densidades -----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws114c widget: every control meets the touch target and none overlaps in Normal and Tactil",
                 "[ws114][ws114c][widget][density]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        for (const auto size : {std::pair{1366, 768}, std::pair{1024, 640}})
        {
            Rig r(density, size.first, size.second);
            auto& v = r.view();
            const int minimum = minTouchTarget(density);
            INFO("densidad " << (density == Density::Touch ? "Tactil" : "Normal") << " " << size.first << "x"
                             << size.second);
            for (int i = 0; i < v.rowCount(); ++i)
                CHECK(v.rowView(i)->getHeight() >= minimum);
            CHECK(v.addChannelButton().getHeight() >= minimum);
            CHECK(v.addBusButton().getHeight() >= minimum);
            CHECK(v.tabButton(ChannelsTab::Channels).getHeight() >= minimum);
            CHECK(v.tabButton(ChannelsTab::Device).getHeight() >= minimum);
            auto controls = cardControls(v);
            REQUIRE(controls.size() > 20);
            for (auto* c : controls)
            {
                CHECK(c->getHeight() >= minimum);
                CHECK(c->getWidth() >= minimum);
                CHECK(c->getRight() <= v.cardContentWidth());
            }
            for (std::size_t i = 0; i < controls.size(); ++i)
                for (std::size_t j = i + 1; j < controls.size(); ++j)
                {
                    INFO(i << " contra " << j);
                    CHECK_FALSE(controls[i]->getBounds().intersects(controls[j]->getBounds()));
                }
            // La lista y la ficha no se pisan
            CHECK(v.listAreaRight() <= v.cardAreaLeft());
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: the card scrolls in Tactil and no text comes out double encoded",
                 "[ws114][ws114c][widget][density]")
{
    Rig r(Density::Touch, 1024, 640);
    auto& v = r.view();
    CHECK(v.cardContentHeight() > v.cardViewportHeight()); // en Tactil la ficha no cabe: se desplaza
    v.scrollCardTo(400);
    CHECK(v.cardViewY() >= 0);
    for (auto* c : cardControls(v))
    {
        if (auto* b = dynamic_cast<WsButton*>(c))
        {
            CHECK_FALSE(mojibake(b->text()));
            CHECK_FALSE(mojibake(b->getTitle()));
        }
    }
    CHECK_FALSE(mojibake(v.cardTitle()));
    CHECK_FALSE(mojibake(v.tabButton(ChannelsTab::Channels).text()));
    CHECK(v.openChainButton().text().contains(juce::String::fromUTF8("env\xC3\xADos")));
    CHECK(v.addChannelButton().getTitle() == juce::String::fromUTF8("A\xC3\xB1"
                                                                    "adir canal"));
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: an empty rack shows an invitation instead of a card",
                 "[ws114][ws114c][widget]")
{
    Rig r(Density::Normal, 1366, 768, EditionLimits::unlimited(), MockScenario::FixtureOnly);
    auto& v = r.view();
    // quita los canales a mano: los 4 base no se quitan desde la UI, pero el motor simulado si
    for (int i = 0; i < 4; ++i)
        REQUIRE(r.engine->removeChannel(r.engine->state().channels.front().id) == CommandResult::Ok);
    v.refresh();
    CHECK(v.rowCount() == 0);
    CHECK_FALSE(v.selected().isValid());
    CHECK_FALSE(v.renameButton().isVisible());
    CHECK(cardControls(v).empty());
    v.addChannelButton().onClick();
    CHECK(v.rowCount() == 1);
    CHECK(v.selected() == r.id(0));
    CHECK(v.renameButton().isVisible());
}

// ---- Casos de la pantalla I/O (IoWidgetTests) repetidos a traves de Canales > Dispositivo --------------------------

namespace
{
/// La app con un enumerador falso: lo que IoWidgetTests hacia con IoView suelta, aqui por la subpestana.
struct DeviceRig
{
    explicit DeviceRig(bool show = false)
    {
        std::string error;
        const bool ok =
            MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
        INFO(error);
        REQUIRE(ok);
        state = std::make_shared<io_test::FakeState>();
        scanner = io_test::makeScanner(state);
        RackViewOptions options;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setDeviceScanner(scanner);
        rack->setSize(1280, 800);
        rack->showMode(Mode::Channels);
        if (show)
            REQUIRE(engine->setShowMode(true) == CommandResult::Ok); // antes de abrir: con SHOW no se busca nada
        rack->channelsView()->setTab(ChannelsTab::Device);
        REQUIRE(rack->ioVisible());
    }
    IoView& io()
    {
        return *rack->ioView();
    }
    bool settle(int timeoutMs = 5000)
    {
        return io_test::waitFor(
            [&]
            {
                io().refresh();
                return !io().describePending();
            },
            timeoutMs);
    }
    std::unique_ptr<MockEngine> engine;
    std::shared_ptr<io_test::FakeState> state;
    std::shared_ptr<DeviceScanner> scanner;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Dispositivo lists the types, describes a duplex pair and applies it",
                 "[ws114][ws114c][widget][device][io]")
{
    DeviceRig r;
    REQUIRE(io_test::waitFor([&] { return !r.scanner->scanning(); }));
    r.io().refresh();
    CHECK(r.io().backendCount() == 2);
    CHECK(r.io().browsedBackend() == "ASIO");
    CHECK_FALSE(r.io().separateMode());
    REQUIRE(r.io().deviceRowCount() == 2);
    // WS-222: sin puerta, el hilo del escaner puede contestar entre `describe()` y el `refresh()` de la propia llamada
    // (si el hilo de la prueba pierde la CPU en ese instante) y `describePending()` ya vale false: la aserción dependía
    // de la planificación. Con la puerta cerrada la descripción no puede llegar hasta que la prueba la abra.
    r.state->describeGate = std::make_shared<io_test::Gate>();
    r.io().chooseDevice(0);
    CHECK(r.io().describePending()); // vuelve de inmediato; la descripcion llega despues
    r.state->describeGate->release();
    REQUIRE(r.settle());
    CHECK(r.engine->state().io.deviceName == io_test::kVolt);
    CHECK(r.engine->state().io.inputNames.size() == 2);
    // El patch de la ficha sigue al dispositivo nuevo: ahora hay dos canales fisicos
    r.rack->channelsView()->setTab(ChannelsTab::Channels);
    CHECK(r.rack->channelsView()->inputOptions().size() == 1 + 2 + 1); // «Sin», 2 mono y 1 par
    CHECK(r.rack->channelsView()->outputOptions().size() == 1 + 2 + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Dispositivo with separate inputs and outputs changes each side",
                 "[ws114][ws114c][widget][device][io]")
{
    DeviceRig r;
    REQUIRE(io_test::waitFor([&] { return !r.scanner->scanning(); }));
    r.io().selectBackend("Windows Audio");
    CHECK(r.io().separateMode());
    REQUIRE(r.io().inputRowCount() == 3);
    REQUIRE(r.io().outputRowCount() == 2);
    r.io().chooseInput(1);
    REQUIRE(r.settle());
    CHECK(r.engine->state().io.inputDevice == "Linea");
    CHECK(r.engine->state().io.outputDevice == "Altavoces");
    r.io().chooseOutput(1);
    REQUIRE(r.settle());
    CHECK(r.engine->state().io.inputDevice == "Linea");
    CHECK(r.engine->state().io.outputDevice == "Auriculares");
}

TEST_CASE_METHOD(JuceFixture, "ws114c widget: Dispositivo with SHOW launches no search and applies nothing",
                 "[ws114][ws114c][widget][device][io][show]")
{
    DeviceRig r(true);
    r.io().refresh();
    CHECK(r.io().showLocked());
    r.io().rescan();
    r.io().requestDetail();
    r.io().chooseDevice(0);
    CHECK(r.state->listCalls.load() == 0);
    CHECK(r.state->describeCalls.load() == 0);
    CHECK_FALSE(r.io().describePending());
    CHECK(r.engine->state().io.deviceName == "Dispositivo simulado");
}

// Regresion del trim con el motor real: la respuesta de `channel.set` tarda en volver. Sin la correccion de
// `ChannelsView::stepTrim` (que parte del valor ya pedido), cada toque partia del estado viejo (0 dB) y tres toques
// dejaban 0,5 dB en vez de 1,5 dB: este caso fallaria.
TEST_CASE_METHOD(JuceFixture,
                 "ws114c widget: quick trim taps start from the value already asked while the engine answers late",
                 "[ws114][ws114c][widget][trim][deferred]")
{
    Rig r;
    auto& v = r.view();
    r.engine->setDeferChannelSet(true);
    REQUIRE(r.channel(0).gainDb == 0.0f);
    v.trimUpButton().onClick();
    v.trimUpButton().onClick();
    v.trimUpButton().onClick();
    CHECK(r.channel(0).gainDb == 0.0f); // el motor aun no ha contestado
    r.engine->completeDeferredChannelSets();
    CHECK(r.channel(0).gainDb == 1.5f); // tres pasos de 0,5 dB
    // Con la respuesta ya recibida el siguiente toque parte del valor del motor
    v.trimDownButton().onClick();
    r.engine->completeDeferredChannelSets();
    CHECK(r.channel(0).gainDb == 1.0f);
    r.engine->setDeferChannelSet(false);
}

TEST_CASE_METHOD(JuceFixture, "ws144 widget: a non consecutive patch shows as is and survives opening the menu",
                 "[ws114][ws114c][widget][patch][ws144]")
{
    Rig r;
    auto& v = r.view();
    REQUIRE(r.engine->setPatchInput(r.id(0), 3, true) == CommandResult::Ok);
    v.refresh();
    CHECK(portsText(r.channel(0).in) == "1, 3");
    CHECK(v.inputSelect().text() == "Ent 1, 3");
    std::vector<ws144::MenuLine> lines;
    (void)ws144::pickFromMenu(v, true, "zzz-no-existe", &lines); // sólo mira el menú: ninguna línea coincide
    REQUIRE_FALSE(lines.empty());
    int ticked = 0;
    for (const auto& line : lines)
        if (line.ticked)
        {
            ++ticked;
            CHECK(line.text.startsWith("Ent 1, 3"));
        }
    CHECK(ticked == 1);
    CHECK(portsText(r.channel(0).in) == "1, 3"); // abrir y cancelar no lo pierde
    CHECK(ws144::pickFromMenu(v, true, "Ent 1, 3").startsWith("Ent 1, 3"));
    CHECK(portsText(r.channel(0).in) == "1, 3"); // elegir el vigente tampoco
    CHECK(ws144::pickFromMenu(v, true, "Ent 2").startsWith("Ent 2"));
    CHECK(portsText(r.channel(0).in) == "2"); // otra opción lo sustituye
    // La salida no se tocó
    CHECK(portsText(r.channel(0).out) == "1");
}

// WS-148: la elección del menú es UNA orden con la lista completa; nunca existe la unión de la entrada vieja y la
// nueva.
TEST_CASE_METHOD(JuceFixture, "ws148 widget: choosing an input replaces the list in one step and never shows the union",
                 "[ws114][ws114c][widget][patch][ws148]")
{
    Rig r;
    auto& v = r.view();
    std::vector<std::string> published;
    r.engine->setListener(
        [&](const RackChange&)
        {
            const auto text = portsText(r.channel(0).in);
            if (published.empty() || published.back() != text)
                published.push_back(text);
        });
    REQUIRE(portsText(r.channel(0).in) == "1");
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    CHECK(portsText(r.channel(0).in) == "3");
    CHECK(v.inputSelect().text() == "Ent 3");
    CHECK(published == std::vector<std::string>{"3"}); // de «1» a «3»: ni «1, 3» ni «» por el camino
    r.engine->setListener({});
}

// Dos elecciones seguidas con el motor contestando tarde: gana la última, incluso si vuelve al valor publicado.
TEST_CASE_METHOD(JuceFixture, "ws148 widget: two choices in a row with a late engine end in the last one",
                 "[ws114][ws114c][widget][patch][ws148][deferred]")
{
    Rig r;
    auto& v = r.view();
    r.engine->setDeferPatch(true);
    REQUIRE(portsText(r.channel(0).in) == "1");
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    CHECK(ws144::pickFromMenu(v, true, "Ent 2").startsWith("Ent 2"));
    CHECK(portsText(r.channel(0).in) == "1"); // el motor aun no ha contestado
    r.engine->completeDeferredPatches();
    v.refresh();
    CHECK(portsText(r.channel(0).in) == "2");
    CHECK(v.inputSelect().text() == "Ent 2");
    // Volver al valor que aun esta publicado mientras otra orden esta en vuelo no se descarta
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    CHECK(ws144::pickFromMenu(v, true, "Ent 2").startsWith("Ent 2"));
    r.engine->completeDeferredPatches();
    v.refresh();
    CHECK(portsText(r.channel(0).in) == "2");
    r.engine->setDeferPatch(false);
}

// Rechazo asincrono: el aviso habitual y el desplegable vuelve al valor publicado.
TEST_CASE_METHOD(JuceFixture, "ws148 widget: a late rejection warns and the dropdown returns to the published value",
                 "[ws114][ws114c][widget][patch][ws148][deferred]")
{
    Rig r;
    auto& v = r.view();
    r.engine->setDeferPatch(true);
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    const auto noticesBefore = alertsprobe::rackNotices(*r.rack).queue().items().size(); // tras el aviso de «enviado»
    r.engine->rejectDeferredPatches(CommandResult::Invalid, "no vale");
    CHECK(portsText(r.channel(0).in) == "1"); // nada cambio
    CHECK(v.inputSelect().text() == "Ent 1");
    CHECK(alertsprobe::rackNotices(*r.rack).queue().items().size() == noticesBefore + 1); // un solo aviso
    CHECK(r.lastNotice().find("no vale") != std::string::npos);                           // el motivo del motor
    CHECK(r.lastNotice().find(r.channel(0).name) != std::string::npos);                   // y el canal
    r.engine->setDeferPatch(false);
}

// Rechazo sincrono (puerto fuera del dispositivo): aviso y el desplegable sigue en lo publicado.
TEST_CASE_METHOD(JuceFixture, "ws148 widget: a synchronous rejection warns and keeps the published patch",
                 "[ws114][ws114c][widget][patch][ws148]")
{
    Rig r;
    auto& v = r.view();
    const auto noticesBefore = alertsprobe::rackNotices(*r.rack).queue().items().size();
    v.setPatch(true, {99}); // el dispositivo simulado no tiene la entrada 99
    CHECK(portsText(r.channel(0).in) == "1");
    CHECK(v.inputSelect().text() == "Ent 1");
    CHECK(alertsprobe::rackNotices(*r.rack).queue().items().size() == noticesBefore + 1);
}

// El rechazo tardio de un canal que ya no es el seleccionado: el aviso nombra el canal correcto.
TEST_CASE_METHOD(JuceFixture,
                 "ws148 widget: a late rejection for a channel that is no longer selected names that channel",
                 "[ws114][ws114c][widget][patch][ws148][deferred]")
{
    Rig r;
    auto& v = r.view();
    r.engine->setDeferPatch(true);
    const auto first = r.id(0);
    const auto firstName = r.channel(0).name;
    CHECK(ws144::pickFromMenu(v, true, "Ent 3").startsWith("Ent 3"));
    v.selectChannel(r.id(1)); // el usuario cambia de canal antes de que conteste el motor
    REQUIRE(v.selected() == r.id(1));
    const auto noticesBefore = alertsprobe::rackNotices(*r.rack).queue().items().size();
    r.engine->rejectDeferredPatches(CommandResult::Invalid, "no vale");
    CHECK(v.selected() == r.id(1)); // la seleccion no se mueve
    CHECK(alertsprobe::rackNotices(*r.rack).queue().items().size() == noticesBefore + 1);
    CHECK(r.lastNotice().find(firstName) != std::string::npos);
    CHECK(r.lastNotice().find(r.channel(1).name) == std::string::npos);
    CHECK(portsText(r.engine->state().channels.at(0).in) == "1");
    (void)first;
    r.engine->setDeferPatch(false);
}

// WS-328: los datos de ejemplo del dispositivo simulado siguen el idioma de captura; en español, como siempre.
TEST_CASE("ws328 mock device sample names follow the capture language", "[ws328][i18n]")
{
    {
        MockEngine es(SessionModel{}, EditionLimits::unlimited());
        CHECK(es.state().io.deviceName == "Dispositivo simulado");
        CHECK(es.state().io.inputNames.at(0) == "Entrada 1");
    }
    struct LanguageGuard // vuelve a `es` al salir, también si un CHECK falla
    {
        ~LanguageGuard()
        {
            backlinedsp::i18n::resetForTests();
        }
    } const guard;
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    MockEngine en(SessionModel{}, EditionLimits::unlimited());
    CHECK(en.state().io.deviceName == "Simulated device");
    CHECK(en.state().io.inputNames.at(0) == "Input 1");
    CHECK(en.state().io.outputNames.at(7) == "Output 8");
}
