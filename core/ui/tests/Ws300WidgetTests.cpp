// WS-300 (i1): nombres accesibles de los widgets del Rack y de la vista general (columnas de medidores, fader, bancos,
// vista general, sección de salida y tira de canal), en `es` (iguales que antes) y en `qps-ploc` (entre ⟦ ⟧). Estas
// zonas no las vigila el comparador de capturas. Widgets JUCE sin ventana: nada en el escritorio, ninguna entrada
// simulada, ningún dispositivo. Cada test fija el idioma y lo devuelve a `es`. Nombres de TEST_CASE sólo ASCII.
#include "ChainTestSupport.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/BankBar.h"
#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/Fader.h"
#include "backlinedsp/ui/LevelMeter.h"
#include "backlinedsp/ui/OutputSection.h"
#include "backlinedsp/ui/OverviewView.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;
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

SessionModel session()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 1);
    voz.chain = {PluginId{1}};
    s.channels = {voz};
    s.plugins = {makePlugin(1, "EQ voz")};
    s.nextId.ch = 2;
    s.nextId.pl = 2;
    return s;
}

bool wrapped(const juce::String& text)
{
    return text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")) &&
           text.endsWith(juce::String::fromUTF8("\xE2\x9F\xA7"));
}

/// Todos los hijos directos de la tira con un nombre accesible.
std::vector<juce::String> childTitles(juce::Component& parent)
{
    std::vector<juce::String> titles;
    for (auto* child : parent.getChildren())
        if (child->getTitle().isNotEmpty())
            titles.push_back(child->getTitle());
    return titles;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws300 i1 es no cambia: nombres accesibles de los widgets del Rack", "[ws300][widget]")
{
    LevelMeter level;
    BigMeter big;
    Fader fader;
    BigFader bigFader;
    BankBar bank;
    OverviewView overview;
    OutputSection output;
    CHECK(level.getTitle() == "Medidor de nivel");
    CHECK(big.getTitle() == "Medidor de salida");
    big.setLabel("OUT");
    CHECK(big.getTitle() == "Medidor de salida OUT");
    CHECK(fader.getTitle() == "Fader");
    CHECK(bigFader.getTitle() == "Fader");
    CHECK(bank.getTitle() == "Bancos de canales");
    CHECK(overview.getTitle() == "Vista general de medidores");
    CHECK(output.getTitle() == "Salida");

    MockEngine engine(session(), EditionLimits::unlimited());
    ChannelColumn col(engine);
    col.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    col.setView(engine.state().channels[0], 0, false, {});
    CHECK(col.getTitle() == "Canal 1: Voz");
    const auto titles = childTitles(col);
    for (const char* expected : {"Mute", "Solo", "Bypass del canal", "Medidor de entrada", "Medidor de salida",
                                 "Fader del canal", "Men\xC3\xBA del canal", "Abrir Voz"})
    {
        INFO(expected);
        CHECK(std::find(titles.begin(), titles.end(), juce::String::fromUTF8(expected)) != titles.end());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws300 i1 qps-ploc: nombres accesibles de los widgets del Rack entre marcas",
                 "[ws300][widget][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));

    LevelMeter level;
    BigMeter big;
    Fader fader;
    BigFader bigFader;
    BankBar bank;
    OverviewView overview;
    OutputSection output;
    CHECK(wrapped(level.getTitle()));
    CHECK(wrapped(big.getTitle()));
    big.setLabel("OUT");
    CHECK(wrapped(big.getTitle()));
    CHECK(wrapped(fader.getTitle()));
    CHECK(wrapped(bigFader.getTitle()));
    CHECK(wrapped(bank.getTitle()));
    CHECK(wrapped(overview.getTitle()));
    CHECK(wrapped(output.getTitle()));

    MockEngine engine(session(), EditionLimits::unlimited());
    ChannelColumn col(engine);
    col.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    col.setView(engine.state().channels[0], 0, false, {});
    CHECK(wrapped(col.getTitle()));
    const auto titles = childTitles(col);
    int translated = 0;
    for (const auto& title : titles)
    {
        translated += wrapped(title) ? 1 : 0;
        for (const char* spanish :
             {"Mute", "Solo", "Bypass del canal", "Medidor de entrada", "Medidor de salida", "Fader del canal",
              "Abrir el canal", "Abrir Voz", "Salida del canal", "Env\xC3\xADos del canal",
              "A\xC3\xB1"
              "adir plugin"})
            CHECK(title != juce::String::fromUTF8(spanish)); // ningún nombre queda en español
    }
    CHECK(translated >= 8); // 3 interruptores, 2 medidores, fader, menú, nombre, salida, envíos…
}
