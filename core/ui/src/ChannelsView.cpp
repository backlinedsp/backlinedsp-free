#include "backlinedsp/ui/ChannelsView.h"

#include "ClippedAlpha.h" // WS-150
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h" // WS-196: devicePortCount

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const char* s)
{
    return juce::String::fromUTF8(s);
}

juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

int textWidth(const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt(font, text);
}

constexpr float kDimmed = 0.5f;

int lineHeightOf(const DensityMetrics& m)
{
    return m.fontHeight + 6;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// ChannelsRowView
// ---------------------------------------------------------------------------------------------------------------------
ChannelsRowView::ChannelsRowView()
{
    setWantsKeyboardFocus(true);
    help::set(*this, "channels.row");
}

int ChannelsRowView::preferredHeight(Density density)
{
    const auto m = metricsFor(density);
    return std::max(m.controlHeight, 2 * lineHeightOf(m)) + m.gap;
}

void ChannelsRowView::setRow(const ChannelsRow& row, bool selected)
{
    if (row == row_ && selected == selected_)
        return;
    row_ = row;
    selected_ = selected;
    setTitle(fromStd(row.accessible));
    setAlpha(row.active ? 1.0f : kDimmed);
    repaint();
}

void ChannelsRowView::setLevel(float peakDb)
{
    peakDb = clampDb(peakDb);
    if (std::abs(peakDb - peakDb_) < 0.4f)
        return;
    peakDb_ = peakDb;
    repaint();
}

void ChannelsRowView::activate()
{
    if (onSelect)
        onSelect(row_.id);
}

void ChannelsRowView::mouseUp(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu() && !e.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains(e.getPosition()))
        activate();
}

bool ChannelsRowView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> ChannelsRowView::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

void ChannelsRowView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    const auto tk = tokensFor(t.mode());
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f, 2.0f);
    const float radius = t.cornerRadius();
    g.setColour(selected_ ? t.surfaceRaised() : t.surface());
    g.fillRoundedRectangle(bounds, radius);

    // WS-180 (e): el número del canal va en un bloque inverso con el color de la sesión (como la cabecera de la tira);
    // sin color, `fg` con tinta `bg`. El número y el nombre siempre van al lado.
    const bool coloured = row_.colourArgb != 0;
    const int blockW = m.controlHeight;
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path clip;
        clip.addRoundedRectangle(bounds, radius);
        g.reduceClipRegion(clip);
        g.setColour(coloured ? Theme::colour(row_.colourArgb) : Theme::colour(tk.fg));
        g.fillRect(
            juce::Rectangle<float>(bounds.getX(), bounds.getY(), static_cast<float>(blockW), bounds.getHeight()));
    }
    g.setColour(selected_ ? t.selection() : t.outline());
    g.drawRoundedRectangle(bounds, radius, selected_ ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false)) // WS-141: el foco es el anillo azul, distinto del borde ámbar de «elegido»
        t.paintFocusRing(g, bounds, radius);
    g.setColour(Theme::colour(coloured ? kFillInk : tk.bg));
    g.setFont(console::numberFont(density()));
    g.drawFittedText(
        juce::String(row_.number),
        juce::Rectangle<int>(1, static_cast<int>(bounds.getY()), blockW, static_cast<int>(bounds.getHeight())),
        juce::Justification::centred, 1);

    // Marcas M / S a la derecha: mute en rojo, solo en ámbar (como en la tira); la letra las distingue además del
    // color.
    const int badge = m.fontHeight + 8;
    int right = getWidth() - 8;
    const auto drawBadge = [&](const char* letter, std::uint32_t fill, std::uint32_t ink)
    {
        const juce::Rectangle<int> r(right - badge, (getHeight() - badge) / 2 - 2, badge, badge);
        g.setColour(Theme::colour(fill));
        g.fillRoundedRectangle(r.toFloat(), radius);
        g.setColour(Theme::colour(ink));
        g.setFont(t.uiFont(density(), true));
        g.drawFittedText(letter, r, juce::Justification::centred, 1);
        right = r.getX() - m.gap / 2;
    };
    if (row_.solo)
        drawBadge("S", tk.accent, tk.onAccent);
    if (row_.mute)
        drawBadge("M", tk.dangerFill, tk.onDanger);

    const int textLeft = blockW + m.gap;
    const int textRight = std::max(right, textLeft + 40);
    const int lineH = lineHeightOf(m);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(fromStd(row_.name), juce::Rectangle<int>(textLeft, 3, textRight - textLeft, lineH),
                     juce::Justification::centredLeft, 1);
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(fromStd(row_.patchText),
                     juce::Rectangle<int>(textLeft, 3 + lineH - 2, textRight - textLeft, lineH),
                     juce::Justification::centredLeft, 1);

    // Medidor fino de la salida, al pie.
    const auto bar =
        juce::Rectangle<float>(bounds.getX() + static_cast<float>(blockW) + 8.0f, bounds.getBottom() - 6.0f,
                               bounds.getWidth() - static_cast<float>(blockW) - 16.0f, 3.0f);
    const auto zones = meterZonesFor(t.mode());
    g.setColour(Theme::colour(t.palette().meterBackground)); // en el claro, el gris de siempre (no el negro del Rack)
    g.fillRect(bar);
    const float f = dbToFraction(peakDb_);
    if (f > 0.0f)
    {
        const auto zone = zoneForDb(peakDb_);
        g.setColour(Theme::colour(zone == MeterZone::Red     ? zones.danger
                                  : zone == MeterZone::Amber ? zones.warn
                                                             : zones.ok));
        g.fillRect(bar.withWidth(bar.getWidth() * f));
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// ColourSwatch
// ---------------------------------------------------------------------------------------------------------------------
ColourSwatch::ColourSwatch()
{
    setWantsKeyboardFocus(true);
}

void ColourSwatch::setColour(std::uint32_t argb)
{
    if (argb_ == argb)
        return;
    argb_ = argb;
    repaint();
}

void ColourSwatch::setChosen(bool chosen)
{
    if (chosen_ == chosen)
        return;
    chosen_ = chosen;
    repaint();
}

void ColourSwatch::activate()
{
    if (onChoose)
        onChoose(argb_);
}

void ColourSwatch::mouseUp(const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu() && !e.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains(e.getPosition()))
        activate();
}

bool ColourSwatch::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> ColourSwatch::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

void ColourSwatch::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto bounds = getLocalBounds().toFloat().reduced(3.0f);
    const float radius = t.cornerRadius();
    g.setColour(argb_ != 0 ? Theme::colour(argb_) : t.surface());
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(chosen_ ? t.textPrimary() : t.outline());
    g.drawRoundedRectangle(bounds, radius, chosen_ ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false)) // WS-141: foco = anillo azul (antes el color de selección)
        t.paintFocusRing(g, bounds, radius);
    if (chosen_)
    {
        // Marca de «elegido» que no depende del color: un punto del color de tinta del relleno.
        g.setColour(Theme::colour(kFillInk));
        g.fillEllipse(bounds.getCentreX() - 4.0f, bounds.getCentreY() - 4.0f, 8.0f, 8.0f);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// PatchMenuPreview (WS-144)
// ---------------------------------------------------------------------------------------------------------------------
PatchMenuPreview::PatchMenuPreview(juce::LookAndFeel& laf, std::vector<PatchOption> options, int minColumnWidth,
                                   int maxHeight)
    : options_(std::move(options))
{
    setLookAndFeel(&laf);
    setInterceptsMouseClicks(false, false);
    int width = minColumnWidth;
    for (const auto& o : options_)
    {
        int w = minColumnWidth, h = 0;
        laf.getIdealPopupMenuItemSize(fromStd(o.menuText), false, -1, w, h);
        width = std::max(width, w);
        itemHeight_ = std::max(itemHeight_, h);
    }
    columnWidth_ = width;
    perColumn_ = std::max(1, (maxHeight - 8) / std::max(itemHeight_, 1));
    const int count = static_cast<int>(options_.size());
    columns_ = std::max(1, (count + perColumn_ - 1) / perColumn_);
    setSize(columns_ * columnWidth_, 8 + std::min(count, perColumn_) * itemHeight_);
}

void PatchMenuPreview::paint(juce::Graphics& g)
{
    auto& laf = getLookAndFeel();
    laf.drawPopupMenuBackground(g, getWidth(), getHeight());
    for (std::size_t i = 0; i < options_.size(); ++i)
    {
        const int col = static_cast<int>(i) / perColumn_;
        const int row = static_cast<int>(i) % perColumn_;
        const juce::Rectangle<int> area(col * columnWidth_, 4 + row * itemHeight_, columnWidth_, itemHeight_);
        laf.drawPopupMenuItem(g, area, false, true, false, options_[i].current, false, fromStd(options_[i].menuText),
                              {}, nullptr, nullptr);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// ChannelsView
// ---------------------------------------------------------------------------------------------------------------------
ChannelsView::ChannelsView(IRackSource& source, std::shared_ptr<DeviceScanner> scanner)
    : source_(source), scanner_(std::move(scanner))
{
    setTitle("Canales");

    tabChannels_.setText(utf8("Canales"));
    tabDevice_.setText(utf8("Dispositivo"));
    tabChannels_.setTitle(utf8("Subpestaña Canales"));
    tabDevice_.setTitle(utf8("Subpestaña Dispositivo"));
    tabChannels_.onClick = [this] { setTab(ChannelsTab::Channels); };
    tabDevice_.onClick = [this] { setTab(ChannelsTab::Device); };
    help::set(tabChannels_, "channels.tab-channels");
    help::set(tabDevice_, "channels.tab-device");
    help::set(addChannel_, "channels.add-channel");
    help::set(addBus_, "channels.add-bus");
    help::set(rename_, "channels.rename");
    help::set(customSwatch_, "channels.colour");
    help::set(customColour_, "channels.colour-custom");
    help::set(trimDown_, "channels.trim-down");
    help::set(trimUp_, "channels.trim-up");
    help::set(trimReset_, "channels.trim-reset");
    help::set(mute_, "channels.mute");
    help::set(solo_, "channels.solo");
    help::set(inputSelect_, "channels.input");
    help::set(outputSelect_, "channels.output");
    help::set(openChain_, "channels.open-chain");
    help::set(moveUp_, "channels.move-up");
    help::set(moveDown_, "channels.move-down");
    help::set(remove_, "channels.remove");
    addAndMakeVisible(tabChannels_);
    addAndMakeVisible(tabDevice_);

    listViewport_.setViewedComponent(&listContent_, false);
    listViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(listViewport_);
    addChannel_.setText(utf8("+ Canal"));
    addChannel_.setTitle(utf8("Añadir canal"));
    addBus_.setText(utf8("+ Bus"));
    addBus_.setTitle(utf8("Añadir bus"));
    addChannel_.onClick = [this] { addChannel(false); };
    addBus_.onClick = [this] { addChannel(true); };
    addAndMakeVisible(addChannel_);
    addAndMakeVisible(addBus_);

    cardViewport_.setViewedComponent(&card_, false);
    cardViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(cardViewport_);

    rename_.setText(utf8("Renombrar"));
    rename_.onClick = [this] { openRename(); };
    const auto palette = channelPalette(theme().mode());
    for (std::size_t i = 0; i < palette.size(); ++i)
    {
        auto sw = std::make_unique<ColourSwatch>();
        sw->setColour(palette[i]);
        help::set(*sw, "channels.colour");
        sw->setTitle(utf8("Color ") + juce::String(static_cast<int>(i) + 1));
        sw->onChoose = [this](std::uint32_t argb) { setColour(argb); };
        card_.addAndMakeVisible(*sw);
        swatches_.push_back(std::move(sw));
    }
    customSwatch_.setTitle(utf8("Color personalizado guardado"));
    customSwatch_.onChoose = [this](std::uint32_t) { openCustomColour(); };
    customColour_.setText(utf8("Otro color…"));
    customColour_.setTitle(utf8("Elegir otro color (#RRGGBB)"));
    customColour_.onClick = [this] { openCustomColour(); };
    trimDown_.setText(utf8("\xe2\x88\x92"));
    trimDown_.setTitle(utf8("Bajar el fader 0,5 dB"));
    trimUp_.setText("+");
    trimUp_.setTitle(utf8("Subir el fader 0,5 dB"));
    trimReset_.setText(fromStd(formatDbUnitText(0.0))); // WS-140: el mismo texto que el valor del fader («+0,0 dB»)
    trimReset_.setTitle(utf8("Fader a ") + fromStd(formatDbUnitText(0.0)));
    trimDown_.onClick = [this] { stepTrim(-1); };
    trimUp_.onClick = [this] { stepTrim(+1); };
    trimReset_.onClick = [this] { resetTrim(); };
    mute_.setText("Mute");
    solo_.setText("Solo");
    mute_.setTitle(utf8("Mute del canal"));
    solo_.setTitle(utf8("Solo del canal"));
    mute_.onClick = [this] { toggleMute(); };
    solo_.onClick = [this] { toggleSolo(); };
    inputSelect_.setTitle(utf8("Entrada del canal"));
    outputSelect_.setTitle(utf8("Salida del canal"));
    inputSelect_.onClick = [this] { openPatchMenu(true); };
    outputSelect_.onClick = [this] { openPatchMenu(false); };
    inputSelect_.onChoose = [this](int id) { choosePatchOption(true, id - 1); };
    outputSelect_.onChoose = [this](int id) { choosePatchOption(false, id - 1); };
    openChain_.setText(utf8("Editar envíos en la Cadena"));
    openChain_.onClick = [this]
    {
        if (selected_.isValid() && onOpenChain)
            onOpenChain(selected_);
    };
    moveUp_.setText("Subir");
    moveDown_.setText("Bajar");
    moveUp_.onClick = [this] { move(-1); };
    moveDown_.onClick = [this] { move(+1); };
    remove_.setText("Quitar");
    remove_.onClick = [this] { requestRemove(); };
    for (auto* w : std::initializer_list<juce::Component*>{&rename_, &customSwatch_, &customColour_, &trimDown_,
                                                           &trimUp_, &trimReset_, &mute_, &solo_, &inputSelect_,
                                                           &outputSelect_, &openChain_, &moveUp_, &moveDown_, &remove_})
        card_.addAndMakeVisible(*w);
    customSwatch_.setVisible(false);

    addChildComponent(entry_);
    addChildComponent(confirm_);
    confirm_.onChoose = [this](const std::string& id)
    {
        if (!confirmOpen_)
            return;
        if (id.rfind("route-latency-", 0) == 0) // WS-166 (b): el aviso de latencia de «Va a»
        {
            auto apply = std::move(pendingRouteApply_);
            pendingRouteApply_ = nullptr;
            closeConfirm();
            if (id == "route-latency-apply" && apply)
                apply();
            return;
        }
        confirmRemove(id == "remove-confirm");
    };
    confirm_.onCancel = [this] { closeConfirm(); };

    const auto& st = source_.state();
    if (!st.channels.empty())
        selected_ = st.channels.front().id;
    applyVisibility();
    source_.setPatchRejectedListener([this](const PatchRejection& rejection) { patchRejected(rejection); }); // WS-148
    refresh();
}

ChannelsView::~ChannelsView()
{
    source_.setPatchRejectedListener({});
    listViewport_.setViewedComponent(nullptr, false);
    cardViewport_.setViewedComponent(nullptr, false);
}

void ChannelsView::styleChanged()
{
    for (auto* c : std::initializer_list<WsComponent*>{
             &tabChannels_, &tabDevice_, &addChannel_, &addBus_, &rename_, &customSwatch_, &customColour_,
             &trimDown_,    &trimUp_,    &trimReset_,  &mute_,   &solo_,   &inputSelect_,  &outputSelect_,
             &openChain_,   &moveUp_,    &moveDown_,   &remove_, &entry_,  &confirm_})
        c->setStyle(theme(), density());
    for (auto& r : rowViews_)
        r->setStyle(theme(), density());
    for (auto& s : swatches_)
        s->setStyle(theme(), density());
    const auto palette = channelPalette(theme().mode());
    for (std::size_t i = 0; i < swatches_.size() && i < palette.size(); ++i)
        swatches_[i]->setColour(palette[i]);
    listViewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme().outline());
    cardViewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme().outline());
    if (device_)
        device_->setStyle(theme(), density());
    refresh();
    resized();
}

IoView& ChannelsView::ensureDevice()
{
    if (!device_)
    {
        device_ = std::make_unique<IoView>(source_, scanner_);
        device_->setEmbedded(true);
        device_->setStyle(theme(), density());
        device_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
        device_->onStatus = [this](const juce::String& text, NoticeClass cls) { say(text, cls); };
        device_->onSaveDiagnosticsAs = [this]
        {
            if (onSaveDiagnosticsAs)
                onSaveDiagnosticsAs();
            else
                report(CommandResult::Unsupported);
        };
        addChildComponent(*device_);
        // Las capas de este modo van por encima de la subpestaña.
        entry_.toFront(false);
        confirm_.toFront(false);
        resized();
    }
    return *device_;
}

void ChannelsView::setTab(ChannelsTab tab)
{
    if (tab == ChannelsTab::Device)
        ensureDevice();
    tab_ = tab;
    closeEntry();
    closeConfirm();
    applyVisibility();
    if (tab == ChannelsTab::Device && device_)
        device_->ensureScanned(); // lanza la enumeración en su hilo (salvo con SHOW activo) y vuelve al instante
    refresh();
    resized();
}

void ChannelsView::applyVisibility()
{
    const bool ch = tab_ == ChannelsTab::Channels;
    listViewport_.setVisible(ch);
    cardViewport_.setVisible(ch);
    addChannel_.setVisible(ch);
    addBus_.setVisible(ch);
    tabChannels_.setSelected(ch);
    tabDevice_.setSelected(!ch);
    if (device_)
        device_->setVisible(!ch);
}

// ---- Estado --------------------------------------------------------------------------------------------------------

const ChannelView* ChannelsView::selectedView() const
{
    for (const auto& c : source_.state().channels)
        if (c.id == selected_)
            return &c;
    return nullptr;
}

int ChannelsView::selectedIndex() const
{
    const auto& channels = source_.state().channels;
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (channels[i].id == selected_)
            return static_cast<int>(i);
    return -1;
}

ChannelsRowView* ChannelsView::rowView(int index)
{
    return index >= 0 && index < rowCount() ? rowViews_[static_cast<std::size_t>(index)].get() : nullptr;
}

ChannelsRowView* ChannelsView::rowViewById(ChannelId id)
{
    for (auto& r : rowViews_)
        if (r->channelId() == id)
            return r.get();
    return nullptr;
}

void ChannelsView::refresh()
{
    const auto& st = source_.state();
    const bool bannerBefore = !bannerText_.isEmpty();
    showMode_ = st.showMode;
    rights_ = channelsRights(showMode_);
    if (pendingNewFrom_ >= 0 && static_cast<int>(st.channels.size()) > pendingNewFrom_)
    {
        selected_ = st.channels.back().id; // los canales y buses nuevos van al final
        pendingNewFrom_ = -1;
    }
    selected_ = resolveSelection(st, selected_, selectedAt_);
    selectedAt_ = std::max(selectedIndex(), 0);
    headerCount_ = fromStd(channelsCountText(st));
    bannerText_ = tab_ == ChannelsTab::Channels ? fromStd(channelsShowText(showMode_)) : juce::String();
    rebuildRows();
    rebuildCard();
    if (device_ && device_->isVisible())
        device_->refresh();
    if (bannerBefore != !bannerText_.isEmpty())
        resized();
    repaint();
}

void ChannelsView::tick(juce::uint32)
{
    if (tab_ == ChannelsTab::Device && device_ && device_->isVisible())
        device_->tickMeters(); // WS-252 (c): el medidor del nivel de escucha
    if (tab_ != ChannelsTab::Channels)
        return;
    for (auto& r : rowViews_)
        r->setLevel(source_.meters(r->channelId()).out.peakDb);
}

void ChannelsView::rebuildRows()
{
    const auto rows = channelsRows(source_.state());
    bool structural = rows.size() != rowViews_.size();
    while (rowViews_.size() > rows.size())
        rowViews_.pop_back();
    while (rowViews_.size() < rows.size())
    {
        auto v = std::make_unique<ChannelsRowView>();
        v->setStyle(theme(), density());
        v->onSelect = [this](ChannelId id) { selectChannel(id); };
        listContent_.addAndMakeVisible(*v);
        rowViews_.push_back(std::move(v));
    }
    for (std::size_t i = 0; i < rows.size(); ++i)
        rowViews_[i]->setRow(rows[i], rows[i].id == selected_);
    if (structural)
        layoutList();
}

void ChannelsView::rebuildCard()
{
    const auto& st = source_.state();
    addChannelPlan_ = planAdd(st, false);
    addBusPlan_ = planAdd(st, true);
    setClippedAlpha(addChannel_, addChannelPlan_.allowed() ? 1.0f : kDimmed);
    setClippedAlpha(addBus_, addBusPlan_.allowed() ? 1.0f : kDimmed);
    addInfoText_ = addChannelPlan_.allowed() ? juce::String() : fromStd(addChannelPlan_.reason);

    const auto* ch = selectedView();
    hasCard_ = ch != nullptr;
    for (auto* w : std::initializer_list<juce::Component*>{&rename_, &customColour_, &trimDown_, &trimUp_, &trimReset_,
                                                           &mute_, &solo_, &openChain_, &moveUp_, &moveDown_, &remove_,
                                                           &inputSelect_, &outputSelect_})
        w->setVisible(hasCard_);
    for (auto& s : swatches_)
        s->setVisible(hasCard_);
    if (!hasCard_)
    {
        customSwatch_.setVisible(false);
        cardTitle_ = {};
        inputOptions_.clear();
        outputOptions_.clear();
        goesTo_.clear();
        layoutCard();
        return;
    }
    const int index = selectedIndex();
    const auto rows = channelsRows(st);
    cardRow_ = rows[static_cast<std::size_t>(index)];
    cardTitle_ = utf8(ch->bus ? "Bus " : "Canal ") + juce::String(index + 1) + utf8(" · ") + fromStd(ch->name);

    rename_.setTitle(utf8("Renombrar ") + fromStd(ch->name));

    // Color: los 12 del tema y, si el guardado no está entre ellos, «personalizado» (se conserva tal cual).
    const auto choice = classifyColour(ch->colourArgb, theme().mode());
    const auto palette = channelPalette(theme().mode());
    for (std::size_t i = 0; i < swatches_.size(); ++i)
    {
        swatches_[i]->setColour(palette[i]);
        swatches_[i]->setChosen(choice.paletteIndex == static_cast<int>(i));
        setClippedAlpha(*swatches_[i], rights_.colour ? 1.0f : kDimmed);
    }
    customSwatch_.setVisible(choice.custom);
    customSwatch_.setColour(ch->colourArgb);
    customSwatch_.setChosen(choice.custom);
    customSwatch_.setTitle(utf8("Color personalizado ") + fromStd(colourHex(ch->colourArgb)) + utf8(", guardado"));

    // Trim
    setClippedAlpha(trimDown_, rights_.trim && ch->gainDb > kMinDb ? 1.0f : kDimmed);
    setClippedAlpha(trimUp_, rights_.trim && ch->gainDb < kMaxDb ? 1.0f : kDimmed);
    setClippedAlpha(trimReset_, rights_.trim && ch->gainDb != 0.0f ? 1.0f : kDimmed);

    mute_.setSelected(ch->mute);
    solo_.setSelected(ch->solo);
    setClippedAlpha(mute_, rights_.muteSolo ? 1.0f : kDimmed);
    setClippedAlpha(solo_, rights_.muteSolo ? 1.0f : kDimmed);

    // Patch (WS-144): un selector por lado con el patch actual; el menú ofrece los canales del dispositivo.
    inputOptions_ = patchOptions(st, *ch, true);
    outputOptions_ = patchOptions(st, *ch, false);
    goesTo_ = goesToEntries(st, ch->id, st.showMode); // WS-166 (a): salidas físicas, grupos y «+ Nuevo grupo…»
    if (ch->outBus.isValid() && ch->out.empty())      // saliendo sólo por un grupo, «Sin salida» no es la vigente
        for (auto& o : outputOptions_)
            o.current = false;
    // WS-196: un canal físico que el dispositivo no tiene se rotula («Ent 3 · no disponible»).
    inputSelect_.setText(fromStd(patchSelectText(*ch, true, devicePortCount(st, true))));
    outputSelect_.setText(fromStd(patchSelectText(*ch, false, devicePortCount(st, false))));
    if (ch->outBus.isValid()) // WS-166 (a): «→ 6 Batería» o «Sal 1-2 + 6 Batería»
        outputSelect_.setText(
            fromStd(ch->out.empty() ? "\xE2\x86\x92 " + groupRouteCaption(st, *ch) : groupRouteCaption(st, *ch)));
    inputSelect_.setTitle(utf8("Entrada del canal, ") + inputSelect_.text() + utf8(", abre el menú de entradas"));
    outputSelect_.setTitle(utf8("Salida del canal, ") + outputSelect_.text() + utf8(", abre el menú de salidas"));
    const auto toSelect = [](const std::vector<PatchOption>& options)
    {
        std::vector<SelectOption> out;
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            SelectOption o;
            o.id = static_cast<int>(i) + 1;
            o.text = options[i].menuText;
            o.ticked = options[i].current;
            o.disabled = options[i].listen && !options[i].current; // WS-252 (c): la escucha no es de ningún canal
            // Separadores: tras «Sin …» y entre los canales sueltos y los pares estéreo.
            o.separatorBefore = i == 1 || (i > 1 && options[i - 1].ports.size() == 1 && options[i].ports.size() == 2);
            out.push_back(std::move(o));
        }
        return out;
    };
    // WS-166 (a): el selector de Salida añade los grupos (con una línea encima) tras las salidas físicas.
    auto outputSelectOptions = toSelect(outputOptions_);
    for (std::size_t i = outputOptions_.size(); i < goesTo_.size(); ++i)
    {
        const auto& e = goesTo_[i];
        SelectOption o;
        o.id = static_cast<int>(i) + 1;
        o.text = e.text;
        if (e.dimmed &&
            !st.showMode) // sin SHOW sólo se atenúa lo que cerraría un bucle o no tiene cupo: se dice por qué
            o.text += e.kind == RouteEntry::Kind::Group ? " \xC2\xB7 cerrar\xC3\xAD"
                                                          "a un bucle"
                                                        : " \xC2\xB7 " + e.reason;
        o.ticked = e.current;
        o.disabled = e.dimmed;
        o.separatorBefore = e.separatorBefore;
        outputSelectOptions.push_back(std::move(o));
    }
    inputSelect_.setOptions(toSelect(inputOptions_));
    outputSelect_.setOptions(std::move(outputSelectOptions));
    inputSelect_.setVisible(!ch->bus && !inputOptions_.empty());
    outputSelect_.setVisible(!outputOptions_.empty());
    setClippedAlpha(inputSelect_, rights_.patch ? 1.0f : kDimmed);
    setClippedAlpha(outputSelect_, rights_.patch ? 1.0f : kDimmed);

    // Orden
    movePlan_ = planMove(st, selected_, source_.supportsChannelMove());
    setClippedAlpha(moveUp_, movePlan_.enabled() && movePlan_.canUp ? 1.0f : kDimmed);
    setClippedAlpha(moveDown_, movePlan_.enabled() && movePlan_.canDown ? 1.0f : kDimmed);

    removePlan_ = planChannelRemoval(st, selected_);
    remove_.setText(fromStd(removePlan_.actionText.empty() ? std::string("Quitar") : removePlan_.actionText));
    setClippedAlpha(remove_, removePlan_.allowed() ? 1.0f : kDimmed);
    layoutCard();
}

// ---- Distribución --------------------------------------------------------------------------------------------------

void ChannelsView::resized()
{
    const auto m = metricsFor(density());
    auto area = getLocalBounds().reduced(m.margin);
    auto header = area.removeFromTop(m.controlHeight);
    const int tabW = std::max(tabChannels_.idealWidth(), 4 * m.controlHeight);
    const int tabW2 = std::max(tabDevice_.idealWidth(), 4 * m.controlHeight);
    tabChannels_.setBounds(header.removeFromLeft(tabW));
    header.removeFromLeft(m.gap);
    tabDevice_.setBounds(header.removeFromLeft(tabW2));
    header.removeFromLeft(m.gap);
    headerArea_ = header;
    area.removeFromTop(m.gap);

    if (tab_ == ChannelsTab::Device)
    {
        bannerArea_ = {};
        if (device_)
            device_->setBounds(getLocalBounds().withTrimmedTop(area.getY() - m.gap / 2));
    }
    else
    {
        bannerArea_ = {};
        if (!bannerText_.isEmpty())
        {
            bannerArea_ = area.removeFromTop(2 * m.fontHeight + 16);
            area.removeFromTop(m.gap);
        }
        juce::Rectangle<int> left, right;
        if (area.getWidth() >= 760)
        {
            left = area.removeFromLeft(
                std::clamp(static_cast<int>(area.getWidth() * 0.34f), 16 * m.fontHeight, 26 * m.fontHeight));
            area.removeFromLeft(m.margin);
            right = area;
        }
        else
        {
            left = area.removeFromTop(static_cast<int>(area.getHeight() * 0.4f));
            area.removeFromTop(m.gap);
            right = area;
        }
        auto addRow = left.removeFromBottom(m.controlHeight);
        left.removeFromBottom(m.gap);
        addInfoArea_ = {};
        if (!addInfoText_.isEmpty())
        {
            addInfoArea_ = left.removeFromBottom(2 * lineHeightOf(m));
            left.removeFromBottom(m.gap / 2);
        }
        const int half = (addRow.getWidth() - m.gap) / 2;
        addChannel_.setBounds(addRow.removeFromLeft(half));
        addRow.removeFromLeft(m.gap);
        addBus_.setBounds(addRow);
        listArea_ = left;
        listViewport_.setBounds(left);
        cardViewport_.setBounds(right);
        layoutList();
        layoutCard();
    }
    entry_.setBounds(getLocalBounds());
    confirm_.setBounds(getLocalBounds());
}

void ChannelsView::layoutList()
{
    const auto m = metricsFor(density());
    const int w = std::max(listViewport_.getWidth() - listViewport_.getScrollBarThickness(), 160);
    const int rowH = ChannelsRowView::preferredHeight(density());
    int y = 0;
    for (auto& r : rowViews_)
    {
        r->setBounds(0, y, w, rowH);
        y += rowH;
    }
    listContent_.setSize(w, std::max(y + m.gap, listViewport_.getHeight()));
}

void ChannelsView::layoutCard()
{
    const auto m = metricsFor(density());
    const int w = std::max(cardViewport_.getWidth() - cardViewport_.getScrollBarThickness(), 240);
    const int x0 = m.gap;
    const int avail = w - 2 * m.gap;
    const int h = m.controlHeight;
    const int lineH = m.fontHeight + 12;
    labels_.clear();
    int y = m.gap;

    if (!hasCard_)
    {
        labels_.push_back(
            {{x0, y, avail, 2 * lineH}, utf8("No hay canales. Añade uno con «+ Canal»."), LabelKind::Info});
        card_.setSize(w, std::max(y + 2 * lineH + m.gap, cardViewport_.getHeight()));
        card_.repaint();
        return;
    }

    const auto heading = [&](const juce::String& text)
    {
        labels_.push_back({{x0, y, avail, h}, text, LabelKind::Heading});
        y += h + m.gap / 2;
    };
    const auto title = [&](const juce::String& text) // nombre de usuario: se pinta tal cual, sin mayúsculas
    {
        labels_.push_back({{x0, y, avail, h}, text, LabelKind::Title});
        y += h + m.gap / 2;
    };
    const auto caption = [&](const juce::String& text)
    {
        labels_.push_back({{x0, y, avail, lineH}, text, LabelKind::Caption});
        y += lineH;
    };
    const auto info = [&](const juce::String& text, LabelKind kind = LabelKind::Info, int lines = 2)
    {
        labels_.push_back({{x0, y, avail, lines * lineH}, text, kind});
        y += lines * lineH + m.gap / 2;
    };
    // Reparte componentes en filas que saltan de línea al llegar al borde.
    const auto flow = [&](const std::vector<std::pair<juce::Component*, int>>& items)
    {
        int x = x0;
        bool any = false;
        for (const auto& [comp, cw] : items)
        {
            if (!comp->isVisible())
                continue;
            if (x > x0 && x + cw > x0 + avail)
            {
                x = x0;
                y += h + m.gap;
            }
            comp->setBounds(x, y, cw, h);
            x += cw + m.gap;
            any = true;
        }
        if (any)
            y += h + m.gap;
    };

    const auto* ch = selectedView();
    title(cardTitle_);
    if (ch != nullptr && !ch->active)
        info(utf8("Fuera del límite de la edición: este canal no procesa audio."), LabelKind::Warning);

    // Nombre
    caption(utf8("Nombre"));
    {
        const int btnW = std::max(rename_.idealWidth(), 3 * h);
        labels_.push_back(
            {{x0, y, std::max(avail - btnW - m.gap, 40), h}, fromStd(ch != nullptr ? ch->name : ""), LabelKind::Value});
        rename_.setBounds(x0 + avail - btnW, y, btnW, h);
        y += h + m.gap;
    }

    // Color
    {
        const auto choice = ch != nullptr ? classifyColour(ch->colourArgb, theme().mode()) : ColourChoice{};
        juce::String text = utf8("Color");
        if (choice.none)
            text += utf8(" · sin color");
        else if (choice.custom)
            text += utf8(" · personalizado ") + fromStd(colourHex(ch->colourArgb)) + utf8(" (se conserva tal cual)");
        caption(text);
        std::vector<std::pair<juce::Component*, int>> items;
        for (auto& s : swatches_)
            items.emplace_back(s.get(), h);
        items.emplace_back(&customSwatch_, h);
        items.emplace_back(&customColour_, std::max(customColour_.idealWidth(), 3 * h));
        flow(items);
    }

    // Trim
    caption(utf8("Fader"));
    {
        const int sq = std::max(h, trimDown_.idealWidth());
        const auto valueText = fromStd(trimText(ch != nullptr ? ch->gainDb : 0.0f));
        const int valueW = textWidth(theme().monoFont(density()), fromStd(formatDbUnitText(-59.9))) + 2 * m.gap;
        int x = x0;
        trimDown_.setBounds(x, y, sq, h);
        x += sq + m.gap;
        labels_.push_back({{x, y, valueW, h}, valueText, LabelKind::Mono});
        x += valueW + m.gap;
        trimUp_.setBounds(x, y, sq, h);
        x += sq + m.gap;
        const int resetW = std::max(trimReset_.idealWidth(), 2 * h);
        trimReset_.setBounds(x, y, resetW, h);
        x += resetW;
        // WS-144: Mute y Solo en la misma fila que el trim si caben (ahorra una fila de la ficha).
        const int bw = std::max({mute_.idealWidth(), solo_.idealWidth(), 3 * h});
        if (x + 3 * m.gap + 2 * bw + m.gap <= x0 + avail)
        {
            x += 3 * m.gap;
            mute_.setBounds(x, y, bw, h);
            solo_.setBounds(x + bw + m.gap, y, bw, h);
            y += h + m.gap;
        }
        else
        {
            y += h + m.gap;
            mute_.setBounds(x0, y, bw, h);
            solo_.setBounds(x0 + bw + m.gap, y, bw, h);
            y += h + m.gap;
        }
    }

    // Patch (WS-144): un selector de Entrada y otro de Salida; el menú ofrece los canales del dispositivo.
    heading(utf8("Patch"));
    if (!rights_.patch)
        info(utf8("Bloqueado por el modo SHOW: el patch no se cambia durante el show."), LabelKind::Warning, 1);
    {
        const bool bus = ch != nullptr && ch->bus;
        const auto font = theme().uiFont(density());
        struct Side
        {
            bool input;
            SelectButton* select;
            juce::String caption;
        };
        std::vector<Side> sides;
        if (bus)
            info(fromStd(noPortsText(source_.state(), true, true)), LabelKind::Info, 1);
        else
            sides.push_back({true, &inputSelect_, utf8("Entrada")});
        sides.push_back({false, &outputSelect_, utf8("Salida")});
        const int minSel = 5 * h;
        int need = 0;
        for (const auto& side : sides)
            need +=
                textWidth(font, side.caption) + m.gap + std::max(side.select->idealSelectWidth(), minSel) + 3 * m.gap;
        const bool oneRow = need - 3 * m.gap <= avail;
        int x = x0;
        bool placed = false;
        for (const auto& side : sides)
        {
            const auto& options = side.input ? inputOptions_ : outputOptions_;
            if (options.empty())
            {
                info(fromStd(noPortsText(source_.state(), side.input, bus)), LabelKind::Info, 2);
                continue;
            }
            const int capW = textWidth(font, side.caption) + m.gap;
            const int selW =
                std::min(std::max(side.select->idealSelectWidth(), minSel), std::max(avail - capW, minSel));
            labels_.push_back({{x, y, capW, h}, side.caption, LabelKind::Caption});
            side.select->setBounds(x + capW, y, selW, h);
            placed = true;
            if (oneRow)
                x += capW + selW + 3 * m.gap;
            else
                y += h + m.gap;
        }
        if (oneRow && placed)
            y += h + m.gap;
        if (placed)
            info(utf8("Otras combinaciones: subpestaña Dispositivo."), LabelKind::Info, 1);
    }

    // Envíos
    heading(utf8("Envíos"));
    if (ch != nullptr)
    {
        for (const auto& s : ch->sends)
        {
            labels_.push_back({{x0, y, avail, lineH},
                               fromStd(s.text) + utf8(s.pre ? "  ·  pre-fader" : "  ·  post-fader"),
                               LabelKind::Value});
            y += lineH;
        }
        if (ch->sends.empty() && !ch->bus)
            info(utf8("Este canal no envía a ningún bus."), LabelKind::Info, 1);
        if (ch->bus)
        {
            std::vector<std::string> names;
            for (const auto& src : ch->sendSources)
                for (const auto& other : source_.state().channels)
                    if (other.id == src)
                        names.push_back(other.name);
            info(names.empty() ? utf8("Ningún canal envía a este bus.")
                               : utf8("Recibe envíos de: ") + fromStd(joinNames(names)) + ".",
                 LabelKind::Info, 2);
            // WS-166 (a): un grupo lista también a quién sale por él.
            if (const auto members = groupMembersText(source_.state(), ch->id); !members.empty())
                info(fromStd(members) + ".", LabelKind::Info, 2);
        }
        else if (ch->outBus.isValid()) // WS-166 (a): el canal sale por un grupo
            info(utf8("Sale por el grupo ") + fromStd(rackChannelLabel(source_.state(), ch->outBus)) + ".",
                 LabelKind::Info, 1);
    }
    {
        const int bw = std::min(std::max(openChain_.idealWidth(), 4 * h), avail);
        openChain_.setBounds(x0, y, bw, h);
        y += h + m.gap;
    }

    // Orden
    heading(utf8("Orden"));
    {
        const int bw = std::max({moveUp_.idealWidth(), moveDown_.idealWidth(), 3 * h});
        moveUp_.setBounds(x0, y, bw, h);
        moveDown_.setBounds(x0 + bw + m.gap, y, bw, h);
        y += h + m.gap;
        if (!movePlan_.enabled())
            info(fromStd(movePlan_.reason), LabelKind::Warning, 1);
    }

    // Quitar
    {
        const int bw = std::min(std::max(remove_.idealWidth(), 4 * h), avail);
        remove_.setBounds(x0, y, bw, h);
        y += h + m.gap;
        if (!removePlan_.allowed() && !removePlan_.blockReason.empty())
            info(fromStd(removePlan_.blockReason), LabelKind::Info, 2);
    }

    card_.setSize(w, std::max(y + m.gap, cardViewport_.getHeight()));
    card_.repaint();
}

// ---- Pintado -------------------------------------------------------------------------------------------------------

void ChannelsView::paintCard(juce::Graphics& g) const
{
    const auto& t = theme();
    for (const auto& label : labels_)
    {
        switch (label.kind)
        {
        case LabelKind::Title:
            g.setColour(t.textPrimary());
            g.setFont(t.uiFontAt(density(), static_cast<float>(metricsFor(density()).fontHeight) * 1.2f, true));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 1);
            g.setColour(t.outline());
            g.fillRect(label.area.getX(), label.area.getBottom() - 1, label.area.getWidth(), 1);
            break;
        case LabelKind::Heading:
            console::drawHeader(g, t, density(), label.text, label.area);
            g.setColour(t.outline());
            g.fillRect(label.area.getX(), label.area.getBottom() - 1, label.area.getWidth(), 1);
            break;
        case LabelKind::Caption:
        case LabelKind::Info:
            g.setColour(t.textSecondary());
            g.setFont(t.uiFont(density()));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft,
                             label.kind == LabelKind::Info ? 2 : 1);
            break;
        case LabelKind::Value:
            g.setColour(t.textPrimary());
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 1);
            break;
        case LabelKind::Mono:
            g.setColour(t.textPrimary());
            g.setFont(t.monoFont(density()));
            g.drawFittedText(label.text, label.area, juce::Justification::centred, 1);
            break;
        case LabelKind::Warning:
            g.setColour(t.warnText());
            g.setFont(t.uiFont(density(), true));
            g.drawFittedText(label.text, label.area, juce::Justification::centredLeft, 2);
            break;
        }
    }
}

void ChannelsView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background());
    if (tab_ == ChannelsTab::Device)
        return; // la subpestaña lleva su propia cabecera y fondo
    const float radius = t.cornerRadius();
    g.setColour(t.textSecondary());
    g.setFont(FontRegistry::instance().consoleFont(ConsoleRole::Stat, density()));
    g.drawFittedText(headerCount_, headerArea_, juce::Justification::centredRight, 1);
    if (!bannerArea_.isEmpty())
    {
        g.setColour(Theme::colour(t.palette().warning));
        g.fillRoundedRectangle(bannerArea_.toFloat(), radius);
        g.setColour(Theme::colour(t.palette().textOnAccent));
        g.setFont(t.uiFont(density(), true));
        g.drawFittedText(bannerText_, bannerArea_.reduced(spacing::s, 2), juce::Justification::centredLeft, 2);
    }
    if (!addInfoArea_.isEmpty())
    {
        g.setColour(t.textSecondary());
        g.setFont(t.uiFont(density()));
        g.drawFittedText(addInfoText_, addInfoArea_, juce::Justification::centredLeft, 2);
    }
    // Separador entre la lista y la ficha.
    g.setColour(t.outline());
    if (!listArea_.isEmpty())
        g.fillRect(listViewport_.getRight() + metricsFor(density()).margin / 2, listArea_.getY(), 1,
                   listArea_.getHeight());
}

// ---- Acciones ------------------------------------------------------------------------------------------------------

void ChannelsView::report(CommandResult result, const juce::String& okText)
{
    if (onResult)
        onResult(result, okText);
}

void ChannelsView::say(const juce::String& text, NoticeClass cls)
{
    if (onStatus)
        onStatus(text, cls);
}

void ChannelsView::runOps(const std::vector<ChannelOp>& ops)
{
    for (const auto& op : ops)
    {
        const auto result = applyChannelOp(source_, op);
        report(result, result == CommandResult::Ok ? fromStd(channelOpDoneText(op)) : juce::String());
        // WS-253 (a): «Canal creado sin entrada: el dispositivo no tiene más» no es una confirmación de lo que se hizo:
        // dice algo que la tira no explica (por qué no tiene entrada). Se ve en la línea de motivo.
        if (result == CommandResult::Ok && op.kind == ChannelOp::Kind::Add && !op.notice.empty())
            say(fromStd(op.notice), NoticeClass::GestureHint);
        if (result != CommandResult::Ok && result != CommandResult::NoChange)
        {
            pendingNewFrom_ = -1; // la orden falló: no habrá canal nuevo que seleccionar
            break;
        }
    }
    refresh();
}

void ChannelsView::selectChannel(ChannelId id)
{
    if (id == selected_)
        return;
    for (const auto& c : source_.state().channels)
        if (c.id == id)
        {
            selected_ = id;
            selectedAt_ = std::max(selectedIndex(), 0);
            scrollCardTo(0);
            refresh();
            return;
        }
}

bool ChannelsView::rename(const std::string& name)
{
    if (const auto problem = channelNameProblem(name); !problem.empty())
    {
        say(fromStd(problem), NoticeClass::CommandError);
        return false;
    }
    const auto ops = opsToRename(source_.state(), selected_, name);
    if (ops.empty())
        return false;
    runOps(ops);
    return true;
}

void ChannelsView::openEntry(const TextEntryPanel::Config& config,
                             std::function<juce::String(const juce::String&)> submit)
{
    entry_.setStyle(theme(), density());
    entry_.setBounds(getLocalBounds());
    entry_.onSubmit = [submit = std::move(submit)](const juce::String& name, const juce::String&)
    { return submit(name); };
    entry_.onCancel = [this] { entry_.close(); };
    entry_.open(config);
    entry_.toFront(false);
}

void ChannelsView::closeEntry()
{
    if (entry_.isOpen())
        entry_.close();
}

void ChannelsView::openRename()
{
    const auto* ch = selectedView();
    if (ch == nullptr)
        return;
    TextEntryPanel::Config config;
    config.title = utf8(ch->bus ? "Renombrar bus" : "Renombrar canal");
    config.nameLabel = "Nombre";
    config.initialName = fromStd(ch->name);
    config.confirmText = "Renombrar";
    openEntry(config,
              [this](const juce::String& text) -> juce::String
              {
                  const std::string name = text.toStdString();
                  if (const auto problem = channelNameProblem(name); !problem.empty())
                      return fromStd(problem);
                  const auto ops = opsToRename(source_.state(), selected_, name);
                  if (!ops.empty())
                      runOps(ops);
                  return {};
              });
}

void ChannelsView::setColour(std::uint32_t argb)
{
    const auto ops = opsToSetColour(source_.state(), selected_, argb);
    if (ops.empty())
        return;
    runOps(ops);
}

void ChannelsView::openCustomColour()
{
    const auto* ch = selectedView();
    if (ch == nullptr)
        return;
    TextEntryPanel::Config config;
    config.title = utf8("Color personalizado");
    config.summary = utf8("Escribe un color como #E0A030. Los colores guardados en la sesión no se cambian solos.");
    config.nameLabel = "Color (#RRGGBB)";
    config.initialName = ch->colourArgb != 0 ? fromStd(colourHex(ch->colourArgb)) : juce::String("#");
    config.confirmText = "Aplicar";
    openEntry(config,
              [this](const juce::String& text) -> juce::String
              {
                  const auto parsed = parseColourText(text.toStdString());
                  if (!parsed)
                      return utf8("Escribe un color como #E0A030 (seis cifras hexadecimales).");
                  setColour(*parsed);
                  return {};
              });
}

void ChannelsView::stepTrim(int steps)
{
    const auto* ch = selectedView();
    if (ch == nullptr || steps == 0)
        return;
    const auto now = juce::Time::getMillisecondCounter();
    const bool pending = trimPendingFor_ == selected_ && now - trimPendingAt_ < 1000;
    const float base = pending ? trimPending_ : ch->gainDb;
    const float next = steppedTrim(base, steps);
    const auto ops = opsToSetTrim(source_.state(), selected_, next);
    if (ops.empty())
        return; // ya está en el tope, o ya es lo que dice el motor
    trimPendingFor_ = selected_;
    trimPending_ = next;
    trimPendingAt_ = now;
    runOps(ops);
}

void ChannelsView::resetTrim()
{
    trimPendingFor_ = {};
    const auto ops = opsToResetTrim(source_.state(), selected_);
    if (!ops.empty())
        runOps(ops);
}

void ChannelsView::toggleMute()
{
    runOps(opsToToggleMute(source_.state(), selected_));
}

void ChannelsView::toggleSolo()
{
    runOps(opsToToggleSolo(source_.state(), selected_));
}

void ChannelsView::togglePort(bool input, int physical)
{
    runOps(opsToTogglePort(source_.state(), selected_, input, physical));
}

void ChannelsView::move(int delta)
{
    if (!movePlan_.enabled())
    {
        // Atenuado: el motivo se dice, no se envía nada. Con SHOW es una orden bloqueada y lo dice el motor.
        if (showMode_)
            report(CommandResult::Locked);
        else
            say(fromStd(movePlan_.reason), NoticeClass::CommandError);
        return;
    }
    const auto ops = opsToMove(source_.state(), selected_, delta);
    if (!ops.empty())
        runOps(ops);
}

void ChannelsView::addChannel(bool bus)
{
    const auto plan = planAdd(source_.state(), bus);
    if (!plan.allowed())
    {
        if (plan.block == AddBlock::ShowMode)
            report(CommandResult::Locked);
        else
            say(fromStd(plan.reason), NoticeClass::CommandError);
        return;
    }
    const auto ops = opsToAdd(source_.state(), bus);
    if (ops.empty())
        return;
    pendingNewFrom_ = static_cast<int>(source_.state().channels.size());
    runOps(ops); // con el motor real el canal llega con el delta: refresh() lo selecciona entonces
}

void ChannelsView::openPatchMenu(bool input)
{
    if (!rights_.patch)
    {
        report(CommandResult::Locked); // con SHOW el patch no se cambia: se avisa, no se abre el menú
        return;
    }
    (input ? inputSelect_ : outputSelect_).open();
}

bool ChannelsView::choosePatchOption(bool input, int optionIndex)
{
    const auto& options = input ? inputOptions_ : outputOptions_;
    // WS-166 (a): tras las salidas físicas, los grupos y «+ Nuevo grupo…» (sólo en el selector de Salida).
    if (!input && optionIndex >= static_cast<int>(options.size()) && optionIndex < static_cast<int>(goesTo_.size()))
    {
        if (!rights_.patch)
        {
            report(CommandResult::Locked);
            return true;
        }
        const auto entry = goesTo_[static_cast<std::size_t>(optionIndex)];
        if (entry.dimmed)
        {
            say(fromStd(entry.reason), NoticeClass::CommandError);
            return true;
        }
        if (entry.kind == RouteEntry::Kind::NewGroup)
            openNewGroup();
        else if (!askRouteLatency(entry,
                                  [this, channel = selected_, entry] { report(applyGoesTo(source_, channel, entry)); }))
            report(applyGoesTo(source_, selected_, entry));
        return true;
    }
    if (optionIndex < 0 || optionIndex >= static_cast<int>(options.size()))
        return false;
    if (!input && options[static_cast<std::size_t>(optionIndex)].listen) // WS-252 (c)
    {
        say(utf8("Esas salidas son de la escucha (auriculares): ning\xC3\xBAn canal sale por ellas."),
            NoticeClass::CommandError);
        return true;
    }
    // WS-166 (a): de un grupo a una salida física es UNA orden (`channel.set {out, outBus: null}`).
    if (!input)
        if (const auto* ch = selectedView(); ch != nullptr && ch->outBus.isValid())
        {
            if (!rights_.patch)
            {
                report(CommandResult::Locked);
                return true;
            }
            const auto ports = options[static_cast<std::size_t>(optionIndex)].ports;
            RouteEntry entry;
            entry.ports = ports;
            if (!askRouteLatency(entry,
                                 [this, channel = selected_, ports] { report(applyRoute(source_, channel, ports)); }))
                report(applyRoute(source_, selected_, ports));
            return true;
        }
    const auto ports = options[static_cast<std::size_t>(optionIndex)].ports;
    if (!input && rights_.patch)
    {
        RouteEntry entry; // WS-166 (b): una salida física nueva puede cambiar la latencia del grupo de salidas
        entry.ports = ports;
        if (askRouteLatency(entry,
                            [this, channel = selected_, ports]
                            {
                                if (selected_ == channel)
                                    setPatch(false, ports);
                            }))
            return true;
    }
    setPatch(input, ports);
    return true;
}

bool ChannelsView::askRouteLatency(const RouteEntry& entry, std::function<void()> apply)
{
    const auto changes = routeLatencyChanges(source_.state(), selected_, entry, channelLatencyFrom(source_));
    if (changes.empty())
        return false;
    const auto* ch = selectedView();
    pendingRouteApply_ = std::move(apply);
    confirmFor_ = selected_;
    confirm_.setStyle(theme(), density());
    confirm_.setBounds(getLocalBounds());
    confirm_.setContent(fromStd(routeLatencyWarningTitle(ch != nullptr ? ch->name : std::string())),
                        routeLatencyWarningEntries(), {metricsFor(density()).margin, headerArea_.getBottom()},
                        fromStd(routeLatencyWarningText(changes)));
    confirmOpen_ = true;
    confirm_.setVisible(true);
    confirm_.toFront(false);
    repaint();
    return true;
}

void ChannelsView::openNewGroup()
{
    const auto* ch = selectedView();
    if (ch == nullptr)
        return;
    TextEntryPanel::Config config;
    config.title = utf8("Nuevo grupo");
    config.summary = utf8("«") + fromStd(ch->name) +
                     utf8("» sale por el grupo en vez de por su salida; otros canales pueden salir por el mismo.");
    config.nameLabel = "Nombre";
    config.initialName = fromStd(proposedGroupName(source_.state()));
    config.confirmText = "Crear";
    const auto channel = selected_;
    openEntry(config,
              [this, channel](const juce::String& text) -> juce::String
              {
                  const auto problem = groupNameProblem(source_.state(), text.toStdString());
                  if (!problem.empty())
                      return fromStd(problem);
                  RouteEntry created;
                  created.kind = RouteEntry::Kind::NewGroup;
                  report(applyGoesTo(source_, channel, created, text.trim().toStdString()));
                  return {};
              });
}

void ChannelsView::setPatch(bool input, const std::vector<int>& ports)
{
    if (!rights_.patch)
    {
        report(CommandResult::Locked);
        return;
    }
    // WS-148: una elección del menú es UNA orden (`channel.set` con la lista completa del lado): el motor la aplica de
    // una vez, así que no hay paso intermedio con la unión de la entrada vieja y la nueva.
    // `force`: la fuente decide el «sin cambio» (si hay una orden en vuelo, volver a elegir el valor publicado es un
    // cambio real).
    runOps(opsToSetPatch(source_.state(), selected_, input, ports, true));
}

void ChannelsView::patchRejected(const PatchRejection& rejection)
{
    // WS-148: el motor aceptó la orden y la rechazó después. Se avisa con el canal (aunque ya no sea el seleccionado) y
    // el motivo (el texto del motor o el estándar de `describeResult`, como los demás avisos) y se redibuja el
    // desplegable con lo que de verdad está publicado.
    std::string name = toString(rejection.channel);
    for (const auto& c : source_.state().channels)
        if (c.id == rejection.channel)
            name = c.name;
    const auto reason = rejection.message.empty() ? describeResult(rejection.result) : rejection.message;
    say(fromStd("No se pudo cambiar " + std::string(rejection.input ? "la entrada" : "la salida") + " de «" + name +
                "»: " + reason),
        NoticeClass::CommandError);
    refresh();
}

std::unique_ptr<PatchMenuPreview> ChannelsView::patchMenuPreview(bool input, int maxHeight) const
{
    auto options = input ? inputOptions_ : outputOptions_;
    if (options.empty())
        return nullptr;
    if (!input) // WS-166 (a): los grupos y «+ Nuevo grupo…» también salen en el dibujo del menú
        for (std::size_t i = options.size(); i < goesTo_.size(); ++i)
        {
            PatchOption o;
            o.label = o.menuText = goesTo_[i].text;
            o.current = goesTo_[i].current;
            options.push_back(std::move(o));
        }
    auto preview = std::make_unique<PatchMenuPreview>(getLookAndFeel(), options, 160, maxHeight);
    return preview;
}

void ChannelsView::requestRemove()
{
    const auto plan = planChannelRemoval(source_.state(), selected_);
    if (!plan.allowed())
    {
        if (plan.block == RemoveBlock::ShowMode)
            report(CommandResult::Locked);
        else if (!plan.blockReason.empty())
            say(fromStd(plan.blockReason), NoticeClass::CommandError);
        return;
    }
    confirmFor_ = selected_;
    confirm_.setStyle(theme(), density());
    confirm_.setBounds(getLocalBounds());
    auto message = plan.confirmDetail.empty() ? std::string(plan.bus ? "Se quita el bus con sus envíos."
                                                                     : "Se quita el canal con su cadena de plugins.")
                                              : plan.confirmDetail;
    confirm_.setContent(fromStd(removeConfirmText(plan)), removeConfirmEntries(plan),
                        {metricsFor(density()).margin, headerArea_.getBottom()}, fromStd(message));
    confirmOpen_ = true;
    confirm_.setVisible(true);
    confirm_.toFront(false);
    repaint();
}

void ChannelsView::closeConfirm()
{
    if (!confirmOpen_)
        return;
    confirmOpen_ = false;
    pendingRouteApply_ = nullptr;
    confirm_.setVisible(false);
    repaint();
}

bool ChannelsView::confirmRemove(bool remove)
{
    if (!confirmOpen_)
        return false;
    const ChannelId target = confirmFor_;
    closeConfirm();
    if (!remove)
        return false;
    const auto& st = source_.state();
    const auto plan = planChannelRemoval(st, target);
    if (!plan.allowed())
        return false;
    const ChannelId next = channelAfterRemoval(st, target);
    const auto ops = opsToRemove(st, target);
    if (ops.empty())
        return false;
    const auto result = applyChannelOp(source_, ops.front());
    if (result == CommandResult::Ok)
    {
        if (next.isValid())
        {
            selected_ = next;
            selectedAt_ = 0;
        }
        report(result, fromStd(plan.doneText));
        refresh();
        return true;
    }
    report(result);
    return false;
}
} // namespace backlinedsp::ui
