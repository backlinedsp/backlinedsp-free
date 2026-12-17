// WS-309 (i2): nombres accesibles y rótulos de los widgets de la vista Canales (pestañas, botones de la ficha, filas de
// la lista, selectores), en `es` (iguales que antes), en `qps-ploc` (entre ⟦ ⟧) y en `en` (sólo una muestra: el inglés
// lo revisa el architect). Widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún
// dispositivo. Cada test fija el idioma y lo devuelve a `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;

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

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

bool wrapped(const juce::String& text)
{
    return text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")) &&
           text.endsWith(juce::String::fromUTF8("\xE2\x9F\xA7"));
}

juce::String u(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

/// Los textos y nombres accesibles de la vista, en una lista (sin los datos de la sesión).
std::vector<juce::String> chromeTexts(ChannelsView& view)
{
    std::vector<juce::String> out;
    for (auto* b : {&view.tabButton(ChannelsTab::Channels), &view.tabButton(ChannelsTab::Device),
                    &view.addChannelButton(), &view.addBusButton(), &view.renameButton(), &view.customColourButton(),
                    &view.muteButton(), &view.soloButton(), &view.openChainButton(), &view.moveUpButton(),
                    &view.moveDownButton(), &view.removeButton()})
    {
        out.push_back(b->text());
        out.push_back(b->getTitle());
    }
    out.push_back(view.trimDownButton().getTitle());
    out.push_back(view.trimUpButton().getTitle());
    out.push_back(view.trimResetButton().getTitle());
    out.push_back(view.cardTitle());
    return out;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws309 i2 es no cambia: rotulos y nombres accesibles de la vista Canales",
                 "[ws309][widget]")
{
    auto engine = makeMock();
    ChannelsView view(*engine, nullptr);
    view.setSize(1366, 768);
    const auto& first = engine->state().channels.front();
    REQUIRE_FALSE(first.bus);

    CHECK(view.getTitle() == "Canales");
    CHECK(view.tabButton(ChannelsTab::Channels).text() == "Canales");
    CHECK(view.tabButton(ChannelsTab::Channels).getTitle() == u("Subpestaña Canales"));
    CHECK(view.tabButton(ChannelsTab::Device).text() == "Dispositivo");
    CHECK(view.tabButton(ChannelsTab::Device).getTitle() == u("Subpestaña Dispositivo"));
    CHECK(view.addChannelButton().text() == "+ Canal");
    CHECK(view.addChannelButton().getTitle() == u("Añadir canal"));
    CHECK(view.addBusButton().text() == "+ Bus");
    CHECK(view.addBusButton().getTitle() == u("Añadir bus"));

    CHECK(view.cardTitle() == u("Canal 1 · " + first.name));
    CHECK(view.renameButton().text() == "Renombrar");
    CHECK(view.renameButton().getTitle() == u("Renombrar " + first.name));
    CHECK(view.customColourButton().text() == u("Otro color…"));
    CHECK(view.customColourButton().getTitle() == u("Elegir otro color (#RRGGBB)"));
    CHECK(view.trimDownButton().getTitle() == u("Bajar el fader 0,5 dB"));
    CHECK(view.trimUpButton().getTitle() == u("Subir el fader 0,5 dB"));
    CHECK(view.trimResetButton().getTitle() == u("Fader a ") + view.trimResetButton().text());
    CHECK(view.muteButton().text() == "Mute");
    CHECK(view.muteButton().getTitle() == "Mute del canal");
    CHECK(view.soloButton().text() == "Solo");
    CHECK(view.soloButton().getTitle() == "Solo del canal");
    CHECK(view.openChainButton().text() == u("Editar envíos en la Cadena"));
    CHECK(view.moveUpButton().text() == "Subir");
    CHECK(view.moveDownButton().text() == "Bajar");
    CHECK(view.removeButton().text() == "Quitar canal");
    CHECK(view.inputSelect().getTitle() ==
          u("Entrada del canal, ") + view.inputSelect().text() + u(", abre el menú de entradas"));
    CHECK(view.outputSelect().getTitle() ==
          u("Salida del canal, ") + view.outputSelect().text() + u(", abre el menú de salidas"));

    // La fila de la lista lleva el resumen del patch en su nombre accesible.
    REQUIRE(view.rowView(0) != nullptr);
    const auto rows = channelsRows(engine->state());
    CHECK(view.rowView(0)->getTitle() == u(rows.front().accessible));
    CHECK(view.rowView(0)->getTitle().startsWith(u("Canal 1, " + first.name + ", ")));
}

TEST_CASE_METHOD(JuceFixture, "ws309 i2 qps-ploc: los rotulos de la vista Canales salen entre marcas",
                 "[ws309][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    auto engine = makeMock();
    ChannelsView view(*engine, nullptr);
    view.setSize(1366, 768);
    CHECK(wrapped(view.getTitle()));
    for (const auto& text : chromeTexts(view))
    {
        INFO(text);
        // Los botones de símbolo (por ejemplo el +) no llevan texto traducido; el resto va entre ⟦ ⟧.
        if (text.isNotEmpty())
            CHECK(wrapped(text));
    }
    CHECK(wrapped(view.inputSelect().getTitle()));
    CHECK(wrapped(view.outputSelect().getTitle()));
    REQUIRE(view.rowView(0) != nullptr);
    CHECK(wrapped(view.rowView(0)->getTitle()));
}

TEST_CASE_METHOD(JuceFixture, "ws309 i2 en: una muestra de los rotulos y ningun espanol en el marco", "[ws309][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    auto engine = makeMock();
    ChannelsView view(*engine, nullptr);
    view.setSize(1366, 768);
    CHECK(view.tabButton(ChannelsTab::Channels).text() == "Channels"); // muestra; el resto lo revisa el architect
    for (const auto& text : chromeTexts(view))
    {
        INFO(text);
        for (const char* word :
             {"Canal", "Quitar", "Renombrar", "Subir", "Bajar", "Dispositivo", "Otro color", "Editar"})
            CHECK_FALSE(text.contains(word));
    }
}
