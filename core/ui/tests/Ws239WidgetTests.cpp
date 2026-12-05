// WS-239: pantalla de plugin sin el botón de ajuste («Desplazable» / «Al 80 %») y sin avisos que repiten lo que el
// botón ya enseña: «Escuchar sin plugin», A/B y Solo no avisan al acertar; un fallo de la orden sí se sigue avisando.
// Widgets JUCE sin ventana sobre MockEngine (nada en el escritorio, ninguna entrada simulada, ningún dispositivo).
// Nombres de TEST_CASE sólo ASCII; etiqueta [ws239].

#include "AlertsProbe.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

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

/// Pantalla de plugin sobre el plugin 3 (con la lista genérica: sin editor) y el motor que publica `listenBypass`.
struct Screen
{
    Screen(bool refreshOnChange = true) : engine(demoEngine()), view(*engine)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 800);
        engine->setHasEditor(PluginId{3}, false);
        engine->setPluginListenPublished(true);
        if (refreshOnChange)
            engine->setListener([this](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
    }
    std::unique_ptr<MockEngine> engine;
    PluginScreen view;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws239 screen: with an editor that does not fit only Flotante is in the bar",
                 "[ws239][widget][float]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = demoEngine();
        engine->setEditorNaturalSize(PluginId{3}, 1600, 1000);
        PluginScreen view(*engine);
        view.setStyle(Theme(ThemeMode::Dark), d);
        view.setSize(1280, d == Density::Touch ? 900 : 760);
        engine->setListener([&](const RackChange&) { view.refresh(); });
        view.showPlugin(PluginId{3});
        REQUIRE(view.editorFit() == FitState::Scaled); // el editor no cabe a tamaño natural
        CHECK(view.floatButton().isVisible());
        CHECK((view.floatButton().text() == "Flotante" || view.floatButton().text().isEmpty())); // Táctil: sólo icono
        CHECK(view.headerBounds().contains(view.floatButton().getBounds()));
        // ningún otro botón de la fila lleva el rótulo del ajuste
        for (int i = 0; i < view.getNumChildComponents(); ++i)
            if (auto* b = dynamic_cast<WsButton*>(view.getChildComponent(i)))
            {
                CHECK_FALSE(b->text().startsWith("Al "));
                CHECK_FALSE(b->text().containsIgnoreCase("desplazable"));
            }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws239 listen: listening without the plugin marks the button and shows no notice",
                 "[ws239][widget][listen]")
{
    Screen s;
    REQUIRE(s.view.listenPress());
    CHECK(s.view.listening());
    CHECK(s.view.listenButton().held());
    CHECK(s.view.bypassChip().isVisible()); // el estado se enseña en el chip y el botón, no en un aviso
    CHECK(s.view.statusText().isEmpty());
    s.view.listenRelease();
    CHECK_FALSE(s.view.listening());
    CHECK(s.view.statusText().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws239 listen: a refused listen order still shows its error", "[ws239][widget][listen]")
{
    Screen s(false); // sin refresco automático: la pantalla sigue creyendo que el plugin existe
    REQUIRE(s.engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    CHECK_FALSE(s.view.listenPress());
    CHECK_FALSE(s.view.listening());
    CHECK(s.view.statusText().toStdString() == describeResult(CommandResult::NotFound));
    CHECK(s.view.statusText().isNotEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws239 listen: the already-bypassed warning and the A/B copy notice are kept",
                 "[ws239][widget][listen][ab]")
{
    Screen s;
    s.view.toggleBypass();
    CHECK_FALSE(s.view.listenPress());
    CHECK(s.view.statusText().contains("bypass"));
    s.view.toggleBypass();
    REQUIRE(s.view.switchAb(AbSlot::B));
    REQUIRE(s.view.copyAToB());
    CHECK(s.view.statusText() == juce::String::fromUTF8("B es ahora una copia de A"));
}

TEST_CASE_METHOD(JuceFixture, "ws239 ab: switching A and B marks the button and shows no notice", "[ws239][widget][ab]")
{
    Screen s;
    REQUIRE(s.view.switchAb(AbSlot::B));
    CHECK(s.view.abActive() == AbSlot::B);
    CHECK(s.view.abButton(AbSlot::B).isToggled());
    CHECK_FALSE(s.view.abButton(AbSlot::A).isToggled());
    CHECK(s.view.statusText().isEmpty());
    REQUIRE(s.view.switchAb(AbSlot::A));
    CHECK(s.view.abButton(AbSlot::A).isToggled());
    CHECK(s.view.statusText().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws239 solo: the confirmation text is gone and mute keeps its own",
                 "[ws239][logic][solo]")
{
    ChannelOp solo;
    solo.kind = ChannelOp::Kind::SetSolo;
    solo.flag = true;
    CHECK(channelOpDoneText(solo).empty());
    solo.flag = false;
    CHECK(channelOpDoneText(solo).empty());
    ChannelOp mute;
    mute.kind = ChannelOp::Kind::SetMute;
    mute.flag = true;
    CHECK(channelOpDoneText(mute) == "Canal en mute");
    mute.flag = false;
    CHECK(channelOpDoneText(mute) == "Mute quitado");
}

TEST_CASE_METHOD(JuceFixture, "ws239 solo: toggling Solo in Channels shows no notice, and a refused order does",
                 "[ws239][widget][solo]")
{
    auto engine = demoEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    rack.showMode(Mode::Channels);
    REQUIRE(rack.channelsVisible());
    auto& v = *rack.channelsView();
    // WS-253 (a): `count()` = motivos que salen en la línea; `confirmed()` = confirmaciones que ya no se muestran.
    const auto count = [&] { return alertsprobe::rackNotices(rack).count(); };
    const auto confirmed = [&] { return alertsprobe::rackNotices(rack).confirmed(); };
    const auto before = count();
    const auto confirmedBefore = confirmed();
    v.soloButton().onClick();
    CHECK(v.soloButton().isSelected()); // el botón cambia de estado como siempre
    CHECK(count() == before);           // pero ya no avisa
    CHECK(confirmed() == confirmedBefore);
    v.soloButton().onClick();
    CHECK_FALSE(v.soloButton().isSelected());
    CHECK(count() == before);
    CHECK(confirmed() == confirmedBefore);
    v.muteButton().onClick(); // el resto de las confirmaciones se anota, pero tampoco se muestra
    CHECK(count() == before);
    CHECK(confirmed() == confirmedBefore + 1);
    CHECK_FALSE(rack.reasonLine().active());

    // una orden rechazada sí avisa (mismo camino de `runOps`): con SHOW, añadir un canal responde Locked
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    v.refresh();
    v.addChannelButton().onClick();
    CHECK(count() == before + 1);
    CHECK(rack.reasonLine().active()); // sale en la línea de motivo
    CHECK(alertsprobe::rackNotices(rack).queue().items().back().kind == FloatNoticeKind::Error);
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    v.refresh();
}

TEST_CASE_METHOD(JuceFixture, "ws239 solo: a refused Solo order shows its error and leaves the button as it was",
                 "[ws239][widget][solo]")
{
    auto engine = demoEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    rack.showMode(Mode::Channels);
    REQUIRE(rack.channelsVisible());
    auto& v = *rack.channelsView();
    const auto count = [&] { return alertsprobe::rackNotices(rack).queue().items().size(); };
    const auto before = count();
    engine->failNextSolo(CommandResult::Invalid); // gancho de pruebas del mock (WS-239)
    v.soloButton().onClick();
    CHECK(count() == before + 1);
    CHECK(alertsprobe::rackNotices(rack).queue().items().back().kind == FloatNoticeKind::Error);
    CHECK(alertsprobe::rackNotices(rack).queue().items().back().text == describeResult(CommandResult::Invalid));
    CHECK_FALSE(v.soloButton().isSelected()); // no cambió nada
    CHECK_FALSE(engine->state().channels[0].solo);
    v.soloButton().onClick(); // sin el fallo forzado, funciona y no avisa
    CHECK(v.soloButton().isSelected());
    CHECK(count() == before + 1);
}

TEST_CASE_METHOD(JuceFixture, "ws239 listen input: a refused order shows its error", "[ws239][widget][listen]")
{
    Screen s(false); // sin refresco automático: la pantalla sigue creyendo que el canal existe
    s.engine->setInputListenPublished(true);
    s.view.refresh();
    const auto channel = s.view.state().channel;
    REQUIRE(s.engine->removeChannel(channel) == CommandResult::Ok);
    auto& b = s.view.inputStrip().listenButton();
    b.press();
    CHECK(s.view.statusText().toStdString() == describeResult(CommandResult::NotFound));
    CHECK(s.view.statusText().isNotEmpty());
    b.release();
}

TEST_CASE_METHOD(JuceFixture, "ws239 ab: a refused parameter block shows its error", "[ws239][widget][ab]")
{
    Screen s;
    const auto detail = s.engine->pluginDetail(PluginId{3});
    REQUIRE_FALSE(detail.params.empty());
    REQUIRE(s.view.switchAb(AbSlot::B));
    const auto id = detail.params[0].id;
    const float now = detail.params[0].value;
    REQUIRE(s.engine->setParam({PluginId{3}, id}, now > 0.5f ? 0.1f : 0.9f) == CommandResult::Ok); // B difiere de A
    s.engine->setListener(nullptr); // la pantalla deja de enterarse; el plugin desaparece
    REQUIRE(s.engine->removePlugin(PluginId{3}) == CommandResult::Ok);
    s.view.switchAb(AbSlot::A);
    CHECK(s.view.statusText().toStdString() == describeResult(CommandResult::NotFound));
    CHECK(s.view.statusText().isNotEmpty());
}
