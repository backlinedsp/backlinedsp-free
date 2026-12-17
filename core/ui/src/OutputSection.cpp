#include "backlinedsp/ui/OutputSection.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/HelpTexts.h"

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
OutputSection::OutputSection()
{
    setTitle(tr("app.rack.output.title"));
    help::set(*this, "rack.output");
}

void OutputSection::setOutputs(std::vector<int> physical)
{
    if (physical == outputs_)
        return;
    outputs_ = std::move(physical);
    const auto split = splitOutputs(static_cast<int>(outputs_.size()));
    hidden_ = split.hidden;
    meters_.clear();
    holds_.assign(static_cast<std::size_t>(split.shown), MeterHold{});
    for (int i = 0; i < split.shown; ++i)
    {
        auto meter = std::make_unique<BigMeter>();
        meter->setStyle(themeMode(), density(), textScale());
        meter->setReadoutVisible(true);
        meter->setLabel(juce::String(outputs_[static_cast<std::size_t>(i)]));
        meter->setTitle(tr("app.rack.meter.outLabeled", {{"label", outputs_[static_cast<std::size_t>(i)]}}));
        addAndMakeVisible(*meter);
        meters_.push_back(std::move(meter));
    }
    resized();
    repaint();
}

void OutputSection::setLevels(const std::vector<MeterLevels>& byPhysical, std::int64_t nowMs)
{
    for (std::size_t i = 0; i < meters_.size(); ++i)
    {
        const auto physical = static_cast<std::size_t>(outputs_[i]) - 1;
        const MeterLevels level = physical < byPhysical.size() ? byPhysical[physical] : MeterLevels{};
        meters_[i]->setLevels(level);
        if (holds_[i].update(level.peakDb, nowMs))
        {
            meters_[i]->setHoldDb(holds_[i].holdDb());
            meters_[i]->setClip(holds_[i].clip());
        }
    }
}

void OutputSection::setWellBand(int top, int bottom)
{
    if (wellTop_ == top && wellBottom_ == bottom)
        return;
    wellTop_ = top;
    wellBottom_ = bottom;
    resized();
    repaint();
}

void OutputSection::setLocked(bool locked)
{
    locked_ = locked;
}

void OutputSection::activate()
{
    if (!locked_ && onOpenIo)
        onOpenIo();
}

void OutputSection::styleChanged()
{
    resized();
}

juce::Rectangle<int> OutputSection::footerBounds() const
{
    const auto& m = metrics();
    return {m.stripPad, getHeight() - m.stripPad - m.ctl, std::max(0, getWidth() - 2 * m.stripPad), m.ctl};
}

void OutputSection::resized()
{
    const auto& m = metrics();
    const int pad = m.stripPad;
    const int top = m.channelBar;
    headerArea_ = {pad, top, std::max(0, getWidth() - 2 * pad), m.ctl};
    int y = headerArea_.getBottom() + pad;
    const int footerTop = footerBounds().getY() - pad;
    hiddenArea_ = {};
    if (hidden_ > 0)
    {
        const int line = lineOf(TypeRole::Caption);
        hiddenArea_ = {pad, footerTop - line, headerArea_.getWidth(), line};
    }
    int bottom = hidden_ > 0 ? hiddenArea_.getY() - 2 : footerTop;
    const int n = meterCount();
    if (n == 0)
        return;
    // WS-146: los medidores acaban donde acaban los de las tiras (si caben entre la cabecera y el pie).
    if (wellBottom_ > y && wellBottom_ <= bottom)
        bottom = wellBottom_;
    // El pico retenido (Mono, "-12,5") sólo se enseña si cabe encima de cada medidor; si no, quedan el pozo y el
    // número.
    const int gap = 4;
    const int slot = std::max(1, (headerArea_.getWidth() - (n - 1) * gap) / n);
    // WS-140: se mide con el valor más ancho que se pinta («−59,9»; -88,8 daba «−∞», que es mucho más corto). Si no
    // cabe con un decimal, se quita el decimal («−59»); si tampoco, sólo quedan el pozo y la etiqueta.
    const int width1 = textWidth(font(TypeRole::ValueSmall), ws(formatDbText(-59.9, 1))) + 4;
    const int width0 = textWidth(font(TypeRole::ValueSmall), ws(formatDbText(-59.0, 0))) + 4;
    const int decimals = slot >= width1 ? 1 : 0;
    const int readoutWidth = decimals == 1 ? width1 : width0;
    const bool readout = slot >= readoutWidth;
    int mw = m.meterWidth;
    for (auto& meter : meters_)
    {
        meter->setReadoutDecimals(decimals);
        meter->setReadoutVisible(readout);
        mw = std::max(mw, meter->preferredWidth());
    }
    if (readout)
        mw = std::max(mw, readoutWidth);
    mw = std::min(mw, slot);
    const int total = n * mw + (n - 1) * gap;
    int x = pad + std::max(0, (headerArea_.getWidth() - total) / 2);
    // WS-146: el pozo (no el pico retenido) empieza en `wellTop_`, la misma y que el de los medidores de las tiras; el
    // pico retenido va encima. Si no hay sitio para él entre la cabecera y el pozo, se quita.
    int metersTop = y;
    if (wellTop_ > 0 && wellTop_ < bottom)
    {
        const int readoutH = readout ? lineOf(TypeRole::ValueSmall) + 2 : 0;
        if (wellTop_ - readoutH >= y)
            metersTop = wellTop_ - readoutH;
        else
        {
            for (auto& meter : meters_)
                meter->setReadoutVisible(false);
            metersTop = wellTop_;
        }
    }
    for (auto& meter : meters_)
    {
        meter->setBounds(x, metersTop, mw, std::max(0, bottom - metersTop));
        x += mw + gap;
    }
}

void OutputSection::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusStrip);

    g.setColour(colour(t.surface));
    g.fillRoundedRectangle(bounds, radius);

    // Cabecera «Consola» (WS-180 c), igual que la de una tira: banda `surface2` con filete, bloque inverso con el signo
    // de suma (fondo `fg`, tinta `bg`), «Salida» a 19 px y debajo las salidas físicas («Sal 1-2»). Mide lo mismo que
    // antes (`channelBar + ctl + stripPad`).
    const int headerH = m.channelBar + m.ctl + m.stripPad;
    const int blockW = m.ctl;
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        g.setColour(colour(t.surface2));
        g.fillRect(0, 0, getWidth(), headerH);
        g.setColour(colour(t.line));
        g.fillRect(0, headerH - 1, getWidth(), 1);
        g.setColour(colour(t.fg));
        g.fillRect(0, 0, blockW, headerH - 1);
    }
    g.setColour(colour(t.line));
    g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);

    const int side = std::clamp(m.ctl / 2, 16, 24);
    drawIcon(g, Icon::Sum,
             {static_cast<float>(blockW - side) * 0.5f, static_cast<float>(headerH - 1 - side) * 0.5f,
              static_cast<float>(side), static_cast<float>(side)},
             colour(t.bg));
    const int nameH = lineHeightForEm(consoleToken(ConsoleRole::ChannelName, density(), textScale()).emPx);
    const int captionH = lineHeightForEm(consoleToken(ConsoleRole::Caption, density(), textScale()).emPx);
    const juce::Rectangle<int> title(blockW + m.gap, 0, std::max(0, getWidth() - blockW - 2 * m.gap), headerH - 1);
    const int top = title.getY() + std::max(0, (title.getHeight() - nameH - captionH) / 2);
    g.setColour(colour(t.fg));
    g.setFont(consoleFont(ConsoleRole::ChannelName));
    g.drawText(tr("app.rack.output.title"), title.getX(), top, title.getWidth(), nameH,
               juce::Justification::centredLeft, true);
    g.setColour(colour(t.fg3));
    g.setFont(consoleFont(ConsoleRole::Caption));
    g.drawText(juce::String::fromUTF8(outputCaption(outputs_).c_str()), title.getX(), top + nameH, title.getWidth(),
               captionH, juce::Justification::centredLeft, true);

    if (hidden_ > 0)
    {
        g.setColour(colour(t.fg3));
        g.setFont(font(TypeRole::Caption));
        g.drawText(tr("app.rack.output.hidden", {{"count", hidden_}}), hiddenArea_, juce::Justification::centred, true);
    }

    // Pie: no hay fader ni mute de salida (no existe nodo máster).
    g.setColour(colour(t.fg3));
    g.setFont(font(TypeRole::Caption));
    g.drawFittedText(tr("app.rack.output.footer"), footerBounds(), juce::Justification::centred, 3, 1.0f);
}

void OutputSection::mouseUp(const juce::MouseEvent& e)
{
    if (getLocalBounds().contains(e.getPosition()) && !e.mods.isPopupMenu())
        activate();
}

std::unique_ptr<juce::AccessibilityHandler> OutputSection::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}
} // namespace backlinedsp::ui
