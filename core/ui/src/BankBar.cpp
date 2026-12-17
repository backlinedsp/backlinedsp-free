#include "backlinedsp/ui/BankBar.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/rack/OverviewLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}
} // namespace

// ---- BankButton --------------------------------------------------------------------------------------------------

void BankButton::setIndicator(BankActivity activity, std::string glyph, bool showDot)
{
    if (activity_ == activity && glyph_ == glyph && showDot_ == showDot)
        return;
    activity_ = activity;
    glyph_ = std::move(glyph);
    showDot_ = showDot;
    repaint();
}

void BankButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto state = isSelected() ? ControlState::Selected : ControlState::Idle;
    const auto ink = t.stateText(state);
    const float radius = t.cornerRadius();

    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(t.stateFill(state));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(bounds, radius, isSelected() ? t.emphasisBorder() : t.hairline());
    if (hasKeyboardFocus(false))
        t.paintFocusRing(g, bounds, radius);

    auto area = getLocalBounds().reduced(spacing::s - 2, 0);
    // Punto de actividad a la derecha: verde = hay señal, rojo = satura (aro doble), hueco = silencio.
    if (showDot_)
    {
        const float d = static_cast<float>(std::max(8, getHeight() / 5));
        auto dot = area.removeFromRight(static_cast<int>(d) + 2).toFloat();
        dot = dot.withSizeKeepingCentre(d, d);
        g.setColour(ink);
        if (activity_ == BankActivity::Silent)
        {
            g.drawEllipse(dot.reduced(1.0f), 1.5f);
        }
        else
        {
            // Aro de la tinta del botón para que el punto se vea sobre el relleno ámbar de «seleccionado».
            g.fillEllipse(dot.expanded(1.5f));
            g.setColour(activity_ == BankActivity::Clip ? t.dangerText() : t.okText());
            g.fillEllipse(dot);
            if (activity_ == BankActivity::Clip) // el rojo no se codifica sólo por color: aro interior de la tinta
            {
                g.setColour(ink);
                g.drawEllipse(dot.reduced(d * 0.3f), 1.5f);
            }
        }
        area.removeFromRight(3);
    }
    // Marca de mute o solo (un solo símbolo) justo a la izquierda del punto.
    const auto font = t.uiFont(density(), true);
    if (!glyph_.empty())
    {
        const auto text = utf8(glyph_);
        const int w = juce::GlyphArrangement::getStringWidthInt(font, text) + 4;
        auto markArea = area.removeFromRight(w);
        g.setColour(ink);
        g.setFont(font);
        g.drawText(text, markArea, juce::Justification::centred, false);
    }
    g.setColour(ink);
    g.setFont(t.uiFont(density(), isSelected()));
    g.drawFittedText(text(), area, juce::Justification::centredLeft, 1);
}

// ---- BankBar -----------------------------------------------------------------------------------------------------

BankBar::BankBar()
{
    setTitle(tr("app.rack.bank.bar"));
    setWantsKeyboardFocus(false);
    list_.setViewedComponent(&holder_, false);
    list_.setScrollBarsShown(true, false);
    list_.setScrollBarThickness(8);
    list_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(list_);
}

BankButton* BankBar::button(const std::string& id) noexcept
{
    for (auto& b : buttons_)
        if (b->bankId() == id)
            return b.get();
    return nullptr;
}

void BankBar::setBanks(const std::vector<Bank>& banks, const std::string& selectedId)
{
    bool same = banks.size() == banks_.size();
    for (std::size_t i = 0; same && i < banks.size(); ++i)
        same = banks[i].id == banks_[i].id && banks[i].label == banks_[i].label;
    if (!same)
    {
        buttons_.clear();
        holder_.removeAllChildren();
        for (const auto& bank : banks)
        {
            auto b = std::make_unique<BankButton>(bank.id);
            b->setText(utf8(bank.label));
            b->setTitle(utf8(bank.spoken));
            b->setIndicator(BankActivity::Silent, {}, false); // el punto de «Todos» sólo sale si hay un pico retenido
            help::set(*b, bank.kind == BankKind::All ? "rack.bank-all" : "rack.bank");
            b->onClick = [this, id = bank.id]
            {
                if (onSelect)
                    onSelect(id);
            };
            b->setStyle(theme(), density());
            if (bank.kind == BankKind::All)
                addAndMakeVisible(*b);
            else
                holder_.addAndMakeVisible(*b);
            buttons_.push_back(std::move(b));
        }
    }
    banks_ = banks;
    selected_ = selectedId;
    for (auto& b : buttons_)
        b->setSelected(b->bankId() == selected_);
    rebuildLayout();
}

void BankBar::setSelected(const std::string& id)
{
    selected_ = id;
    for (auto& b : buttons_)
    {
        const bool on = b->bankId() == id;
        b->setSelected(on);
        // El nombre accesible lleva el estado; lo repone `setIndicator` en el siguiente refresco de actividad.
        if (const auto* bank = findBank(banks_, b->bankId()); bank != nullptr && bank->kind == BankKind::All)
            b->setTitle(utf8(overviewButtonName(alert_, on)));
    }
}

void BankBar::setOverviewAlert(int saturated)
{
    alert_ = saturated;
    auto* b = button("all");
    if (b == nullptr)
        return;
    b->setIndicator(saturated > 0 ? BankActivity::Clip : BankActivity::Silent, {}, saturated > 0);
    b->setTitle(utf8(overviewButtonName(saturated, selected_ == "all")));
}

bool BankBar::setIndicator(const Bank& bank, BankActivity activity, const BankMarks& marks)
{
    auto* b = button(bank.id);
    if (b == nullptr || bank.kind == BankKind::All)
        return false;
    const auto glyph = selected_ == bank.id ? std::string{} : markGlyph(marks); // el banco a la vista ya se ve
    const bool changed = b->activity() != activity || b->glyph() != glyph;
    b->setIndicator(activity, glyph, true);
    b->setTitle(
        utf8(bankAccessibleName(bank, activity, selected_ == bank.id ? BankMarks{} : marks, selected_ == bank.id)));
    return changed;
}

void BankBar::styleChanged()
{
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    rebuildLayout();
}

void BankBar::resized()
{
    rebuildLayout();
}

void BankBar::rebuildLayout()
{
    if (getWidth() <= 0 || getHeight() <= 0 || banks_.empty())
        return;
    const auto m = layoutFor(density(), currentTextScale());
    layout_ = layoutBankBar(m, getWidth(), getHeight(), banks_);
    const auto& a = layout_.listArea;
    list_.setBounds(a.x, a.y, a.w, a.h);
    list_.setScrollBarsShown(layout_.scrolls, false);
    // Con barra de desplazamiento, los botones dejan sitio a su carril.
    const int barW = layout_.scrolls ? list_.getScrollBarThickness() : 0;
    holder_.setSize(std::max(1, a.w - barW), std::max(layout_.listContentHeight, a.h));
    for (std::size_t i = 0; i < buttons_.size() && i < layout_.buttons.size(); ++i)
    {
        const auto& r = layout_.buttons[i];
        if (banks_[i].kind == BankKind::All)
            buttons_[i]->setBounds(r.x, r.y, r.w, r.h);
        else
            buttons_[i]->setBounds(r.x, r.y, std::max(1, r.w - barW), r.h);
    }
}
} // namespace backlinedsp::ui
