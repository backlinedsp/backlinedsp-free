#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"

namespace backlinedsp::ui
{
/// Medidor vertical grande de la v2 (sección de salida y tira de canal): pozo `meterTrack` igual en los dos temas,
/// barra RMS por zonas (`ok` / `accent` / `danger` de `MeterScale.h`, tonos oscuros), línea de pico retenido de 2 px,
/// marca de 0 dBFS y un indicador de clip de 6 px arriba que se enciende en `danger`. Opcionalmente lleva el pico en
/// `valueSmall` (Mono, «−6,2») encima y el número de salida en `caption` `fg3` debajo. No recibe toques; sólo repinta
/// su área y sólo si cambian los píxeles. El motor entrega los niveles a 30 Hz; la retención de 1,5 s del pico y de
/// 2 s del clip (`timing`) la gestiona quien lo alimenta.
///
/// WS-180 (c) «Consola»: en los temas con `meterSegmented` (los dos clásicos, Estudio y Consola) la barra son segmentos
/// discretos (`meterSegPx` + `meterGapPx`): verde hasta −12 dB, ámbar hasta 0 dBFS y rojo por encima, la retención de
/// pico es un segmento y la escala son rayas en los bordes. Los rectángulos se calculan al cambiar de tamaño o de
/// estilo (`rebuildGeometry`), no en cada pintado, y sólo se repinta si cambia el número de segmentos encendidos.
/// Balística, umbrales y retención son los de siempre.
///
/// API: `setLevels`, `setHoldDb`, `setClip`, `setLabel`, `setReadoutVisible`; `preferredWidth()` (>= `meterWidth`;
/// con lectura el ancho del texto). @thread main
class BigMeter : public DesignComponent
{
public:
    BigMeter();

    void setLevels(const MeterLevels& levels);
    void setHoldDb(float holdDb);
    void setClip(bool clip);
    void setLabel(const juce::String& label);
    void setReadoutVisible(bool visible);
    /// WS-140: decimales de la lectura del pico (1 por defecto; 0 cuando el medidor es estrecho: «−13» en vez de
    /// «−13,5»).
    void setReadoutDecimals(int decimals);
    [[nodiscard]] const MeterLevels& levels() const noexcept
    {
        return levels_;
    }
    [[nodiscard]] float holdDb() const noexcept
    {
        return holdDb_;
    }
    [[nodiscard]] bool clip() const noexcept
    {
        return clip_;
    }

    [[nodiscard]] int preferredWidth() const;
    /// Rectángulo del pozo (sin lectura ni rótulo), en coordenadas locales.
    [[nodiscard]] juce::Rectangle<int> wellBounds() const;
    [[nodiscard]] bool contentFits() const override
    {
        return getWidth() >= preferredWidth();
    }
    /// Geometría de los segmentos (WS-180 c): la de la barra útil con el acabado del tema activo.
    [[nodiscard]] const MeterSegments& segments() const noexcept
    {
        return seg_;
    }
    [[nodiscard]] bool segmented() const noexcept
    {
        return segmented_;
    }
    /// Rectángulo de la barra útil (debajo del indicador de clip), en coordenadas locales.
    [[nodiscard]] juce::Rectangle<int> barBounds() const noexcept
    {
        return bars_;
    }

    /// Cuántas veces ha pedido repintarse (los tests comprueban que no pide de más ni de menos).
    [[nodiscard]] int repaintRequests() const noexcept
    {
        return repaintRequests_;
    }

    void paint(juce::Graphics&) override;
    void resized() override
    {
        rebuildGeometry();
    }

protected:
    void styleChanged() override
    {
        rebuildGeometry();
        repaint();
    }

private:
    void requestRepaint()
    {
        ++repaintRequests_;
        repaint();
    }
    int repaintRequests_ = 0;
    void rebuildGeometry();
    [[nodiscard]] int renderKey(float db) const noexcept;

    MeterSegments seg_;
    juce::Rectangle<int> bars_, clipBox_;
    bool segmented_ = false;
    TokenSet meterTokens_ = darkTokens();
    MeterZones zones_ = meterZonesFor(ThemeMode::Dark);
    int lastRmsKey_ = -1;
    int lastHoldKey_ = -1;
    MeterLevels levels_;
    float holdDb_ = kMinDb;
    bool clip_ = false;
    bool readout_ = false;
    int readoutDecimals_ = 1;
    juce::String label_;
};
} // namespace backlinedsp::ui
