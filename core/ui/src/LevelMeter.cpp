#include "backlinedsp/ui/LevelMeter.h"
#include "backlinedsp/ui/Tr.h"

namespace backlinedsp::ui
{
LevelMeter::LevelMeter()
{
    setOpaque(true);
    setInterceptsMouseClicks(false, false);
    setTitle(tr("app.rack.meter.level"));
}

void LevelMeter::setLevels(const MeterLevels& levels)
{
    levels_ = levels;
    const int h = getHeight() - 2;
    const int rmsPx = dbToPixels(levels.rmsDb, h);
    const int peakPx = dbToPixels(levels.peakDb, h);
    if (rmsPx == lastRmsPx_ && peakPx == lastPeakPx_)
        return; // nada cambia a nivel de pixel: no se repinta
    lastRmsPx_ = rmsPx;
    lastPeakPx_ = peakPx;
    // Sólo se repinta el área de este medidor. Se probó el repintado por franjas (rectángulos sucios parciales) y
    // en Windows consumió más CPU que repintar el medidor entero.
    repaint();
}

void LevelMeter::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& p = t.palette();
    g.fillAll(t.background());

    const auto area = getLocalBounds().reduced(1);
    g.setColour(Theme::colour(p.meterBackground));
    g.fillRect(area);

    const int h = area.getHeight();
    const int rmsPx = dbToPixels(levels_.rmsDb, h);
    const int peakPx = dbToPixels(levels_.peakDb, h);

    // Barra RMS recortada por zonas: se dibuja cada tramo verde/ámbar/rojo hasta la altura del nivel.
    const int amberPx = dbToPixels(kAmberFromDb, h);
    const int redPx = dbToPixels(kRedFromDb, h);
    const auto band = [&](int fromPx, int toPx, std::uint32_t colour)
    {
        const int top = std::min(toPx, rmsPx);
        if (top <= fromPx)
            return;
        g.setColour(Theme::colour(colour));
        g.fillRect(area.getX(), area.getBottom() - top, area.getWidth(), top - fromPx);
    };
    band(0, amberPx, p.meterGreen);
    band(amberPx, redPx, p.meterAmber);
    band(redPx, h, p.meterRed);
    if (const auto f = t.finish(); f.meterSegmented && f.meterSegPx > 0) // Estudio y Consola: rejilla sobre las zonas
    {
        const int pitch = f.meterSegPx + f.meterGapPx;
        g.setColour(Theme::colour(p.meterBackground));
        for (int y = area.getBottom() - f.meterSegPx; y >= area.getY(); y -= pitch)
            g.fillRect(area.getX(), y - f.meterGapPx, area.getWidth(), f.meterGapPx);
    }

    // Pico: línea de 2 px del color de su zona.
    if (peakPx > 0)
    {
        const auto zone = zoneForDb(levels_.peakDb);
        const auto colour =
            zone == MeterZone::Red ? p.meterRed : (zone == MeterZone::Amber ? p.meterAmber : p.meterGreen);
        g.setColour(Theme::colour(colour));
        g.fillRect(area.getX(), std::max(area.getY(), area.getBottom() - peakPx - 1), area.getWidth(), 2);
    }

    // Marca de 0 dBFS
    g.setColour(t.textSecondary());
    g.fillRect(area.getX(), area.getBottom() - redPx, area.getWidth(), 1);
}
} // namespace backlinedsp::ui
