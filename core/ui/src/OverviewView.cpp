#include "backlinedsp/ui/OverviewView.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/HelpTexts.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

/// Un medidor vertical de la ficha: fondo, barra RMS por zonas (verde, ámbar, rojo) y línea de pico, con los colores de
/// los medidores de las tiras.
void paintBar(juce::Graphics& g, const Theme& t, juce::Rectangle<int> area, const MeterLevels& levels, bool active)
{
    const auto& p = t.palette();
    g.setColour(Theme::colour(p.meterBackground));
    g.fillRect(area);
    if (!active)
        return;
    const int h = area.getHeight();
    const int rmsPx = dbToPixels(levels.rmsDb, h);
    const int peakPx = dbToPixels(levels.peakDb, h);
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
    if (peakPx > 0)
    {
        const auto zone = zoneForDb(levels.peakDb);
        g.setColour(Theme::colour(zone == MeterZone::Red ? p.meterRed
                                                         : (zone == MeterZone::Amber ? p.meterAmber : p.meterGreen)));
        g.fillRect(area.getX(), std::max(area.getY(), area.getBottom() - peakPx - 1), area.getWidth(), 2);
    }
}

/// Medidor en pasos de 1 px: sólo se repinta si algo se mueve de verdad.
bool sameLevels(const MeterLevels& a, const MeterLevels& b, int heightPx)
{
    return dbToPixels(a.rmsDb, heightPx) == dbToPixels(b.rmsDb, heightPx) &&
           dbToPixels(a.peakDb, heightPx) == dbToPixels(b.peakDb, heightPx);
}
} // namespace

// ---- OverviewTileView --------------------------------------------------------------------------------------------

bool OverviewTileView::setData(const TileData& data)
{
    const int h = std::max(1, getHeight() - 40);
    const bool same = data.held == data_.held && data.mute == data_.mute && data.solo == data_.solo &&
                      data.active == data_.active && sameLevels(data.in, data_.in, h) &&
                      sameLevels(data.out, data_.out, h);
    const bool textChanged = data.held != data_.held || data.mute != data_.mute || data.solo != data_.solo;
    data_ = data;
    if (textChanged)
        refreshTitle();
    if (!same)
        repaint();
    return !same;
}

void OverviewTileView::refreshTitle()
{
    setTitle(utf8(tileAccessibleName(tile_, data_.held, data_.mute, data_.solo)));
}

void OverviewTileView::tap()
{
    if (onTap)
        onTap(tile_.id);
}

void OverviewTileView::mouseDown(const juce::MouseEvent&)
{
    pressed_ = true;
    repaint();
}

void OverviewTileView::mouseUp(const juce::MouseEvent& e)
{
    const bool was = pressed_;
    pressed_ = false;
    repaint();
    if (was && getLocalBounds().contains(e.getPosition()))
        tap();
}

bool OverviewTileView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        tap();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> OverviewTileView::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { tap(); }));
}

void OverviewTileView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& p = t.palette();
    const bool group = tile_.kind == TileKind::Group;
    const float radius = t.cornerRadius();
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    auto fill = t.surface();
    if (pressed_)
        fill = t.surfaceRaised();
    g.setColour(fill);
    g.fillRoundedRectangle(bounds, radius);
    // Los grupos llevan el borde más grueso y claro (como en la maqueta).
    g.setColour(group ? t.textSecondary() : t.outline());
    g.drawRoundedRectangle(bounds, radius, group ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false))
        t.paintFocusRing(g, bounds, radius);

    // El texto y los mandos crecen con la ficha (v6): con el ancho mínimo son los de siempre y a partir de 80 px de
    // ancho el nombre y el número miden 13 px o más.
    const auto m = layoutFor(density(), currentTextScale());
    const auto text = tileTextSizes(m, getWidth());
    const int pad = 4;
    const int w = getWidth();
    const auto lineH = [](float size) { return static_cast<int>(std::ceil(size)) + 3; };
    const int numH = lineH(text.number);
    const int nameH = lineH(text.name);
    const int markH = lineH(text.mark);

    // Luz de pico arriba: roja y retenida si el canal ha saturado desde el último «Borrar picos».
    const int ledH = std::max(m.ctl >= 56 ? 6 : 5, getHeight() / 24);
    const int ledW = std::min(std::max(22, w / 2), w - 2 * pad - 2);
    const juce::Rectangle<int> led((w - ledW) / 2, pad + 1, ledW, ledH);
    g.setColour(Theme::colour(data_.held ? p.meterRed : p.meterBackground));
    g.fillRect(led);
    if (data_.held) // el rojo no se codifica sólo por color: aro claro
    {
        g.setColour(t.textPrimary());
        g.drawRect(led.expanded(1), 1);
    }

    // Texto de abajo: marca, nombre y número.
    int y = getHeight() - pad;
    const auto row = [&](int rowH)
    {
        y -= rowH;
        return juce::Rectangle<int>(2, y, w - 4, rowH);
    };
    const auto markArea = row(markH);
    const auto nameArea = row(nameH);
    const auto numArea = row(numH);
    g.setColour(t.warnText());
    g.setFont(t.uiFontAt(density(), text.mark, true));
    g.drawText(utf8(tileMark(data_.mute, data_.solo)), markArea, juce::Justification::centred, false);
    g.setColour(t.textSecondary());
    g.setFont(t.uiFontAt(density(), text.name));
    g.drawText(utf8(tile_.name), nameArea, juce::Justification::centred, true);
    g.setColour(t.textPrimary());
    g.setFont(t.monoFontAt(density(), text.number));
    g.drawText(juce::String(tile_.number), numArea, juce::Justification::centred, false);

    // Dos medidores entre la luz y el número (entrada y salida): usan todo el alto que gana la ficha.
    const int top = led.getBottom() + 4;
    const int bottom = numArea.getY() - 3;
    const int barW = std::clamp(w / 5, m.ctl >= 56 ? 11 : 9, 28);
    const int barGap = std::max(3, w / 16);
    const int x0 = (w - (2 * barW + barGap)) / 2;
    if (bottom > top)
    {
        paintBar(g, t, {x0, top, barW, bottom - top}, data_.in, data_.active);
        paintBar(g, t, {x0 + barW + barGap, top, barW, bottom - top}, data_.out, data_.active);
    }
}

// ---- OverviewView ------------------------------------------------------------------------------------------------

OverviewView::OverviewView()
{
    setTitle(tr("app.overview.title"));
    list_.setViewedComponent(&holder_, false);
    list_.setScrollBarsShown(true, false);
    list_.setScrollBarThickness(kOverviewScrollBar);
    list_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(list_);
    addAndMakeVisible(clear_);
    clear_.setTitle(tr("app.overview.clear"));
    help::set(clear_, "rack.overview-clear");
    help::set(*this, "rack.overview");
    clear_.onClick = [this]
    {
        if (onClearPeaks)
            onClearPeaks();
    };
}

OverviewTileView* OverviewView::tileView(ChannelId id) noexcept
{
    for (auto& v : views_)
        if (v->tile().id == id)
            return v.get();
    return nullptr;
}

void OverviewView::setTiles(std::vector<OverviewTile> tiles)
{
    bool same = tiles.size() == tiles_.size();
    for (std::size_t i = 0; same && i < tiles.size(); ++i)
        same = tiles[i].id == tiles_[i].id && tiles[i].number == tiles_[i].number && tiles[i].name == tiles_[i].name &&
               tiles[i].kind == tiles_[i].kind && tiles[i].breakBefore == tiles_[i].breakBefore;
    if (same)
        return;
    views_.clear();
    holder_.removeAllChildren();
    tiles_ = std::move(tiles);
    for (const auto& tile : tiles_)
    {
        auto v = std::make_unique<OverviewTileView>(tile);
        v->setStyle(theme(), density());
        v->setTitle(utf8(tileAccessibleName(tile, false, false, false)));
        help::set(*v, "rack.overview-tile");
        v->onTap = [this](ChannelId id)
        {
            if (onTile)
                onTile(id);
        };
        holder_.addAndMakeVisible(*v);
        views_.push_back(std::move(v));
    }
    rebuildLayout();
}

void OverviewView::setHeading(int channels, int saturated)
{
    const auto text = utf8(overviewHeading(channels, saturated));
    if (text == heading_ && saturated == saturated_)
        return;
    heading_ = text;
    saturated_ = saturated;
    repaint(0, 0, getWidth(), layout_.headerH);
}

void OverviewView::styleChanged()
{
    clear_.setStyle(theme(), density());
    for (auto& v : views_)
        v->setStyle(theme(), density());
    rebuildLayout();
}

void OverviewView::resized()
{
    rebuildLayout();
}

void OverviewView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.setColour(saturated_ > 0 ? t.dangerText() : t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawText(heading_, 0, 0, std::max(0, clear_.getX() - 8), layout_.headerH - 4, juce::Justification::centredLeft,
               true);
}

void OverviewView::rebuildLayout()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;
    const auto m = layoutFor(density(), currentTextScale());
    layout_ = layoutOverview(m, getWidth(), getHeight(), tiles_);
    const int btnW = std::max(clear_.idealWidth(), 120);
    clear_.setBounds(getWidth() - btnW, 0, btnW, m.ctl);
    list_.setBounds(0, layout_.headerH, getWidth(), layout_.listHeight);
    list_.setScrollBarsShown(layout_.scrolls, false);
    holder_.setSize(std::max(1, layout_.listWidth), std::max(layout_.contentHeight, layout_.listHeight));
    for (std::size_t i = 0; i < views_.size() && i < layout_.tiles.size(); ++i)
    {
        const auto& r = layout_.tiles[i];
        views_[i]->setBounds(r.x, r.y, r.w, r.h);
    }
    repaint();
}
} // namespace backlinedsp::ui
