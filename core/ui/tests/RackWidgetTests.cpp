// WS-031: pruebas de widgets JUCE sin ventana: accesibilidad de toggle y fader, objetivos tactiles de la vista Rack y
// soltar un slot en una cadena. Nombres sólo ASCII.

#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/Fader.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/StateToggle.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackGrid.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
// Sin ventana nativa getAccessibilityHandler() devuelve null; estas sondas exponen el creador protegido.
struct ToggleProbe : StateToggle
{
    using StateToggle::createAccessibilityHandler;
    using StateToggle::StateToggle;
};
struct FaderProbe : Fader
{
    using Fader::createAccessibilityHandler;
    using Fader::Fader;
};

struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "Accesibilidad: el toggle publica rol, nombre y estado marcado", "[ui][a11y]")
{
    ToggleProbe toggle("M", ControlState::Mute, "Mute canal 1");
    auto handler = toggle.createAccessibilityHandler();
    REQUIRE(handler != nullptr);
    CHECK(handler->getRole() == juce::AccessibilityRole::toggleButton);
    CHECK(handler->getTitle() == "Mute canal 1");

    CHECK(handler->getCurrentState().isCheckable());
    CHECK_FALSE(handler->getCurrentState().isChecked());
    toggle.setActive(true);
    CHECK(handler->getCurrentState().isChecked());
    toggle.setActive(false);
    CHECK_FALSE(handler->getCurrentState().isChecked());

    // La accion "pulsar" del lector de pantalla alterna el estado y avisa al propietario.
    bool notified = false;
    toggle.onToggle = [&](bool on) { notified = on; };
    REQUIRE(handler->getActions().invoke(juce::AccessibilityActionType::press));
    CHECK(toggle.isActive());
    CHECK(notified);
}

TEST_CASE_METHOD(JuceFixture, "Accesibilidad: el fader publica valor en dB, rango y permite cambiarlo", "[ui][a11y]")
{
    FaderProbe fader("Trim de salida");
    auto handler = fader.createAccessibilityHandler();
    REQUIRE(handler != nullptr);
    CHECK(handler->getRole() == juce::AccessibilityRole::slider);
    CHECK(handler->getTitle() == "Trim de salida");

    auto* value = handler->getValueInterface();
    REQUIRE(value != nullptr);
    CHECK_FALSE(value->isReadOnly());
    CHECK(value->getCurrentValue() == 0.0);
    CHECK(value->getCurrentValueAsString() == "+0,0 dB");
    const auto range = value->getRange();
    REQUIRE(range.isValid());
    CHECK(range.getMinimumValue() == static_cast<double>(kMinDb));
    CHECK(range.getMaximumValue() == static_cast<double>(kMaxDb));

    float notified = 99.0f;
    fader.onValueChanged = [&](float db) { notified = db; };
    value->setValue(-6.0);
    CHECK(fader.valueDb() == -6.0f);
    CHECK(notified == -6.0f);
    CHECK(value->getCurrentValueAsString() == "−6,0 dB");
    value->setValueAsString("-12");
    CHECK(fader.valueDb() == -12.0f);
}

TEST_CASE_METHOD(JuceFixture, "Rack: los slots y las columnas cumplen los objetivos tactiles por densidad",
                 "[ui][rack][touch]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));

    for (const auto density : {Density::Normal, Density::Touch})
    {
        const int minTarget = density == Density::Touch ? 56 : 44;
        RackView view(*engine, {density, ThemeMode::Dark, false});
        view.setSize(1280, view.idealHeight(5));
        REQUIRE(view.columnCount() == 5);

        for (int i = 0; i < view.columnCount(); ++i)
        {
            auto* col = view.column(i);
            // WS-146: en Táctil la tira baja hasta el mínimo de tres botones M/S/B de 56 px (decisión del proyecto,
            // 2026-11-11)
            CHECK(col->getWidth() >=
                  (density == Density::Touch ? touchStripMinWidth(col->metrics()) : ChannelColumn::minWidth(density)));
            for (auto* child : col->getChildren())
            {
                // WS-075: todo lo que se toca en la tira (M/S/B, fader, botones, "Anadir plugin") mide al menos un
                // objetivo tactil en sus dos lados.
                if (dynamic_cast<StripToggle*>(child) != nullptr)
                    CHECK(child->getHeight() >= minTarget);
                if (dynamic_cast<BigFader*>(child) != nullptr)
                    CHECK(child->getWidth() >= minTarget);
                if (auto* d = dynamic_cast<DesignComponent*>(child);
                    d != nullptr && d->isInteractive() && child->isVisible())
                {
                    CHECK(child->getWidth() >= minTarget);
                    CHECK(child->getHeight() >= minTarget);
                }
            }
        }
        // Canal 5 fuera del limite Free (WS-075): sin atenuar por opacidad; las tarjetas se ocultan y los controles no
        // aceptan cambios.
        CHECK(view.column(4)->getAlpha() == 1.0f);
        CHECK_FALSE(view.column(4)->cards().isVisible());
        CHECK_FALSE(view.column(4)->muteToggle().isEnabled());
        CHECK_FALSE(view.column(4)->fader().isEnabled());
        CHECK(view.column(0)->muteToggle().isEnabled());
        CHECK(view.column(0)->cards().isVisible());
    }
}

TEST_CASE_METHOD(JuceFixture, "Rack: soltar un slot en la cadena entrega plugin, origen, hueco y modo copia",
                 "[ui][rack][drag]")
{
    ChainStrip strip;
    strip.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    std::vector<SlotView> slots(3);
    for (std::uint32_t i = 0; i < 3; ++i)
    {
        slots[i].id = PluginId{i + 1};
        slots[i].label = "P" + std::to_string(i + 1);
    }
    strip.setSlots(ChannelId{2}, slots, true);
    strip.setSize(300, strip.preferredHeight());
    CHECK(strip.preferredHeight() == chainHeight(3, 44, 8));

    struct Drop
    {
        PluginId plugin;
        ChannelId from;
        int gap = -1;
        bool copy = false;
    } got;
    strip.onDrop = [&](PluginId p, ChannelId from, int gap, bool copy) { got = {p, from, gap, copy}; };

    const auto details = [&](int y)
    {
        return juce::DragAndDropTarget::SourceDetails(ChainStrip::dragDescription(PluginId{9}, ChannelId{1}), nullptr,
                                                      {10, y});
    };
    CHECK(strip.isInterestedInDragSource(details(10)));
    strip.itemDropped(details(60)); // entre el 1.o y el 2.o (pitch 52)
    CHECK(got.plugin == PluginId{9});
    CHECK(got.from == ChannelId{1});
    CHECK(got.gap == 1);
    CHECK_FALSE(got.copy);

    // Bloqueado (modo SHOW): no acepta el arrastre.
    strip.setLocked(true);
    CHECK_FALSE(strip.isInterestedInDragSource(details(10)));
    // Una descripcion ajena no es un slot.
    CHECK_FALSE(strip.isInterestedInDragSource(
        juce::DragAndDropTarget::SourceDetails(juce::var("otra cosa"), nullptr, {0, 0})));
}
