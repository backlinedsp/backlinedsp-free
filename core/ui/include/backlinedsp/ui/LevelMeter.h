#pragma once

#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/WsComponent.h"

namespace backlinedsp::ui
{
// Medidor de nivel vertical: barra RMS con zonas verde/ámbar/rojo y línea de pico.
// Alimentado por un struct simple (MeterLevels). Sólo repinta su propia área y sólo si cambian los píxeles.
class LevelMeter : public WsComponent
{
public:
    LevelMeter();

    void setLevels(const MeterLevels& levels);
    const MeterLevels& levels() const noexcept
    {
        return levels_;
    }

    void paint(juce::Graphics&) override;
    void resized() override
    {
        lastRmsPx_ = lastPeakPx_ = -1;
    }

private:
    MeterLevels levels_;
    int lastRmsPx_ = -1;
    int lastPeakPx_ = -1;
};
} // namespace backlinedsp::ui
