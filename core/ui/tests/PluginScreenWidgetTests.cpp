// WS-032 (a): pantalla del plugin con widgets JUCE sin ventana, conectada a MockEngine. Cubre la barra, la UI generica
// (sliders, doble toque, texto, teclado, gestos, solo lectura), la navegacion, las ordenes editor.*, SHOW, el hueco del
// editor, la hoja «Parametros» (WS-113), los objetivos tactiles y los flujos Rack -> pantalla y Rack -> reemplazar.
// WS-113: el editor es la vista; las pruebas de la lista generica usan un plugin sin editor (respaldo) y las del editor
// piden `editor = true`. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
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
    /// `editor`: el plugin conserva su editor (se abre solo al entrar, WS-113). Sin él (por defecto) el plugin no tiene
    /// editor y la lista generica es el respaldo, que es lo que estas pruebas recorren.
    explicit Screen(std::uint32_t plugin, Density d = Density::Normal, ThemeMode mode = ThemeMode::Dark,
                    bool editor = false)
        : engine(demoEngine()), view(*engine)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(1280, d == Density::Touch ? 900 : 800);
        if (!editor)
            engine->setHasEditor(PluginId{plugin}, false); // antes del oyente: si no, la pantalla vacia se cierra
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onClose = [this] { ++closed; };
        view.onNavigated = [this](PluginId id) { navigatedTo = id; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.showPlugin(PluginId{plugin});
    }
    /// Copia: pluginDetail() devuelve por valor, un puntero a su interior quedaria colgando.
    std::optional<ParamView> paramOf(const std::string& name) const
    {
        for (const auto& p : engine->pluginDetail(view.plugin()).params)
            if (p.name == name)
                return p;
        return std::nullopt;
    }
    ParamControl* controlOf(const juce::String& displayName)
    {
        for (int i = 0; i < view.paramList().controlCount(); ++i)
            if (fromUtf8(view.paramList().control(i)->row().displayName) == displayName)
                return view.paramList().control(i);
        return nullptr;
    }
    static juce::String fromUtf8(const std::string& s)
    {
        return juce::String::fromUTF8(s.c_str());
    }
    std::unique_ptr<MockEngine> engine;
    PluginScreen view;
    int closed = 0;
    PluginId navigatedTo;
    juce::String status;
};

int callsOf(const MockEngine& e, MockEngine::EditorCall::Kind kind)
{
    int n = 0;
    for (const auto& c : e.editorCalls())
        n += c.kind == kind ? 1 : 0;
    return n;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: muestra el plugin con un control por parametro visible",
                 "[ui][plugin][widget]")
{
    Screen s(3);
    REQUIRE(s.view.state().valid);
    CHECK(s.view.plugin() == PluginId{3});
    CHECK(s.view.paramList().controlCount() == static_cast<int>(s.view.state().params.size()));
    CHECK(s.view.paramList().controlCount() == 9); // 10 parametros menos el oculto
    CHECK(s.view.paramList().control(0)->row().displayName == "Entrada");
    CHECK(s.view.paramList().control(0)->getTitle() == "Entrada");
    CHECK(s.controlOf("Interno") == nullptr);
    CHECK_FALSE(s.view.showsEditorMarker());
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: objetivos tactiles de 44 px en Normal y 56 px en Tactil",
                 "[ui][plugin][widget][touch]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Screen s(3, d, ThemeMode::Dark, true);
        const int target = minTouchTarget(d);
        INFO(densityName(d));
        CHECK(s.view.backButton().getHeight() >= target);
        CHECK(s.view.backButton().getWidth() >= target);
        CHECK(s.view.previousButton().getHeight() >= target);
        CHECK(s.view.previousButton().getWidth() >= target);
        CHECK(s.view.nextButton().getWidth() >= target);
        CHECK(s.view.bypassToggle().getHeight() >= target);
        CHECK(s.view.bypassToggle().getWidth() >= target);
        CHECK(s.view.paramsButton().getHeight() >= target);
        CHECK(s.view.floatButton().getHeight() >= target);
        // WS-209 (c): «+ Plugin» está en la columna de la cadena (la fila ya no lleva «+»)
        CHECK(s.view.chainColumn().addButton().getHeight() >= target);
        CHECK(s.view.chainColumn().addButton().getWidth() >= target);
        for (int i = 0; i < s.view.tabsBar().tabCount(); ++i)
            if (s.view.tabsBar().tab(i)->isVisible()) // WS-139: las que no caben enteras van al chip «+N»
                CHECK(s.view.tabsBar().tab(i)->getHeight() >= target);
        for (int i = 0; i < s.view.tabsBar().channelButtonCount(); ++i)
        {
            if (s.view.tabsBar().channelButton(i)->getBounds().isEmpty())
                continue; // WS-139: fuera de la ventana de botones del selector
            CHECK(s.view.tabsBar().channelButton(i)->getHeight() >= target);
            CHECK(s.view.tabsBar().channelButton(i)->getWidth() >= target);
        }
        for (int i = 0; i < s.view.paramList().controlCount(); ++i)
        {
            const auto* c = s.view.paramList().control(i);
            CHECK(c->getHeight() >= target);
            CHECK(c->sliderBounds().getHeight() >= target);
            CHECK(c->valueBounds().getWidth() >= target);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: tocar el slider fija el valor con un gesto begin y end",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Entrada");
    REQUIRE(control != nullptr);
    const auto slider = control->sliderBounds();
    CHECK(control->valueAtX(slider.getX()) == Approx(0.0f).margin(0.02));
    CHECK(control->valueAtX(slider.getRight()) == Approx(1.0f).margin(0.02));
    CHECK(control->valueAtX(slider.getCentreX()) == Approx(0.5f).margin(0.1));

    control->tapAt(slider.getRight());
    CHECK(s.paramOf("Entrada")->value == Approx(1.0f));
    CHECK(s.paramOf("Entrada")->text == "+24.0 dB");
    CHECK(s.engine->openGestures().empty()); // begin y end ya cerraron
    CHECK_FALSE(control->gestureOpen());
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: arrastrar mantiene el gesto abierto hasta soltar",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Salida");
    REQUIRE(control != nullptr);
    control->beginGesture();
    REQUIRE(s.engine->openGestures().size() == 1);
    CHECK(s.engine->openGestures()[0].param == control->row().param.id);
    control->dragTo(0.2f);
    control->dragTo(0.6f);
    CHECK(s.paramOf("Salida")->value == Approx(0.6f));
    CHECK(control->gestureOpen());
    CHECK(s.paramOf("Salida")->gestureSource == "client");
    control->endGesture();
    CHECK(s.engine->openGestures().empty());
    CHECK(s.paramOf("Salida")->gestureSource.empty());
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: doble toque restablece el valor por defecto",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Entrada");
    REQUIRE(control != nullptr);
    control->tapAt(control->sliderBounds().getRight());
    REQUIRE(s.paramOf("Entrada")->value == Approx(1.0f));
    control->resetToDefault();
    CHECK(s.paramOf("Entrada")->value == Approx(s.paramOf("Entrada")->defaultValue));
    CHECK(s.paramOf("Entrada")->text == "+0.0 dB");
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: el valor en texto se edita y acepta porcentajes",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Entrada");
    REQUIRE(control != nullptr);
    control->beginTextEdit();
    CHECK(control->editingText());
    CHECK(control->commitText("75 %"));
    CHECK(s.paramOf("Entrada")->value == Approx(0.75f));
    CHECK(control->commitText("12,5"));
    CHECK(s.paramOf("Entrada")->value == Approx(0.125f));
    CHECK_FALSE(control->commitText("mucho"));
    CHECK(s.paramOf("Entrada")->value == Approx(0.125f)); // lo no numerico no cambia nada
    CHECK(control->commitText("250"));
    CHECK(s.paramOf("Entrada")->value == Approx(1.0f));
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: un parametro de dos valores conmuta con un toque",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Activo");
    REQUIRE(control != nullptr);
    REQUIRE(s.paramOf("Activo")->value == Approx(1.0f));
    control->tapAt(control->sliderBounds().getX() + 4);
    CHECK(s.paramOf("Activo")->value == Approx(0.0f));
    CHECK(s.paramOf("Activo")->text == "Apagado");
    control->tapAt(control->sliderBounds().getX() + 4);
    CHECK(s.paramOf("Activo")->value == Approx(1.0f));
    auto* mode = s.controlOf("Modo");
    REQUIRE(mode != nullptr);
    mode->tapAt(mode->sliderBounds().getRight());
    CHECK(s.paramOf("Modo")->text == "Limitador");
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: los parametros de solo lectura no se pueden mover",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* meter = s.controlOf(juce::String::fromUTF8("Reducción"));
    REQUIRE(meter != nullptr);
    REQUIRE(meter->row().param.readOnly);
    const float before = s.paramOf("Reducci\xC3\xB3n")->value;
    meter->tapAt(meter->sliderBounds().getRight());
    meter->resetToDefault();
    meter->beginGesture();
    meter->dragTo(0.9f);
    meter->endGesture();
    meter->beginTextEdit();
    CHECK_FALSE(meter->editingText());
    CHECK(s.paramOf("Reducci\xC3\xB3n")->value == Approx(before));
    CHECK(s.engine->openGestures().empty());
    CHECK_FALSE(meter->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: el teclado mueve un paso, Inicio restablece y Intro edita",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* control = s.controlOf("Entrada");
    REQUIRE(control != nullptr);
    const float start = s.paramOf("Entrada")->value;
    CHECK(control->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(s.paramOf("Entrada")->value == Approx(start + 0.01f));
    CHECK(control->keyPressed(juce::KeyPress(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK(s.paramOf("Entrada")->value == Approx(start - 0.09f).margin(0.001));
    CHECK(control->keyPressed(juce::KeyPress(juce::KeyPress::homeKey)));
    CHECK(s.paramOf("Entrada")->value == Approx(0.5f));
    CHECK(control->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(control->editingText());
    CHECK_FALSE(control->keyPressed(juce::KeyPress('x')));
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: cambiar un parametro no rehace los controles",
                 "[ui][plugin][widget][params]")
{
    Screen s(3);
    auto* before = s.view.paramList().control(2);
    auto* control = s.controlOf("Entrada");
    control->tapAt(control->sliderBounds().getRight());
    CHECK(s.view.paramList().control(2) == before);
    CHECK(s.view.paramList().control(0)->row().param.value == Approx(1.0f));
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: un plugin con muchos parametros hace scroll y agrupa",
                 "[ui][plugin][widget][params]")
{
    Screen s(2); // 7 bandas
    const int count = s.view.paramList().controlCount();
    CHECK(count > 20);
    // WS-079: los grupos van plegados (sólo el primero abierto): la lista crece al abrirlos todos
    const int folded = s.view.paramList().getHeight();
    s.view.openAllGroups(true);
    CHECK(s.view.paramList().getHeight() > folded);
    CHECK(s.view.paramList().getHeight() > s.view.bodyBounds().getHeight());
    CHECK(s.view.paramList().getHeight() >= count * controlHeight(Density::Normal));
    s.view.scrollTo(300); // no revienta con una posicion arbitraria
    s.view.scrollTo(0);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: el bypass de la barra llega al motor y vuelve a la barra",
                 "[ui][plugin][widget]")
{
    Screen s(3);
    CHECK_FALSE(s.view.bypassToggle().isActive());
    s.view.toggleBypass();
    CHECK(s.engine->state().channels[1].slots[0].bypass);
    CHECK(s.view.state().bypass);
    CHECK(s.view.bypassToggle().isActive());
    s.view.toggleBypass();
    CHECK_FALSE(s.view.bypassToggle().isActive());
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: flecha derecha e izquierda recorren los slots y cruzan canales",
                 "[ui][plugin][widget][nav]")
{
    Screen s(2); // ultimo del canal 1
    REQUIRE(s.view.state().next.has_value());
    CHECK(s.view.goNext());
    CHECK(s.view.plugin() == PluginId{3});
    CHECK(s.navigatedTo == PluginId{3});
    CHECK(s.view.state().channelNumber == 2);
    CHECK(s.view.goPrevious());
    CHECK(s.view.plugin() == PluginId{2});
    CHECK(s.view.goPrevious());
    CHECK(s.view.plugin() == PluginId{1});
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: en los extremos la flecha no mueve y lo dice",
                 "[ui][plugin][widget][nav]")
{
    Screen first(1);
    CHECK_FALSE(first.view.goPrevious());
    CHECK(first.view.plugin() == PluginId{1});
    CHECK(first.status.isNotEmpty());
    CHECK(first.view.previousButton().getAlpha() < 1.0f);
    CHECK(first.view.nextButton().getAlpha() == 1.0f);

    Screen last(8);
    CHECK_FALSE(last.view.goNext());
    CHECK(last.view.plugin() == PluginId{8});
    CHECK(last.view.nextButton().getAlpha() < 1.0f);
    CHECK(last.closed == 0);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: los botones de flecha navegan igual que las acciones",
                 "[ui][plugin][widget][nav]")
{
    Screen s(3);
    s.view.nextButton().onClick();
    CHECK(s.view.plugin() == PluginId{4});
    s.view.previousButton().onClick();
    s.view.previousButton().onClick();
    CHECK(s.view.plugin() == PluginId{2});
}

TEST_CASE_METHOD(JuceFixture,
                 "PluginScreenUI: al entrar se envia editor.open con el hueco bajo la barra y foco solo desde un gesto",
                 "[ui][plugin][widget][editor]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    REQUIRE(s.view.state().hasEditor);
    REQUIRE(callsOf(*s.engine, MockEngine::EditorCall::Kind::Open) == 1); // WS-113: el editor es la vista
    const auto& call = s.engine->editorCalls().back();
    const auto body = s.view.bodyBounds();
    const auto topLeft = s.view.localPointToGlobal(body.getPosition());
    CHECK(call.placement.x == topLeft.x);
    CHECK(call.placement.y == topLeft.y);
    CHECK(call.placement.width == body.getWidth());
    CHECK(call.placement.height == body.getHeight());
    CHECK(call.placement.y > s.view.getY()); // bajo la barra
    CHECK(call.placement.display >= 0);
    CHECK_FALSE(call.placement.fullscreen);           // en el hueco
    CHECK(call.placement.frame == EditorFrame::None); // sin marco
    CHECK(call.focus.bringToFront);                   // vino de un gesto
    CHECK_FALSE(s.view.editorButton().isVisible());   // «Editor» sólo aparece tras un rechazo del motor

    s.view.openEditor(false); // p. ej. una orden remota o un snapshot
    CHECK_FALSE(s.engine->editorCalls().back().focus.bringToFront);
}

TEST_CASE_METHOD(JuceFixture,
                 "PluginScreenUI: con el editor abierto el cuerpo es el hueco y Parametros abre una hoja que lo oculta",
                 "[ui][plugin][widget][editor]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    CHECK(s.view.showsEditorMarker());
    CHECK(s.view.editorBodyActive());
    CHECK_FALSE(s.view.paramList().isShowing());
    REQUIRE(s.view.paramsButton().isVisible());
    CHECK_FALSE(s.view.paramsButton().isSelected());
    CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);

    s.view.paramsButton().onClick(); // la hoja «Parametros»: editor.hide y la lista sobre el editor
    CHECK(s.view.paramsSheetOpen());
    CHECK(s.view.paramsButton().isSelected());
    CHECK_FALSE(s.view.showsEditorMarker());
    CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(callsOf(*s.engine, MockEngine::EditorCall::Kind::Hide) == 1);
    CHECK(callsOf(*s.engine, MockEngine::EditorCall::Kind::Close) == 0); // nunca editor.close
    CHECK(s.view.showsParamList());

    s.view.paramsButton().onClick(); // al cerrar la hoja vuelve el editor
    CHECK_FALSE(s.view.paramsSheetOpen());
    CHECK(s.view.showsEditorMarker());
    CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    CHECK(callsOf(*s.engine, MockEngine::EditorCall::Kind::Close) == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "PluginScreenUI: sin editor propio la lista generica es la vista y no hay botones de editor",
                 "[ui][plugin][widget][editor]")
{
    Screen s(4);
    CHECK_FALSE(s.view.state().hasEditor);
    CHECK_FALSE(s.view.editorButton().isVisible());
    CHECK_FALSE(s.view.floatButton().isVisible());
    CHECK_FALSE(s.view.paramsButton().isVisible()); // la lista ya es la vista: nada que abrir encima
    CHECK(s.view.showsFallback());
    s.view.openEditor(true);
    CHECK(s.engine->editorCalls().empty());
    CHECK(s.status.isNotEmpty());
    CHECK(s.view.paramList().controlCount() > 0); // la UI generica es la unica
    CHECK(s.view.noEditorChip().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: saltar de slot con el editor abierto lo oculta y abre el siguiente",
                 "[ui][plugin][widget][editor][nav]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true); // el editor se abre solo al entrar
    s.engine->setHasEditor(PluginId{4}, true);
    REQUIRE(s.view.goNext());
    CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
    CHECK(s.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Visible);
    CHECK(s.view.showsEditorMarker());
    // Hacia un plugin sin editor: se oculta el anterior y se queda la UI generica.
    s.engine->setHasEditor(PluginId{5}, false);
    REQUIRE(s.view.goNext());
    CHECK(s.engine->pluginDetail(PluginId{4}).editor == EditorStatus::Hidden);
    CHECK_FALSE(s.view.showsEditorMarker());
    CHECK(s.view.paramList().controlCount() > 0);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: Volver oculta el editor abierto y avisa", "[ui][plugin][widget][editor]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    REQUIRE(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible);
    s.view.backButton().onClick();
    CHECK(s.closed == 1);
    CHECK(s.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);

    Screen plain(3);
    plain.view.close();
    CHECK(plain.closed == 1);
    CHECK(plain.engine->editorCalls().empty()); // sin editor visible no se manda nada
    CHECK(plain.view.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(plain.closed == 2);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: si el plugin se quita la pantalla vuelve al Rack",
                 "[ui][plugin][widget]")
{
    Screen s(3);
    REQUIRE(s.engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    CHECK(s.closed >= 1);
    CHECK_FALSE(s.view.state().valid);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: con el modo SHOW los parametros y el bypass siguen operativos",
                 "[ui][plugin][widget][show]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    REQUIRE(s.engine->setShowMode(true) == CommandResult::Ok);
    CHECK(s.view.state().showMode);
    auto* control = s.controlOf("Entrada");
    control->tapAt(control->sliderBounds().getRight());
    CHECK(s.paramOf("Entrada")->value == Approx(1.0f));
    s.view.toggleBypass();
    CHECK(s.view.state().bypass);
    CHECK(s.view.showsEditorMarker()); // el editor sigue en el hueco con SHOW
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: el tema claro y la densidad tactil recolocan sin perder controles",
                 "[ui][plugin][widget]")
{
    Screen s(3, Density::Touch, ThemeMode::Light);
    CHECK(s.view.paramList().controlCount() == 9);
    CHECK(s.view.paramList().control(0)->getHeight() == controlHeight(Density::Touch));
    s.view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    CHECK(s.view.paramList().control(0)->getHeight() == controlHeight(Density::Normal));
    CHECK(s.view.paramList().controlCount() == 9);
}

// ---- Integracion con RackView
// ------------------------------------------------------------------------------------------------

namespace
{
struct RackRig
{
    explicit RackRig(Density d = Density::Normal) : engine(demoEngine())
    {
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(1280, 800);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: abrir un slot muestra la pantalla y Volver devuelve el Rack",
                 "[ui][plugin][rack]")
{
    RackRig r;
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.rack->runAction("plugin:pl3") == "ok");
    CHECK(r.rack->pluginScreenVisible());
    REQUIRE(r.rack->pluginScreen() != nullptr);
    CHECK(r.rack->pluginScreen()->plugin() == PluginId{3});
    CHECK(r.rack->runAction("plugin:next") == "ok");
    CHECK(r.rack->pluginScreen()->plugin() == PluginId{4});
    CHECK(r.rack->runAction("plugin:close") == "ok");
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.rack->runAction("plugin:next") == "sin pantalla de plugin");
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: un plugin que no existe no abre la pantalla", "[ui][plugin][rack]")
{
    RackRig r;
    CHECK(r.rack->runAction("plugin:pl99") == "plugin inexistente");
    CHECK_FALSE(r.rack->pluginScreenVisible());
}

TEST_CASE_METHOD(JuceFixture,
                 "PluginScreenUI: los parametros de la pantalla llegan al motor desde las acciones del Rack",
                 "[ui][plugin][rack]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    // WS-074: con la biblioteca de preferencias la seccion Clave va primero (Ganancia, Frecuencia, Q, Entrada, Salida):
    // "Entrada" es ahora el cuarto control de la lista, no el primero.
    CHECK(r.rack->runAction("plugin:set:4:1.0") == "ok");
    CHECK(r.engine->pluginDetail(PluginId{3}).params[0].value == Approx(1.0f));
    CHECK(r.rack->runAction("plugin:default:4") == "ok");
    CHECK(r.engine->pluginDetail(PluginId{3}).params[0].value == Approx(0.5f));
    CHECK(r.rack->runAction("plugin:text:4:30") == "ok");
    CHECK(r.engine->pluginDetail(PluginId{3}).params[0].value == Approx(0.3f));
    CHECK(r.rack->runAction("plugin:text:4:nada") == "texto no valido");
    CHECK(r.rack->runAction("plugin:set:99:0.5") == "parametro inexistente");
    CHECK(r.rack->runAction("plugin:bypass") == "ok");
    CHECK(r.engine->state().channels[1].slots[0].bypass);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: abrir otra pantalla del Rack oculta el editor nativo",
                 "[ui][plugin][rack][editor]")
{
    RackRig r;
    REQUIRE(r.rack->runAction("plugin:pl3") == "ok");
    REQUIRE(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Visible); // WS-113: se abre solo al entrar
    r.rack->runAction("view:io");
    CHECK_FALSE(r.rack->pluginScreenVisible());
    CHECK(r.engine->pluginDetail(PluginId{3}).editor == EditorStatus::Hidden);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: Reemplazar abre la biblioteca en modo sustituir y elegir cambia el slot",
                 "[ui][plugin][rack][replace]")
{
    RackRig r;
    const auto labelBefore = r.engine->state().channels[1].slots[0].label;
    CHECK(r.rack->runAction("replace:pl3") == "ok");
    REQUIRE(r.rack->pluginsVisible());
    const auto& pick = r.rack->pluginsView()->pickTarget();
    REQUIRE(pick.has_value());
    CHECK(pick->replace == PluginId{3});
    CHECK(pick->channel == r.engine->state().channels[1].id);
    CHECK(pick->gap == 0);
    r.rack->pluginsView()->selectRow(0);
    r.rack->pluginsView()->chooseSelected();
    CHECK_FALSE(r.rack->pluginsVisible()); // vuelve al Rack
    const auto& slots = r.engine->state().channels[1].slots;
    REQUIRE(slots.size() == 2);
    CHECK(slots[0].id == PluginId{3}); // mismo hueco e identidad
    CHECK(slots[0].label != labelBefore);
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: Reemplazar con el modo SHOW esta bloqueado y no abre la biblioteca",
                 "[ui][plugin][rack][replace][show]")
{
    RackRig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.rack->runAction("replace:pl3");
    CHECK_FALSE(r.rack->pluginsVisible());
    CHECK(r.engine->state().channels[1].slots[0].label == "Gate");
}

TEST_CASE_METHOD(JuceFixture, "PluginScreenUI: copiar a otro canal desde el menu funciona sobre el motor simulado",
                 "[ui][plugin][rack][menu]")
{
    RackRig r;
    const auto before = r.engine->state().channels[2].slots.size();
    r.rack->runAction("copy:pl3:ch3:0");
    CHECK(r.engine->state().channels[2].slots.size() == before + 1);
    CHECK(r.engine->state().channels[1].slots.size() == 2); // la copia no quita el original
}

// ---- WS-032 (b): ventana real del motor
// ------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws032b widget: el hueco y la lista de respaldo siguen el estado real del editor",
                 "[ui][plugin][widget][editor][ws032b]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    CHECK(s.view.showsEditorMarker()); // se abre solo al entrar
    CHECK(s.view.paramsButton().isVisible());
    CHECK_FALSE(s.view.state().editorWindow.fullscreen); // en el hueco
    CHECK(s.view.state().editorWindow.frame == "none");
    // El motor oculta el editor por su cuenta: vuelve la lista de respaldo sin mas ordenes.
    const auto calls = s.engine->editorCalls().size();
    REQUIRE(s.engine->hideEditor(PluginId{3}) == CommandResult::Ok);
    CHECK_FALSE(s.view.showsEditorMarker());
    CHECK(s.engine->editorCalls().size() == calls + 1); // solo la orden hide del propio test
    // Y lo cierra del todo: sigue en la lista, sin error y sin cerrar la pantalla.
    REQUIRE(s.engine->closeEditor(PluginId{3}) == CommandResult::Ok);
    CHECK_FALSE(s.view.showsEditorMarker());
    CHECK(s.view.state().editor == EditorStatus::Closed);
    CHECK(s.closed == 0);
    CHECK(s.view.bannerText().isEmpty());
    CHECK(s.view.paramList().controlCount() > 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws032b widget: navegar con el editor abierto oculta el anterior antes de abrir el siguiente",
                 "[ui][plugin][widget][editor][nav][ws032b]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    s.engine->setHasEditor(PluginId{4}, true);
    const auto before = s.engine->editorCalls().size();
    REQUIRE(s.view.goNext());
    const auto& calls = s.engine->editorCalls();
    REQUIRE(calls.size() == before + 2);
    CHECK(calls[before].kind == MockEngine::EditorCall::Kind::Hide);
    CHECK(calls[before].plugin == PluginId{3});
    CHECK(calls[before + 1].kind == MockEngine::EditorCall::Kind::Open);
    CHECK(calls[before + 1].plugin == PluginId{4});
    // Desde un toque: el permiso de primer plano viaja con la orden de abrir el siguiente.
    CHECK(calls[before + 1].focus.bringToFront);
}

TEST_CASE_METHOD(JuceFixture, "ws032b widget: sin permiso de primer plano ninguna orden de editor lo pide",
                 "[ui][plugin][widget][editor][ws032b]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    s.view.setForegroundRequests(false);
    s.view.openEditor(true); // aunque nazca de un toque
    CHECK_FALSE(s.engine->editorCalls().back().focus.bringToFront);
    s.view.setForegroundRequests(true);
    s.view.openEditor(true);
    CHECK(s.engine->editorCalls().back().focus.bringToFront);
}

TEST_CASE_METHOD(JuceFixture, "ws032b widget: si el motor rechaza el editor la UI generica sigue y un aviso lo cuenta",
                 "[ui][plugin][widget][editor][ws032b]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Screen s(3, d, ThemeMode::Dark, true);
        s.engine->closeEditor(PluginId{3}); // el editor que se abrió al entrar: se parte de «sin ventana»
        REQUIRE(s.view.state().hasEditor);
        CHECK(s.view.bannerText().isEmpty());
        s.engine->setEditorError(PluginId{3}, "No se pudo crear el editor de pl3");
        CHECK(s.view.bannerText().contains("No se pudo crear el editor de pl3"));
        CHECK(s.view.bannerText().contains("interfaz gen"));
        CHECK(s.view.bannerBounds().getHeight() >= minTouchTarget(d)); // legible
        CHECK(s.view.bodyBounds().contains(s.view.bannerBounds()));
        // La UI generica sigue usable por debajo del aviso.
        CHECK(s.view.paramList().controlCount() > 0);
        CHECK_FALSE(s.view.showsEditorMarker());
        CHECK(s.view.editorButton().isVisible()); // «Editor»: reintentar tras el rechazo
        // Con el editor abierto el aviso desaparece (el rechazo ya no aplica).
        s.engine->setEditorError(PluginId{3}, {});
        s.view.editorButton().onClick();
        CHECK(s.view.bannerText().isEmpty());
        CHECK(s.view.bannerBounds().isEmpty());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws032b widget: un plugin sin editor propio no muestra aviso y la orden explica el motivo",
                 "[ui][plugin][widget][editor][ws032b]")
{
    Screen s(4);
    s.engine->setEditorError(PluginId{4}, "El plugin pl4 no tiene editor");
    CHECK_FALSE(s.view.state().hasEditor);
    CHECK(s.view.bannerText().isEmpty()); // el motivo ya esta en la barra y en la orden
    s.view.openEditor(true);
    CHECK(s.status.containsIgnoreCase("no tiene editor propio"));
    CHECK(s.engine->editorCalls().empty());
}

TEST_CASE_METHOD(JuceFixture, "ws032b widget: quitar el plugin con el editor abierto cierra la pantalla sin error",
                 "[ui][plugin][widget][editor][ws032b]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    REQUIRE(s.view.showsEditorMarker());
    s.status.clear();
    REQUIRE(s.engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    CHECK(s.closed >= 1);
    CHECK_FALSE(s.view.state().valid);
    CHECK_FALSE(s.view.showsEditorMarker());
    CHECK(s.status.isEmpty()); // vuelve al Rack, no se queja
}

TEST_CASE_METHOD(JuceFixture, "ws032b widget: reemplazar el plugin con el editor abierto devuelve la UI generica",
                 "[ui][plugin][widget][editor][ws032b]")
{
    Screen s(3, Density::Normal, ThemeMode::Dark, true);
    REQUIRE(s.view.showsEditorMarker());
    s.status.clear();
    const auto ref = s.engine->catalog().front().ref;
    REQUIRE(s.engine->replacePlugin(PluginId{3}, ref) == CommandResult::Ok);
    CHECK_FALSE(s.view.showsEditorMarker()); // el motor cierra el editor antes de sustituir
    CHECK(s.view.state().editor == EditorStatus::Closed);
    CHECK(s.status.isEmpty());
    CHECK(s.view.bannerText().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws032b widget: los botones de la barra con editor siguen siendo tocables",
                 "[ui][plugin][widget][touch][ws032b]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Screen s(3, d, ThemeMode::Dark, true);
        const int target = minTouchTarget(d);
        INFO(densityName(d));
        CHECK(s.view.paramsButton().getHeight() >= target);
        CHECK(s.view.paramsButton().getWidth() >= target);
        CHECK(s.view.floatButton().getHeight() >= target);
        CHECK(s.view.floatButton().getWidth() >= target);
        CHECK(s.view.abButton(AbSlot::A).getHeight() >= target);
        CHECK(s.view.abButton(AbSlot::B).getWidth() >= target);
        // El hueco para la ventana del motor no queda tapado por la barra.
        CHECK(s.view.bodyBounds().getY() >= s.view.headerBounds().getBottom());
    }
}
