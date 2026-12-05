// WS-074: pin "Clave" en la pantalla de plugin con widgets JUCE sin ventana. Seccion Clave desde el perfil, pines con
// objetivos tactiles, fijar/quitar con tope de 8, restablecer, modo SHOW y persistencia entre pantallas. Nombres
// de TEST_CASE solo ASCII (ctest en Windows).

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDir
{
    TempDir()
    {
        static int counter = 0;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("ws074w-" + std::to_string(stamp) + "-" + std::to_string(counter++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path path;
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

struct Screen
{
    explicit Screen(LibraryPrefs* prefs, std::uint32_t plugin = 3, Density d = Density::Normal)
        : engine(demoEngine()), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, d == Density::Touch ? 900 : 800);
        engine->setHasEditor(PluginId{plugin}, false); // WS-113: la lista genérica es el respaldo sin editor
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setLibraryPrefs(prefs);
        view.showPlugin(PluginId{plugin});
    }
    ParamControl* controlOf(const juce::String& displayName)
    {
        for (int i = 0; i < view.paramList().controlCount(); ++i)
            if (juce::String::fromUTF8(view.paramList().control(i)->row().displayName.c_str()) == displayName)
                return view.paramList().control(i);
        return nullptr;
    }
    std::vector<std::uint32_t> keys() const
    {
        std::vector<std::uint32_t> out;
        for (const auto id : view.state().keyParams)
            out.push_back(id.value);
        return out;
    }
    std::unique_ptr<MockEngine> engine;
    PluginScreen view;
    juce::String status;
};

using Ids = std::vector<std::uint32_t>;
} // namespace

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: sin perfil de biblioteca la pantalla queda como antes",
                 "[ui][plugin][widget][keyparams]")
{
    Screen s(nullptr);
    CHECK_FALSE(s.view.keyPinsAvailable());
    CHECK(s.view.paramList().controlCount() == 9);
    CHECK(s.view.paramList().control(0)->row().displayName == "Entrada");
    CHECK_FALSE(s.view.paramList().control(0)->pinEnabled());
    CHECK(s.view.state().keyParams.empty());
    CHECK_FALSE(s.view.resetKeysButton().isVisible());
    CHECK_FALSE(s.view.toggleKeyParam(ParamId{1003}));
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: la seccion Clave usa la heuristica y va primero",
                 "[ui][plugin][widget][keyparams]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    REQUIRE(s.view.keyPinsAvailable());
    CHECK(s.keys() == Ids{1003, 1002, 1004, 1000, 1001});
    CHECK(s.view.paramList().controlCount() == 9); // sin duplicados
    REQUIRE_FALSE(s.view.state().groups.empty());
    CHECK(s.view.state().groups.front().key);
    CHECK(s.view.paramList().control(0)->row().displayName == "Ganancia");
    CHECK(s.view.paramList().control(0)->row().key);
    CHECK_FALSE(s.view.paramList().control(5)->row().key);
    CHECK(s.view.paramList().control(0)->pinEnabled());
    CHECK_FALSE(s.view.keyParamsCustom());
    CHECK_FALSE(s.view.resetKeysButton().isVisible()); // nada que restablecer
    CHECK_FALSE(s.view.keyStripBounds().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: pin y boton de restablecer miden 44 px en Normal y 56 px en Tactil",
                 "[ui][plugin][widget][keyparams][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        LibraryPrefs prefs;
        Screen s(&prefs, 3, d);
        s.view.toggleKeyParam(ParamId{1005}); // crea perfil: aparece «Restablecer claves»
        const int target = minTouchTarget(d);
        INFO(densityName(d));
        for (int i = 0; i < s.view.paramList().controlCount(); ++i)
        {
            const auto pin = s.view.paramList().control(i)->pinBounds();
            CHECK(pin.getWidth() >= target);
            CHECK(pin.getHeight() >= target);
        }
        REQUIRE(s.view.resetKeysButton().isVisible());
        CHECK(s.view.resetKeysButton().getHeight() >= target);
        CHECK(s.view.resetKeysButton().getWidth() >= target);
    }
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: fijar un parametro lo guarda en el perfil al instante",
                 "[ui][plugin][widget][keyparams]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    auto* attack = s.controlOf("Ataque");
    REQUIRE(attack != nullptr);
    CHECK_FALSE(attack->row().key);
    const auto before = s.engine->pluginDetail(PluginId{3}).params;
    attack->togglePin(); // lo mismo que tocar la estrella
    CHECK(s.keys() == Ids{1003, 1002, 1004, 1000, 1001, 1005});
    CHECK(s.controlOf("Ataque")->row().key);
    REQUIRE(prefs.keyParamsOf({PluginFormatId::Vst3, "demo.Gate"}) != nullptr);
    CHECK(s.view.keyParamsCustom());
    CHECK(s.view.resetKeysButton().isVisible());
    CHECK(s.status.contains("Ataque"));
    // Es preferencia de UI: no manda nada al motor (ningun valor cambia)
    CHECK(s.engine->pluginDetail(PluginId{3}).params == before);

    // Quitarlo
    s.controlOf("Ataque")->togglePin();
    CHECK(s.keys() == Ids{1003, 1002, 1004, 1000, 1001});
    CHECK(s.status.contains("ya no"));
}

TEST_CASE_METHOD(JuceFixture,
                 "KeyPinsUI: el teclado fija con la tecla k y las filas de solo lectura tambien se pueden fijar",
                 "[ui][plugin][widget][keyparams]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    auto* mode = s.controlOf("Modo");
    REQUIRE(mode != nullptr);
    CHECK(mode->keyPressed(juce::KeyPress('k', juce::ModifierKeys(), 'k')));
    CHECK(s.controlOf("Modo")->row().key);
    auto* meter = s.controlOf(juce::String::fromUTF8("Reducci\xC3\xB3n"));
    REQUIRE(meter != nullptr);
    CHECK(meter->row().param.readOnly);
    meter->togglePin();
    CHECK(s.controlOf(juce::String::fromUTF8("Reducci\xC3\xB3n"))->row().key);
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: tope de ocho, sale el mas antiguo", "[ui][plugin][widget][keyparams]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    // 5 por heuristica + Ataque, Modo, Activo = 8
    for (const char* name : {"Ataque", "Modo", "Activo"})
        s.controlOf(name)->togglePin();
    CHECK(s.keys().size() == 8);
    // El noveno (el medidor) expulsa al mas antiguo: Ganancia
    s.controlOf(juce::String::fromUTF8("Reducci\xC3\xB3n"))->togglePin();
    CHECK(s.keys().size() == 8);
    CHECK(s.keys() == Ids{1002, 1004, 1000, 1001, 1005, 1006, 1007, 1009});
    CHECK_FALSE(s.controlOf("Ganancia")->row().key);
    CHECK(s.status.contains(juce::String::fromUTF8("Máximo 8")));
    CHECK(s.status.contains("Ganancia"));
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: restablecer vuelve a la heuristica", "[ui][plugin][widget][keyparams]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    s.controlOf("Ataque")->togglePin();
    s.controlOf("Ganancia")->togglePin();
    REQUIRE(s.view.keyParamsCustom());
    REQUIRE(s.view.resetKeysButton().isVisible());
    s.view.resetKeysButton().onClick();
    CHECK_FALSE(s.view.keyParamsCustom());
    CHECK(s.keys() == Ids{1003, 1002, 1004, 1000, 1001});
    CHECK(prefs.keyParamsOf({PluginFormatId::Vst3, "demo.Gate"}) == nullptr);
    CHECK_FALSE(s.view.resetKeysButton().isVisible());
    CHECK_FALSE(s.view.resetKeyParams());
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: en modo SHOW se puede editar y los parametros siguen operativos",
                 "[ui][plugin][widget][keyparams][show]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    REQUIRE(s.engine->setShowMode(true) == CommandResult::Ok);
    CHECK(s.view.state().showMode);
    CHECK(s.view.toggleKeyParam(ParamId{1005}));
    CHECK(s.keys().back() == 1005);
    auto* control = s.controlOf("Entrada");
    control->tapAt(control->sliderBounds().getRight());
    CHECK(s.engine->pluginDetail(PluginId{3}).params[0].value == 1.0f);
    CHECK(s.view.resetKeyParams());
}

TEST_CASE_METHOD(JuceFixture, "KeyPinsUI: el perfil vale en otra pantalla y otra sesion",
                 "[ui][plugin][widget][keyparams]")
{
    TempDir dir;
    {
        LibraryPrefs prefs(dir.path);
        Screen s(&prefs);
        s.controlOf("Ataque")->togglePin();
        s.controlOf("Entrada")->togglePin();
    }
    LibraryPrefs reopened(dir.path);
    REQUIRE(reopened.load());
    Screen s(&reopened);
    CHECK(s.keys() == Ids{1003, 1002, 1004, 1001, 1005});
    CHECK(s.view.keyParamsCustom());
    // Otro plugin de otro tipo no lo hereda
    Screen other(&reopened, 4);
    CHECK_FALSE(other.view.keyParamsCustom());
}
