#include "backlinedsp/ui/ChainTabs.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
int glyphSide(const LayoutMetrics& m)
{
    return std::clamp(m.ctl / 2, 18, 28);
}
} // namespace

// ---- StripButton -------------------------------------------------------------------------------------------------
void StripButton::setKind(Kind kind)
{
    kind_ = kind;
    repaint();
}

void StripButton::setTab(const PanelTab& tab, const juce::String& text)
{
    kind_ = Kind::Tab;
    help::set(*this, "plugin.tab");
    text_ = text;
    glyph_ = ws(glyphText(tab.label, {}));
    colour_ = 0;
    family_ = tab.family; // el color sale del tema activo al pintar (WS-116 b)
    current_ = tab.current;
    bypass_ = tab.shownBypass(); // WS-220 (b): el punto se pinta con el efectivo
    missing_ = tab.missing;
    inactive_ = tab.inactive;
    floating_ = tab.floating;
    // Cada estado es una plantilla completa `{name}, …` aplicada en cadena (X5): el traductor controla separador y
    // orden.
    juce::String name = ws(tab.label);
    const auto add = [&name](const char* key) { name = tr(key, {{"name", name.toStdString()}}); };
    if (tab.current)
        add("app.chain.tab.active");
    if (tab.shownBypass())
        add("app.chain.tab.bypass");
    if (tab.floating)
        add("app.chain.tab.floating");
    if (tab.missing)
        add("app.chain.tab.missing");
    setTitle(name);
    repaint();
}

void StripButton::setChannel(const PanelChannelChoice& channel, bool showName)
{
    kind_ = Kind::Channel;
    help::set(*this, "plugin.channel-tab");
    text_ = juce::String(channel.number);
    name_ = ws(channel.name);
    showName_ = showName && channel.current && !channel.name.empty();
    colour_ = channel.colourArgb;
    current_ = channel.current;
    empty_ = channel.empty;
    juce::String name = channel.name.empty() ? tr("app.chain.tab.channel", {{"n", std::to_string(channel.number)}})
                                             : tr("app.rack.strip.title",
                                                  {{"n", std::to_string(channel.number)}, {"name", channel.name}});
    const auto add = [&name](const char* key) { name = tr(key, {{"name", name.toStdString()}}); };
    if (channel.empty)
        add("app.chain.tab.channelEmpty");
    if (channel.current)
        add("app.chain.tab.channelCurrent");
    setTitle(name);
    repaint();
}

namespace
{
/// Ancho máximo del botón del canal activo con nombre: 160 px en Normal, proporcional a `ctl`.
int channelNameMaxWidth(const LayoutMetrics& m)
{
    return std::max(m.ctl, 160 * m.ctl / 44);
}
} // namespace

/// «2 · Voz principal» recortado por palabras con «…» para que quepa en `maxWidth` (ancho del texto).
juce::String StripButton::channelLabel(int maxWidth) const
{
    if (!showName_)
        return text_;
    const auto font_ = font(TypeRole::BodyStrong);
    const juce::String prefix = text_ + ws(" · ");
    juce::StringArray words;
    words.addTokens(name_, " ", "");
    words.removeEmptyStrings();
    for (int k = words.size(); k >= 1; --k)
    {
        juce::String candidate = prefix;
        for (int i = 0; i < k; ++i)
            candidate += (i > 0 ? " " : "") + words[i];
        if (k < words.size())
            candidate += ws("…");
        if (textWidth(font_, candidate) <= maxWidth)
            return candidate;
    }
    return text_;
}

int StripButton::idealWidth() const
{
    if (kind_ == Kind::Channel)
    {
        if (!showName_)
            return metrics().ctl;
        const int pad = metrics().gap + 4;
        const int full = 2 * pad + textWidth(font(TypeRole::BodyStrong), text_ + ws(" · ") + name_);
        return std::clamp(full, metrics().ctl, channelNameMaxWidth(metrics()));
    }
    const int pad = metrics().gap + 4;
    int w = 2 * pad + glyphSide(metrics()) + metrics().gap + textWidth(font(TypeRole::BodyStrong), text_);
    if (bypass_)
        w += metrics().gap + 10;
    if (floating_)
        w += metrics().gap + 16;
    return std::max(w, metrics().ctl);
}

void StripButton::activate()
{
    if (onClick)
        onClick();
}

void StripButton::mouseDown(const juce::MouseEvent&)
{
    pressed_ = true;
    repaint();
}

void StripButton::mouseUp(const juce::MouseEvent& e)
{
    const bool fire = pressed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (fire)
        activate();
}

bool StripButton::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        activate();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> StripButton::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press, [this] { activate(); }));
}

void StripButton::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(m.radiusCard);
    const float alpha = inactive_ || missing_ ? 0.6f : 1.0f;

    if (kind_ == Kind::Channel)
    {
        g.setColour(colour(current_ ? t.accent : (pressed_ ? t.surface2 : t.surface3)));
        g.fillRoundedRectangle(bounds, radius);
        if (!current_)
        {
            g.setColour(colour(t.line));
            g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
        }
        // Marca de color del canal en el borde inferior
        const auto mark = colour(colour_ != 0 ? colour_ : t.lineStrong);
        const auto bar = juce::Rectangle<float>(bounds.getX() + radius, bounds.getBottom() - 5.0f,
                                                bounds.getWidth() - 2.0f * radius, 3.0f);
        g.setColour(mark);
        g.fillRoundedRectangle(bar, 1.5f);
        g.setColour(colour(current_ ? t.onAccent : (empty_ ? t.fg3 : t.fg)));
        g.setFont(font(current_ ? TypeRole::BodyStrong : TypeRole::Body));
        g.drawText(showName_ ? channelLabel(getWidth() - 2 * (m.gap + 4)) : text_,
                   getLocalBounds().withTrimmedBottom(4), juce::Justification::centred, false);
        if (hasKeyboardFocus(false))
            paintFocusRing(g, bounds, radius);
        return;
    }

    // Pestaña
    g.setColour(colour(current_ ? t.accentTint : (pressed_ ? t.surface2 : t.surface3)).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(colour(current_ ? t.accent : t.line));
    g.drawRoundedRectangle(bounds.reduced(0.5f), radius, current_ ? 1.5f : 1.0f);
    if (current_)
    {
        const auto bar = juce::Rectangle<float>(bounds.getX() + radius, bounds.getBottom() - 4.0f,
                                                bounds.getWidth() - 2.0f * radius, 3.0f);
        g.setColour(colour(t.accent));
        g.fillRoundedRectangle(bar, 1.5f);
    }
    const int pad = m.gap + 4;
    const int side = glyphSide(m);
    const auto glyphBox =
        juce::Rectangle<float>(static_cast<float>(pad), (bounds.getHeight() - static_cast<float>(side)) * 0.5f,
                               static_cast<float>(side), static_cast<float>(side));
    g.setColour(colour(familyColour(themeMode(), family_)).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(glyphBox, 4.0f);
    g.setColour(colour(kFillInk));
    g.setFont(FontRegistry::instance().fontForEm(std::max(9.0f, std::floor(0.42f * static_cast<float>(side) + 0.5f)),
                                                 true, false));
    g.drawText(glyph_, glyphBox.toNearestInt(), juce::Justification::centred, false);

    int right = getWidth() - pad;
    if (bypass_)
    {
        const float d = 10.0f;
        g.setColour(colour(t.bypass));
        g.fillEllipse(static_cast<float>(right) - d, (bounds.getHeight() - d) * 0.5f, d, d);
        right -= static_cast<int>(d) + m.gap;
    }
    if (floating_)
    {
        const float s = 16.0f;
        drawIcon(g, Icon::OpenExternal, {static_cast<float>(right) - s, (bounds.getHeight() - s) * 0.5f, s, s},
                 colour(t.accentText));
        right -= static_cast<int>(s) + m.gap;
    }
    const int textX = pad + side + m.gap;
    g.setColour(colour(inactive_ || missing_ ? t.fg3 : t.fg));
    g.setFont(font(current_ ? TypeRole::BodyStrong : TypeRole::Body));
    g.drawText(text_, textX, 0, std::max(0, right - textX), getHeight() - (current_ ? 3 : 0),
               juce::Justification::centredLeft, true);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

// ---- ChainTabsBar ------------------------------------------------------------------------------------------------
/// Contenedor recortado de las pestañas: deja pasar el ratón a las pestañas y recorta lo que se sale por desplazar.
class ChainTabsBar::TabsClip : public juce::Component
{
public:
    TabsClip()
    {
        setInterceptsMouseClicks(false, true);
    }
    void paint(juce::Graphics&) override
    {
    }
};

/// Chip «+N» (WS-139): hay pestañas que no caben enteras. Objetivo táctil completo; abre un menú con las restantes.
class ChainTabsBar::MoreChip : public DesignComponent
{
public:
    MoreChip()
    {
        setWantsKeyboardFocus(true);
        help::set(*this, "plugin.tab-more");
    }
    void setCount(int count)
    {
        count_ = count;
        setTitle(tr("app.chain.tab.more", {{"count", count}}));
        repaint();
    }
    [[nodiscard]] int count() const noexcept
    {
        return count_;
    }
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    std::function<void()> onClick;
    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const auto bounds = getLocalBounds().toFloat();
        const float radius = static_cast<float>(metrics().radiusCard);
        g.setColour(colour(pressed_ ? t.surface2 : t.surface3));
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(colour(t.accent));
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, 1.0f);
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::BodyStrong));
        g.drawText("+" + juce::String(count_), getLocalBounds(), juce::Justification::centred, false);
        if (hasKeyboardFocus(false))
            paintFocusRing(g, bounds, radius);
    }
    void mouseDown(const juce::MouseEvent&) override
    {
        pressed_ = true;
        repaint();
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        const bool fire = pressed_ && getLocalBounds().contains(e.getPosition());
        pressed_ = false;
        repaint();
        if (fire && onClick)
            onClick();
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
        {
            if (onClick)
                onClick();
            return true;
        }
        return false;
    }

protected:
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler>(
            *this, juce::AccessibilityRole::button,
            juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                                   [this]
                                                   {
                                                       if (onClick)
                                                           onClick();
                                                   }));
    }

private:
    int count_ = 0;
    bool pressed_ = false;
};

juce::Component* ChainTabsBar::hiddenChip() noexcept
{
    return more_.get();
}

juce::PopupMenu ChainTabsBar::buildHiddenMenu() const
{
    juce::PopupMenu menu;
    for (std::size_t i = 0; i < model_.tabs.size() && i < plan_.tabs.size(); ++i)
        if (!plan_.tabs[i].visible)
            menu.addItem(static_cast<int>(i) + 1, ws(model_.tabs[i].label), true, false);
    return menu;
}

void ChainTabsBar::chooseHiddenItem(int menuId)
{
    if (menuId <= 0)
        return;
    const auto index = static_cast<std::size_t>(menuId - 1);
    if (index < model_.tabs.size() && onTab)
        onTab(model_.tabs[index].plugin);
}

bool ChainTabsBar::pressHiddenChip()
{
    if (!more_->isVisible() || !more_->onClick)
        return false;
    more_->onClick();
    return true;
}

void ChainTabsBar::showHiddenMenu()
{
    auto menu = buildHiddenMenu();
    juce::Component::SafePointer<ChainTabsBar> self(this);
    if (menuRunner)
    {
        menuRunner(std::move(menu),
                   [self](int result)
                   {
                       if (self != nullptr)
                           self->chooseHiddenItem(result);
                   });
        return;
    }
    showMenuPanicSafe(std::move(menu),
                      juce::PopupMenu::Options().withTargetComponent(more_.get()).withMinimumWidth(220),
                      [self](int result)
                      {
                          if (self != nullptr)
                              self->chooseHiddenItem(result);
                      });
}

ChainTabsBar::ChainTabsBar() : clip_(std::make_unique<TabsClip>()), more_(std::make_unique<MoreChip>())
{
    addChildComponent(*more_);
    more_->onClick = [this] { showHiddenMenu(); };
    setTitle(tr("app.chain.tabs.title"));
    addAndMakeVisible(*clip_);
    addAndMakeVisible(add_);
    add_.setIcon(Icon::Add);
    help::set(add_, "plugin.tab-add");
    add_.setAccessibleName(tr("app.chain.tabs.add"));
    add_.onClick = [this]
    {
        if (onAdd)
            onAdd();
    };
}

ChainTabsBar::~ChainTabsBar() = default;

void ChainTabsBar::styleChanged()
{
    // Las pestañas viven en un contenedor que no es DesignComponent: la base no les propaga el estilo.
    for (auto& b : tabs_)
        b->setStyle(themeMode(), density(), textScale());
    for (auto& b : channels_)
        b->setStyle(themeMode(), density(), textScale());
    layoutParts();
    repaint();
}

StripButton* ChainTabsBar::tab(int index)
{
    return index >= 0 && index < tabCount() ? tabs_[static_cast<std::size_t>(index)].get() : nullptr;
}

StripButton* ChainTabsBar::channelButton(int index)
{
    return index >= 0 && index < channelButtonCount() ? channels_[static_cast<std::size_t>(index)].get() : nullptr;
}

int ChainTabsBar::currentTabIndex() const
{
    for (std::size_t i = 0; i < model_.tabs.size(); ++i)
        if (model_.tabs[i].current)
            return static_cast<int>(i);
    return -1;
}

juce::Rectangle<int> ChainTabsBar::tabBounds(int index) const
{
    if (index < 0 || index >= static_cast<int>(plan_.tabs.size()))
        return {};
    const auto& slot = plan_.tabs[static_cast<std::size_t>(index)];
    return {tabsArea_.getX() + slot.x, tabsArea_.getY(), slot.width, tabsArea_.getHeight()};
}

void ChainTabsBar::setModel(Model model)
{
    if (model.channels == model_.channels && model.tabs == model_.tabs && model.activeTitle == model_.activeTitle &&
        model.canAdd == model_.canAdd)
        return;
    model_ = std::move(model);
    rebuild();
}

void ChainTabsBar::rebuild()
{
    const auto mode = themeMode();
    const auto dens = density();
    const auto scale = textScale();
    while (channels_.size() > model_.channels.size())
        channels_.pop_back();
    while (channels_.size() < model_.channels.size())
    {
        auto b = std::make_unique<StripButton>();
        b->setStyle(mode, dens, scale);
        addAndMakeVisible(*b);
        channels_.push_back(std::move(b));
    }
    for (std::size_t i = 0; i < channels_.size(); ++i)
    {
        const auto choice = model_.channels[i];
        channels_[i]->setChannel(choice, channelNames_);
        channels_[i]->onClick = [this, choice]
        {
            if (onChannel)
                onChannel(choice.id);
        };
    }
    while (tabs_.size() > model_.tabs.size())
        tabs_.pop_back();
    while (tabs_.size() < model_.tabs.size())
    {
        auto b = std::make_unique<StripButton>();
        b->setStyle(mode, dens, scale);
        clip_->addAndMakeVisible(*b);
        tabs_.push_back(std::move(b));
    }
    for (std::size_t i = 0; i < tabs_.size(); ++i)
    {
        const auto& tab = model_.tabs[i];
        tabs_[i]->setTab(tab, tab.current && !model_.activeTitle.empty() ? ws(model_.activeTitle) : ws(tab.label));
        const auto plugin = tab.plugin;
        tabs_[i]->onClick = [this, plugin]
        {
            if (onTab)
                onTab(plugin);
        };
    }
    add_.setEnabled(model_.canAdd);
    add_.setAlpha(model_.canAdd ? 1.0f : 0.45f);
    layoutParts();
    repaint();
}

void ChainTabsBar::setChannelNames(bool show)
{
    if (channelNames_ == show)
        return;
    channelNames_ = show;
    rebuild();
}

void ChainTabsBar::setPluginTabsVisible(bool visible)
{
    if (tabsVisible_ == visible)
        return;
    tabsVisible_ = visible;
    layoutParts();
    repaint();
}

int ChainTabsBar::tabsIdealWidth() const
{
    const auto& m = metrics();
    if (!tabsVisible_)
        return model_.activeTitle.empty() ? 0
                                          : textWidth(font(TypeRole::BodyStrong), ws(model_.activeTitle)) + 2 * m.gap;
    int w = 0;
    for (std::size_t i = 0; i < tabs_.size(); ++i)
    {
        const int ideal = tabs_[i]->idealWidth();
        w += (model_.tabs[i].current ? ideal : std::min(ideal, 6 * m.ctl)) + (i > 0 ? m.gap : 0);
    }
    return w;
}

void ChainTabsBar::resized()
{
    layoutParts();
}

void ChainTabsBar::layoutParts()
{
    const auto& m = metrics();
    auto area = getLocalBounds();
    const int ctl = m.ctl;
    const int groupGap = 2 * m.gap;

    // Selector de canal: los que quepan en un tercio del ancho, con el actual dentro.
    channelsArea_ = {};
    separator_ = {};
    for (auto& b : channels_)
        b->setBounds({});
    const int n = static_cast<int>(channels_.size());
    if (n > 0)
    {
        // WS-139: hasta la mitad del ancho (con el nombre del activo, su ancho extra se descuenta del cupo)
        int current = 0;
        for (int i = 0; i < n; ++i)
            if (model_.channels[static_cast<std::size_t>(i)].current)
                current = i;
        const int extra = channels_[static_cast<std::size_t>(current)]->idealWidth() - ctl;
        // Todos los canales si queda sitio para «+» y una pestaña mínima; si no, como mucho la mitad del ancho.
        const int allW = n * ctl + (n - 1) * m.gap + extra;
        const bool fitsAll = tabsVisible_ ? area.getWidth() - allW - groupGap - (m.gap + ctl) - 2 * ctl >= 0
                                          : area.getWidth() - allW - groupGap - 3 * ctl >= 0;
        int maxButtons =
            fitsAll ? n : std::clamp((std::max(0, area.getWidth() / 2 - extra) + m.gap) / (ctl + m.gap), 1, n);
        // Queda sitio al menos para el chip «+N» y «+» (nunca se salen de la franja)
        while (tabsVisible_ && maxButtons > 1 &&
               area.getWidth() - (maxButtons * ctl + (maxButtons - 1) * m.gap + extra) - groupGap <
                   ctl * 3 / 2 + m.gap + ctl)
            --maxButtons;
        const int first = channelWindowStart(n, current, maxButtons);
        const int shown = std::min(maxButtons, n - first);
        int selW = (shown - 1) * m.gap;
        for (int i = 0; i < shown; ++i)
            selW += channels_[static_cast<std::size_t>(first + i)]->idealWidth();
        auto sel = area.removeFromLeft(selW);
        channelsArea_ = sel;
        for (int i = 0; i < shown; ++i)
        {
            auto& b = *channels_[static_cast<std::size_t>(first + i)];
            b.setBounds(sel.removeFromLeft(b.idealWidth()));
            sel.removeFromLeft(m.gap);
        }
        separator_ = area.removeFromLeft(groupGap).withSizeKeepingCentre(1, ctl - 8);
    }

    // WS-209 (c): sin pestañas, lo que queda es el título del plugin activo (la columna de la cadena hace de pestañas)
    titleArea_ = {};
    if (!tabsVisible_)
    {
        plan_ = {};
        tabsArea_ = {};
        clip_->setBounds({});
        clip_->setVisible(false);
        more_->setVisible(false);
        add_.setVisible(false);
        for (auto& b : tabs_)
        {
            b->setVisible(false);
            b->setBounds({});
        }
        titleArea_ = area;
        return;
    }
    clip_->setVisible(true);
    // «+» al final; las pestañas ocupan lo que queda
    auto addArea = juce::Rectangle<int>();
    std::vector<int> ideal;
    for (std::size_t i = 0; i < tabs_.size(); ++i)
    {
        const int w = tabs_[i]->idealWidth();
        ideal.push_back(model_.tabs[i].current ? w : std::min(w, 6 * ctl));
    }
    const int addW = ctl;
    const int avail = std::max(0, area.getWidth() - addW - m.gap);
    // WS-139: sólo pestañas enteras; las que no caben se anuncian con el chip «+N» (objetivo táctil completo)
    const int chipW = ctl * 3 / 2;
    plan_ = planWholeTabs(ideal, avail, 2 * ctl, 10 * ctl, m.gap, std::max(0, currentTabIndex()), chipW);
    tabsArea_ = area.withWidth(avail);
    clip_->setBounds(tabsArea_);
    for (std::size_t i = 0; i < tabs_.size() && i < plan_.tabs.size(); ++i)
    {
        const bool shown = plan_.tabs[i].visible && plan_.tabs[i].width > 0;
        tabs_[i]->setVisible(shown);
        if (shown)
            tabs_[i]->setBounds(plan_.tabs[i].x, 0, plan_.tabs[i].width, tabsArea_.getHeight());
        else
            tabs_[i]->setBounds({});
    }
    int tabsEnd = plan_.contentWidth;
    more_->setVisible(plan_.hidden > 0);
    more_->setBounds({});
    if (plan_.hidden > 0)
    {
        more_->setCount(plan_.hidden);
        const bool anyShown = plan_.hidden < static_cast<int>(plan_.tabs.size());
        const int chipX = tabsArea_.getX() + (anyShown ? tabsEnd + m.gap : 0);
        more_->setBounds(chipX, area.getY(), chipW, area.getHeight());
        tabsEnd = chipX - tabsArea_.getX() + chipW;
    }
    addArea = {tabsArea_.getX() + tabsEnd + m.gap, area.getY(), addW, area.getHeight()};
    add_.setBounds(addArea);
    add_.setVisible(true);
}

void ChainTabsBar::paint(juce::Graphics& g)
{
    if (!separator_.isEmpty())
    {
        g.setColour(colour(tokens().line));
        g.fillRect(separator_);
    }
    if (!tabsVisible_ && !titleArea_.isEmpty() && !model_.activeTitle.empty())
    {
        g.setColour(colour(tokens().fg));
        g.setFont(font(TypeRole::BodyStrong));
        g.drawText(ws(model_.activeTitle), titleArea_.withTrimmedLeft(metrics().gap), juce::Justification::centredLeft,
                   true);
    }
}
} // namespace backlinedsp::ui
