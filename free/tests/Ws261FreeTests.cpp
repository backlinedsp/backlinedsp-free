// WS-261 (parte c de WS-190, ADR-0015 D5): la única mención de la Pro en la Free es una línea bajo Ajustes › Datos y
// sesión › Versiones, con el texto aprobado y sin botón, enlace ni precio. La aporta `free/app` (no
// core/ui). Sin ventanas de escritorio, sobre la fuente simulada. Nombres de TEST_CASE sólo ASCII.

#include "EditionNote.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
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

constexpr const char* kApproved = "Existe BacklineDSP Pro, la edición de pago: añade, entre otras cosas, qué programa "
                                  "del equipo trabajaba cuando hubo "
                                  "un corte.";
} // namespace

TEST_CASE("ws261 free note: the text is exactly the approved sentence, without link, price or call to action",
          "[ws261][free][note]")
{
    const std::string note(backlinedsp::free_app::kProEditionNote);
    CHECK(note == kApproved);
    for (const char* forbidden : {"http", "www", "€", "$", "EUR", "precio", "Comprar", "comprar", "Descubre", "Obtén"})
    {
        INFO(forbidden);
        CHECK(note.find(forbidden) == std::string::npos);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws261 free note: Ajustes shows the Free line right under the versions, in both densities",
                 "[ws261][free][settings]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        std::unique_ptr<MockEngine> engine;
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions options;
        options.density = density;
        options.animate = false;
        options.autoRefresh = false;
        AppShell shell(*engine, options);
        shell.setSize(1366, 1500);
        shell.setTextFocusProbe([] { return false; });
        shell.setVisible(true);
        SettingsInfo info;
        info.dataDir = "C:/datos/ejemplo";
        info.appVersion = "1.0.0-beta.28";
        info.engineVersion = "1.0.0-beta.28";
        info.editionNote = std::string(backlinedsp::free_app::kProEditionNote); // lo que pasa free/app
        shell.setSettingsInfo(info);
        shell.refresh(1000);
        shell.openSettings(SettingsSection::Data);
        shell.refresh(1100);
        const auto texts = shell.settings().contentTexts();
        const auto versions = std::find_if(texts.begin(), texts.end(), [](const juce::String& t)
                                           { return t.startsWith(juce::String::fromUTF8("Aplicación ")); });
        REQUIRE(versions != texts.end());
        REQUIRE(versions + 1 != texts.end());
        CHECK(*(versions + 1) == juce::String::fromUTF8(kApproved));
    }
}

// WS-347: la misma frase sale del catálogo (`AppRootOptions::editionNoteKey`): en español, idéntica a la aprobada; en
// inglés, su propia frase (sin enlace ni precio).
TEST_CASE("ws347 free note: la clave del catalogo da la frase aprobada en espanol y una en ingles",
          "[ws347][free][note]")
{
    struct Reset
    {
        ~Reset()
        {
            backlinedsp::i18n::resetForTests();
        }
    } reset;
    CHECK(backlinedsp::i18n::tr(std::string(backlinedsp::free_app::kProEditionNoteKey)) ==
          std::string(backlinedsp::free_app::kProEditionNote));
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    const auto english = backlinedsp::i18n::tr(std::string(backlinedsp::free_app::kProEditionNoteKey));
    CHECK(english.rfind("BacklineDSP Pro, the paid edition", 0) == 0);
    CHECK(english.find("http") == std::string::npos);
}
