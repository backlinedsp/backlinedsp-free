// WS-301 (j): nombres accesibles y textos de los widgets de la Cadena (barra, tira de slots, pestañas, columna «Salida
// y envíos» y panel «Recibe de»), en `es` (iguales que antes) y en `qps-ploc` (entre ⟦ ⟧). Widgets JUCE sin ventana:
// nada en el escritorio, ninguna entrada simulada, ningún dispositivo. Cada test fija el idioma y lo devuelve a `es`.
// Nombres de TEST_CASE sólo ASCII.
#include "ChainTestSupport.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/ChainView.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace chain_test;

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

bool wrapped(const juce::String& text)
{
    return text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")) &&
           text.endsWith(juce::String::fromUTF8("\xE2\x9F\xA7"));
}

juce::String u(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

/// Todos los hijos directos con un nombre accesible.
std::vector<juce::String> childTitles(juce::Component& parent)
{
    std::vector<juce::String> titles;
    for (auto* child : parent.getChildren())
        if (child->getTitle().isNotEmpty())
            titles.push_back(child->getTitle());
    return titles;
}

bool contains(const std::vector<juce::String>& titles, const juce::String& wanted)
{
    return std::find(titles.begin(), titles.end(), wanted) != titles.end();
}

/// La vista Cadena sola, conectada a un motor simulado.
struct Screen
{
    explicit Screen(MockEngine& e, ChannelId channel) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 720);
        view.setChannel(channel);
    }
    MockEngine& engine;
    ChainView view;
};

SlotView slotView(bool bypass, bool active)
{
    SlotView v;
    v.id = pl(1);
    v.label = "EQ voz";
    v.format = "VST3";
    v.bypass = bypass;
    v.active = active;
    v.latencyMs = 1.3f;
    return v;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws301 j es no cambia: nombres accesibles de la Cadena", "[ws301][widget]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));

    // Tira de slots: título, descripción en cada combinación y menú
    {
        SlotComponent slot;
        slot.setView(slotView(false, true), 0, 2);
        CHECK(slot.getTitle() == "Slot 1: EQ voz");
        CHECK(slot.getDescription() == "1,3 ms");
        const auto titles = childTitles(slot);
        CHECK(contains(titles, "Bypass de EQ voz"));
        CHECK(contains(titles, u("M\xC3\xA1s acciones")));
        slot.setView(slotView(true, true), 1, 2);
        CHECK(slot.getTitle() == "Slot 2: EQ voz");
        CHECK(slot.getDescription() == "Bypass activo. 1,3 ms");
        slot.setView(slotView(true, false), 1, 2);
        CHECK(slot.getDescription() == u("Bypass activo. Fuera del l\xC3\xADmite de la edici\xC3\xB3n. 1,3 ms"));
        slot.setView(slotView(false, false), 1, 2);
        CHECK(slot.getDescription() == u("Fuera del l\xC3\xADmite de la edici\xC3\xB3n. 1,3 ms"));

        ChainStrip strip;
        CHECK(strip.getTitle() == "Cadena de plugins");
        const auto stripTitles = childTitles(strip);
        CHECK(contains(stripTitles, u("A\xC3\xB1"
                                      "adir plugin")));

        std::vector<juce::String> open;
        for (const auto& e : slotMenuEntries(false, false, true))
            if (!e.separator)
                open.push_back(e.text);
        const std::vector<juce::String> expected{
            "Abrir",          "Bypass",          "Mover arriba", "Mover abajo",
            "Mover al canal", "Copiar al canal", "Reemplazar",   u("Key desde\xE2\x80\xA6"),
            "Quitar"};
        CHECK(open == expected);
        std::vector<juce::String> locked;
        for (const auto& e : slotMenuEntries(true, true, false))
            if (!e.separator)
                locked.push_back(e.text);
        CHECK(locked.front() == "Abrir");
        CHECK(locked[1] == "Quitar bypass");
        CHECK(locked[2] == "Mover arriba  (bloqueado)");
        CHECK(locked.back() == "Quitar  (bloqueado)");
    }

    // Pestañas: cada estado va encima del anterior
    {
        PanelTab tab;
        tab.label = "EQ voz";
        StripButton button;
        button.setTab(tab, "EQ voz");
        CHECK(button.getTitle() == "EQ voz");
        tab.current = true;
        button.setTab(tab, "EQ voz");
        CHECK(button.getTitle() == "EQ voz, activo");
        tab.bypass = true;
        tab.floating = true;
        tab.missing = true;
        button.setTab(tab, "EQ voz");
        CHECK(button.getTitle() == "EQ voz, activo, en bypass, con ventana flotante abierta, no instalado");

        PanelChannelChoice choice;
        choice.number = 3;
        button.setChannel(choice, false);
        CHECK(button.getTitle() == "Canal 3");
        choice.name = "Bajo";
        button.setChannel(choice, false);
        CHECK(button.getTitle() == "Canal 3: Bajo");
        choice.empty = true;
        choice.current = true;
        button.setChannel(choice, false);
        CHECK(button.getTitle() == "Canal 3: Bajo (sin plugins), actual");

        ChainTabsBar bar;
        CHECK(bar.getTitle() == "Cadena del canal");
    }

    // Vista, columna «Salida y envíos» y fila de un envío
    {
        auto engine = makeEngine();
        REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
        Screen s(*engine, ch(2));
        CHECK(s.view.getTitle() == "Cadena");
        CHECK(s.view.previousButton().getTitle() == "Canal anterior");
        CHECK(s.view.nextButton().getTitle() == "Canal siguiente");
        CHECK(s.view.zoomOutButton().getTitle() == "Reducir zoom");
        CHECK(s.view.zoomInButton().getTitle() == "Aumentar zoom");
        CHECK(s.view.fitButton().getTitle() == "Ajustar la cadena a la pantalla");
        CHECK(s.view.closeButton().getTitle() == "Volver al Rack");
        CHECK(s.view.helpButton().getTitle() == u("Qu\xC3\xA9 es cada nodo: ayuda de la cadena"));
        CHECK(s.view.thumbnailsButton().getTitle() == "Miniaturas de los plugins");
        CHECK(s.view.column().getTitle() == u("Salida y env\xC3\xADos"));
        CHECK(s.view.receives().getTitle() == "Recibe de");
        auto* row = s.view.column().rowFor(ch(3));
        REQUIRE(row != nullptr);
        CHECK(row->getTitle() == u("Env\xC3\xADo a 3 Bus FX"));
        CHECK(row->fader.getTitle() == u("Nivel del env\xC3\xADo a 3 Bus FX"));
        CHECK(row->value.getTitle() == u("Nivel del env\xC3\xADo a 3 Bus FX: escribir el valor"));
        CHECK(row->pre.getTitle() == u("Toma del env\xC3\xADo a 3 Bus FX"));
        CHECK(row->mute.getTitle() == u("Mute del env\xC3\xADo a 3 Bus FX"));
        CHECK(row->open.getTitle() == "Abrir la Cadena de 3 Bus FX");
        CHECK(row->remove.getTitle() == u("Quitar el env\xC3\xADo a 3 Bus FX"));
        CHECK(s.view.column().faderSlider().getTitle() == "Fader del canal");
        CHECK(s.view.column().routeCell().getTitle() == "Va a: salida del canal");
    }
}

TEST_CASE_METHOD(JuceFixture, "ws301 j qps-ploc: nombres accesibles de la Cadena entre marcas", "[ws301][widget][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));

    {
        SlotComponent slot;
        slot.setView(slotView(true, false), 0, 2);
        CHECK(wrapped(slot.getTitle()));
        CHECK(wrapped(slot.getDescription()));
        int translated = 0;
        for (const auto& title : childTitles(slot))
            translated += wrapped(title) ? 1 : 0;
        CHECK(translated == 2); // «Bypass de …» y «Más acciones»
        slot.setView(slotView(false, true), 0, 2);
        CHECK(slot.getDescription().isNotEmpty()); // sin avisos: sólo la latencia, que no es texto

        ChainStrip strip;
        CHECK(wrapped(strip.getTitle()));
        for (const auto& title : childTitles(strip))
            CHECK(wrapped(title));
        for (const auto& e : slotMenuEntries(false, true, true))
            if (!e.separator)
                CHECK(wrapped(e.text));
    }

    {
        PanelTab tab;
        tab.label = "EQ voz";
        tab.current = true;
        tab.bypass = true;
        StripButton button;
        button.setTab(tab, "EQ voz");
        CHECK(wrapped(button.getTitle()));
        CHECK(button.getTitle().containsIgnoreCase("EQ voz"));
        CHECK(button.getTitle() != u("EQ voz, activo, en bypass"));
        PanelChannelChoice choice;
        choice.number = 3;
        choice.name = "Bajo";
        choice.empty = true;
        button.setChannel(choice, false);
        CHECK(wrapped(button.getTitle()));
        ChainTabsBar bar;
        CHECK(wrapped(bar.getTitle()));
    }

    {
        auto engine = makeEngine();
        REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
        Screen s(*engine, ch(2));
        for (auto* c : std::vector<juce::Component*>{&s.view, &s.view.previousButton(), &s.view.nextButton(),
                                                     &s.view.zoomOutButton(), &s.view.zoomInButton(),
                                                     &s.view.fitButton(), &s.view.closeButton(), &s.view.helpButton(),
                                                     &s.view.thumbnailsButton(), &s.view.column(), &s.view.receives()})
        {
            INFO(c->getTitle().toStdString());
            CHECK(wrapped(c->getTitle()));
        }
        auto* row = s.view.column().rowFor(ch(3));
        REQUIRE(row != nullptr);
        for (auto* c :
             std::vector<juce::Component*>{row, &row->fader, &row->value, &row->pre, &row->mute, &row->open,
                                           &row->remove, &s.view.column().faderSlider(), &s.view.column().routeCell()})
        {
            INFO(c->getTitle().toStdString());
            CHECK(wrapped(c->getTitle()));
        }
    }
}
