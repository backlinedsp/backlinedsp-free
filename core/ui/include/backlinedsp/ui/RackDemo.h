#pragma once

#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <functional>
#include <memory>

namespace backlinedsp::ui
{
struct RackDemoOptions
{
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    MockScenario scenario = MockScenario::Demo;
    juce::String sessionPath;         // vacío = fixture de WS-015
    int screenshotAfterMs = 0;        // > 0: guarda captura(s) y termina
    juce::String screenshotPath;      // captura "antes"
    juce::String afterScreenshotPath; // captura "después" de aplicar `actions`
    juce::StringArray actions;        // ver RackView::runAction
    int quitAfterSeconds = 0;         // > 0: termina tras este tiempo (para medir CPU)
    bool animate = true;
    bool realDevices = true; // WS-034: la pantalla I/O lista los dispositivos reales del AudioEngine
};

// `backlinedsp-free --rack-demo`: vista Rack alimentada por el motor simulado (flag temporal hasta WS-017/WS-032).
class RackDemo : public juce::Component, private juce::Timer
{
public:
    explicit RackDemo(RackDemoOptions options);
    ~RackDemo() override;

    std::function<void()> onFinished;

    RackView* view() noexcept
    {
        return view_.get();
    }
    MockEngine* engine() noexcept
    {
        return engine_.get();
    }

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void saveScreenshot(const juce::String& path);

    RackDemoOptions options_;
    std::unique_ptr<MockEngine> engine_;
    std::unique_ptr<RackView> view_;
    juce::String error_;
    juce::uint32 startMs_ = 0;
    juce::uint32 afterAtMs_ = 0;
    juce::uint32 afterWaitStartMs_ = 0;
    int stage_ = 0;
    bool finished_ = false;
};
} // namespace backlinedsp::ui
