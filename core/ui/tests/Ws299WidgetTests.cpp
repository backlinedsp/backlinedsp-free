// WS-299 (h1): nombres accesibles y textos de la barra superior, la franja de modos, el contador de cortes y la barra
// de menús desde el catálogo. En `es` no cambian; con `qps-ploc` salen entre ⟦ ⟧ (también el contador de cortes, la
// zona que el comparador de capturas no vigila). Sin ventana. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppMenu.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;
namespace i18n = backlinedsp::i18n;

namespace
{
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

struct Ws299Juce
{
    juce::ScopedJuceInitialiser_GUI init;
};

bool pseudo(const juce::String& text)
{
    INFO(text);
    return text.startsWith(juce::String::fromUTF8("\xE2\x9F\xA6")) && text.contains("~");
}

RackState stateWithCues()
{
    RackState s;
    s.showName = "Gira";
    SnapshotView a;
    a.name = "Intro";
    SnapshotView b;
    b.name = "Balada";
    s.snapshots = {a, b};
    s.activeSnapshotIndex = 0;
    return s;
}
} // namespace

TEST_CASE_METHOD(Ws299Juce, "ws299 h1 es: los nombres accesibles de la barra superior no cambian",
                 "[ws299][topbar][widget]")
{
    REQUIRE(i18n::language() == "es");
    RackTopBar bar;
    CHECK(bar.getTitle() == "Barra superior");
    CHECK(bar.prevButton().getTitle() == "Cue anterior");
    CHECK(bar.nextButton().getTitle() == "Cue siguiente");
    CHECK(bar.statusText().contains("CPU 0 %"));
    CHECK(bar.panicButton().getTitle() == juce::String::fromUTF8("Bot\xC3\xB3n de p\xC3\xA1nico, desactivado"));
    bar.setState(stateWithCues());
    CHECK(bar.snapshotBlock().getTitle() == juce::String::fromUTF8("Cue 1 \xC2\xB7 Intro. sig.: Balada. Abrir Cues"));
    // Audio cerrado y sin cortes: el indicador no tiene parte de cortes y su nombre habla de los avisos.
    CHECK(bar.cutsCounter().getTitle() == "Avisos: ninguno. Abrir el panel de avisos y cortes");
    RackTopBar fresh;
    CHECK(fresh.cutsCounter().getTitle() == "0 cortes de audio. Abrir el panel de cortes"); // el del constructor
    CHECK(bar.showSwitch().getTitle() == "Modo SHOW desactivado");
}

TEST_CASE_METHOD(Ws299Juce, "ws299 h1 qps-ploc: la barra superior sale entre marcas", "[ws299][topbar][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    RackTopBar bar;
    CHECK(pseudo(bar.getTitle()));
    CHECK(pseudo(bar.panicButton().getTitle()));
    CHECK(bar.statusText().contains(juce::String::fromUTF8("\xE2\x9F\xA6"))); // «CPU 0 %» pseudotraducido
    bar.setState(stateWithCues());
    CHECK(pseudo(bar.snapshotBlock().getTitle()));
    CHECK(bar.snapshotBlock().content().next.contains(juce::String::fromUTF8("\xE2\x9F\xA6"))); // «sig.: Balada»
    CHECK(pseudo(bar.showSwitch().getTitle()));
    // El contador de cortes de la barra, en la zona de ruido de las capturas: su nombre accesible y su texto.
    CHECK(pseudo(bar.cutsCounter().getTitle()));
    CHECK(pseudo(bar.prevButton().getTitle()));
    CHECK(pseudo(bar.nextButton().getTitle()));
    RackState noCue;
    bar.setState(noCue);
    CHECK(bar.snapshotBlock().content().name.contains(juce::String::fromUTF8("\xE2\x9F\xA6"))); // «Sin cue»
}

TEST_CASE_METHOD(Ws299Juce, "ws299 h1 qps-ploc: la franja de modos y la barra de menus salen entre marcas",
                 "[ws299][topbar][widget]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    RackModeBar bar;
    CHECK(pseudo(bar.getTitle()));
    CHECK(pseudo(bar.settingsButton().getTitle()));
    CHECK(pseudo(bar.libraryButton().getTitle()));
    CHECK(pseudo(bar.paletteButton().getTitle()));
    CHECK(pseudo(bar.helpButton().getTitle()));
    AppMenuModel model;
    const auto names = model.getMenuBarNames();
    REQUIRE(names.size() == 4);
    for (const auto& name : names)
        CHECK(pseudo(name));
}

TEST_CASE_METHOD(Ws299Juce, "ws299 h1 es: la barra de menus y la franja de modos no cambian", "[ws299][topbar][widget]")
{
    REQUIRE(i18n::language() == "es");
    AppMenuModel model;
    const auto names = model.getMenuBarNames();
    REQUIRE(names.size() == 4);
    CHECK(names[0] == "Archivo");
    CHECK(names[1] == "Ver");
    CHECK(names[2] == "Audio");
    CHECK(names[3] == "Ayuda");
    RackModeBar bar;
    CHECK(bar.getTitle() == "Franja de modos");
}
