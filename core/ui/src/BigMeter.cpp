#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"

namespace backlinedsp::ui
{
namespace
{
constexpr int kClipHeight = 6;
}

BigMeter::BigMeter()
{
    setInterceptsMouseClicks(false, false);
    setTitle(tr("app.rack.meter.out"));
}

void BigMeter::rebuildGeometry()
{
    // WS-180 (c): la geometría de los segmentos se calcula aquí (al cambiar de tamaño, de estilo, de rótulo o de
    // lectura), no en cada pintado.
    const auto well = wellBounds();
    auto area = well.reduced(2);
    clipBox_ = area.removeFromTop(kClipHeight);
    bars_ = area.withTrimmedTop(1);
    segmented_ = finish().meterSegmented && finish().meterSegPx > 0;
    const int h = std::max(0, bars_.getHeight());
    seg_ = makeMeterSegments(h, segmented_ ? finish().meterSegPx : 1, segmented_ ? finish().meterGapPx : 0);
    meterTokens_ = meterTokensFor(themeMode());
    zones_ = meterZonesFor(themeMode());
    lastRmsKey_ = -1;
    lastHoldKey_ = -1;
}

int BigMeter::renderKey(float db) const noexcept
{
    return segmented_ ? seg_.lit(db) : dbToPixels(db, seg_.height);
}

void BigMeter::setLevels(const MeterLevels& levels)
{
    // Se repinta sólo si cambia lo que se ve: con segmentos, el número de segmentos encendidos (cuantizado a ~4 px);
    // sin ellos (Escenario), los píxeles de la barra. El pico (`peakDb`) no se pinta: lo que se ve es la retención.
    levels_ = levels;
    const int key = renderKey(levels.rmsDb);
    if (key == lastRmsKey_)
        return;
    lastRmsKey_ = key;
    requestRepaint();
}

void BigMeter::setHoldDb(float holdDb)
{
    if (holdDb_ == holdDb)
        return;
    holdDb_ = holdDb;
    // Sin lectura numérica, la retención sólo se ve como un segmento (o una línea de 2 px): no se repinta por un
    // cambio que no mueve el segmento.
    const int key = renderKey(holdDb);
    if (readout_ || key != lastHoldKey_)
        requestRepaint();
    lastHoldKey_ = key;
}

void BigMeter::setClip(bool clip)
{
    if (clip_ == clip)
        return;
    clip_ = clip;
    requestRepaint();
}

void BigMeter::setLabel(const juce::String& label)
{
    label_ = label;
    if (label.isNotEmpty())
        setTitle(tr("app.rack.meter.outLabeled", {{"label", label.toStdString()}}));
    rebuildGeometry();
    requestRepaint();
}

void BigMeter::setReadoutVisible(bool visible)
{
    readout_ = visible;
    rebuildGeometry();
    requestRepaint();
}

void BigMeter::setReadoutDecimals(int decimals)
{
    readoutDecimals_ = std::clamp(decimals, 0, 2);
    requestRepaint();
}

int BigMeter::preferredWidth() const
{
    int w = metrics().meterWidth;
    if (readout_)
        w = std::max(w, textWidth(font(TypeRole::ValueSmall), ws(formatDbText(-59.0, 0))) + 4); // mínimo: sin decimal
    if (label_.isNotEmpty())
        w = std::max(w, textWidth(font(TypeRole::Caption), label_));
    return w;
}

juce::Rectangle<int> BigMeter::wellBounds() const
{
    int top = 0;
    int bottom = getHeight();
    if (readout_)
        top += lineOf(TypeRole::ValueSmall) + 2;
    if (label_.isNotEmpty())
        bottom -= lineOf(TypeRole::Caption) + 2;
    const int w = std::min(metrics().meterWidth, getWidth());
    return {(getWidth() - w) / 2, top, w, std::max(0, bottom - top)};
}

void BigMeter::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto well = wellBounds();

    if (readout_)
    {
        const bool hot = clip_ || holdDb_ >= kRedFromDb;
        g.setColour(colour(hot ? t.dangerText : t.fg));
        g.setFont(font(TypeRole::ValueSmall));
        // WS-140: con el decimal si cabe («−59,9»); si no, sin él («−59»), nunca cortado.
        int decimals = readoutDecimals_;
        while (decimals > 0 &&
               textWidth(font(TypeRole::ValueSmall), ws(formatDbText(-59.9, decimals))) + 4 > getWidth())
            --decimals;
        g.drawText(ws(formatDbText(static_cast<double>(holdDb_), decimals)), 0, 0, getWidth(),
                   lineOf(TypeRole::ValueSmall), juce::Justification::centred, false);
    }
    if (label_.isNotEmpty())
    {
        g.setColour(colour(t.fg3));
        g.setFont(font(TypeRole::Caption));
        g.drawText(label_, 0, getHeight() - lineOf(TypeRole::Caption), getWidth(), lineOf(TypeRole::Caption),
                   juce::Justification::centred, false);
    }

    // El pozo: cuadrado y con borde de 1 px como en la maqueta (sin trazados suavizados: es lo más caro de cada
    // pintado); los temas de esquinas redondeadas (Estudio, Consola) conservan los 3 px de antes.
    if (finish().radiusCard <= 2)
    {
        g.setColour(colour(t.meterTrack));
        g.fillRect(well);
        g.setColour(colour(t.lineStrong));
        g.drawRect(well, 1);
    }
    else
    {
        g.setColour(colour(t.meterTrack));
        g.fillRoundedRectangle(well.toFloat(), 3.0f);
        g.setColour(colour(t.lineStrong));
        g.drawRoundedRectangle(well.toFloat().reduced(0.5f), 3.0f, 1.0f);
    }

    if (seg_.height == 0 && bars_.isEmpty())
        rebuildGeometry(); // aún sin estilo/tamaño propio (primer pintado)
    g.setColour(colour(clip_ ? meterTokens_.danger : meterTokens_.surface3));
    g.fillRect(clipBox_.reduced(0, 1));
    const auto& bars = bars_;
    const int h = bars.getHeight();
    if (h <= 0)
        return;
    const auto zoneColour = [&](MeterZone z)
    { return colour(z == MeterZone::Red ? zones_.danger : (z == MeterZone::Amber ? zones_.warn : zones_.ok)); };

    if (segmented_ && seg_.valid())
    {
        // Segmentos discretos: verde hasta −12 dB, ámbar hasta 0 dBFS y rojo por encima, por el centro de cada segmento
        // (umbrales de siempre). Sólo se pintan los encendidos: un rectángulo por segmento, con la geometría ya
        // calculada
        // (`seg_`); el color sólo cambia al cruzar un umbral. Se probó pintar una imagen precalculada y un recorte con
        // listas de rectángulos por zona: en el rasterizador de software salieron un 75 % más lentos.
        const int lit = seg_.lit(levels_.rmsDb);
        const int x = bars.getX();
        const int w = bars.getWidth();
        MeterZone current = MeterZone::Green;
        g.setColour(zoneColour(current));
        for (int i = 0; i < lit; ++i)
        {
            const auto z = seg_.zone(i);
            if (z != current)
            {
                current = z;
                g.setColour(zoneColour(current));
            }
            g.fillRect(x, bars.getBottom() - seg_.bottomPx(i) - seg_.segPx, w, seg_.segPx);
        }
        // Escala: rayas de 3 px en los dos bordes (no cruzan los segmentos); la de 0 dBFS, algo más larga.
        if (well.getHeight() >= kMeterMarksMinWellPx)
        {
            g.setColour(colour(meterTokens_.fg2).withAlpha(0.75f));
            for (const float db : kMeterMarksDb)
            {
                const int y = bars.getBottom() - dbToPixels(db, h) - 1;
                const int len = db >= kRedFromDb ? 4 : 3;
                g.fillRect(x, y, len, 1);
                g.fillRect(bars.getRight() - len, y, len, 1);
            }
        }
        // Retención de pico: el segmento al que llegó, del color de su zona (misma regla que antes).
        const int holdLit = seg_.lit(holdDb_);
        if (holdLit > 0)
        {
            g.setColour(zoneColour(seg_.zone(holdLit - 1))); // la zona del propio segmento, como el resto
            g.fillRect(bars.getX(), bars.getBottom() - seg_.bottomPx(holdLit - 1) - seg_.segPx, bars.getWidth(),
                       seg_.segPx);
        }
        return;
    }

    // Sin segmentos (Escenario): barra continua por zonas, línea de pico de 2 px y marca de 0 dBFS, como antes.
    const int rmsPx = dbToPixels(levels_.rmsDb, h);
    const int amberPx = seg_.amberPx;
    const int redPx = seg_.redPx;
    const auto band = [&](int fromPx, int toPx, std::uint32_t c)
    {
        const int top = std::min(toPx, rmsPx);
        if (top <= fromPx)
            return;
        g.setColour(colour(c));
        g.fillRect(bars.getX(), bars.getBottom() - top, bars.getWidth(), top - fromPx);
    };
    band(0, amberPx, zones_.ok);
    band(amberPx, redPx, zones_.warn);
    band(redPx, h, zones_.danger);

    // WS-143: marcas de escala (0, -6, -12, -24, -48 dB) cuando el pozo es lo bastante alto. Línea de 1 px a todo el
    // ancho con la tinta secundaria; la de 0 dBFS (más abajo) es la de siempre. El pico retenido se pinta encima.
    if (well.getHeight() >= kMeterMarksMinWellPx)
    {
        g.setColour(colour(meterTokens_.fg2).withAlpha(0.6f));
        for (const float db : kMeterMarksDb)
        {
            if (db >= kRedFromDb)
                continue;
            g.fillRect(bars.getX(), bars.getBottom() - dbToPixels(db, h), bars.getWidth(), 1);
        }
    }

    const int holdPx = dbToPixels(holdDb_, h);
    if (holdPx > 0)
    {
        g.setColour(zoneColour(zoneForDb(holdDb_)));
        g.fillRect(bars.getX(), std::max(bars.getY(), bars.getBottom() - holdPx - 1), bars.getWidth(), 2);
    }
    g.setColour(colour(meterTokens_.fg2));
    g.fillRect(bars.getX(), bars.getBottom() - redPx, bars.getWidth(), 1);
}
} // namespace backlinedsp::ui
