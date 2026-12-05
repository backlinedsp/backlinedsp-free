#pragma once

#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/DesignGallery.h"
#include "backlinedsp/ui/Fader.h"
#include "backlinedsp/ui/LevelMeter.h"
#include "backlinedsp/ui/StateToggle.h"
#include "backlinedsp/ui/ValueLabel.h"
#include "backlinedsp/ui/WsButton.h"

#include <array>
#include <functional>
#include <memory>

namespace backlinedsp::ui
{
struct GalleryOptions
{
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    int screenshotAfterMs = 0;   // > 0: guarda una captura PNG tras este tiempo y termina
    juce::String screenshotPath; // ruta del PNG
    int quitAfterSeconds = 0;    // > 0: termina tras este tiempo (para medir CPU)
    bool animate = true;
    bool designSystem = false;               // WS-072: abre directamente la pagina del sistema de diseno v2
    TextScale textScale = TextScale::Normal; // WS-072: tamano de texto de los componentes v2
};

// Galería de widgets: todos los componentes del sistema de diseño, selector de densidad y de tema,
// y 16 medidores animados a 30 Hz. Se abre con `backlinedsp-free --ui-gallery`.
class Gallery : public juce::Component, private juce::Timer
{
public:
    static constexpr int meterCount = 16;
    static constexpr int faderCount = 4;
    static constexpr int animationHz = 30;

    explicit Gallery(GalleryOptions options);
    ~Gallery() override;

    void setDensity(Density density);
    void setThemeMode(ThemeMode mode);
    // WS-072: alterna entre la pagina base (widgets de WS-030) y la del sistema de diseno v2 (ADR-0010).
    void showDesignSystem(bool show);
    void setTextScale(TextScale scale);
    void setDesignPage(DesignPage page);
    DesignGallery& designGallery() noexcept
    {
        return designGallery_;
    }
    Density density() const noexcept
    {
        return density_;
    }

    // Se invoca cuando la galería quiere cerrarse (captura hecha o tiempo agotado).
    std::function<void()> onFinished;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void applyStyle();
    void showContextMenu(juce::Component& target);
    void animateMeters(double seconds);
    void saveScreenshot();

    GalleryOptions options_;
    Density density_;
    Theme theme_;
    BacklineDSPLookAndFeel laf_;

    WsButton compact_{"Compacto"}, normal_{"Normal"}, touch_{"Tactil"};
    WsButton themeButton_, animateButton_;
    // WS-072: pagina del sistema de diseno v2, con su selector de pagina y de tamano de texto.
    WsButton designButton_, scaleButton_;
    std::array<WsButton, kDesignPageCount> pageButtons_;
    juce::Viewport designViewport_;
    DesignGallery designGallery_;
    TextScale textScale_ = TextScale::Normal;
    bool showDesign_ = false;

    WsButton save_{"Guardar"}, recall_{"Recall"}, more_{juce::String::fromUTF8("\xe2\x8b\xaf")};
    StateToggle mute_{"M", ControlState::Mute, "Mute"};
    StateToggle solo_{"S", ControlState::Solo, "Solo"};
    StateToggle bypass_{"B", ControlState::Bypass, "Bypass"};
    StateToggle safe_{"SF", ControlState::Safe, "Safe"};
    std::array<Fader, faderCount> faders_;
    std::array<ValueLabel, faderCount> faderLabels_;
    std::array<LevelMeter, meterCount> meters_;
    std::array<float, meterCount> peakHold_{};

    struct Title
    {
        juce::Rectangle<int> bounds;
        juce::String text;
    };
    std::vector<Title> titles_;
    juce::String status_;
    juce::uint32 startMs_ = 0;
    juce::uint32 lastTickMs_ = 0;
    bool screenshotDone_ = false;
    bool finishedSignalled_ = false;
};
} // namespace backlinedsp::ui
