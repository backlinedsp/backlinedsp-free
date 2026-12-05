#include "backlinedsp/ui/NoticePanel.h"

#include "backlinedsp/ui/rack/NoticeLogic.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

constexpr int kMaxCardWidth = 640;
constexpr int kMaxRowLines = 1000; ///< el texto va entero: ninguna fila lo corta
} // namespace

/// El contenido que se desplaza: las filas (texto pintado) y sus botones reales.
class NoticePanel::Content : public juce::Component
{
public:
    explicit Content(NoticePanel& owner) : owner_(owner)
    {
        setInterceptsMouseClicks(false, true);
    }
    void paint(juce::Graphics& g) override
    {
        owner_.paintContent(g);
    }

private:
    NoticePanel& owner_;
};

NoticePanel::NoticePanel()
{
    setVisible(false);
    setTitle(juce::String::fromUTF8("Avisos"));
    help::set(*this, "notice.panel");
    setWantsKeyboardFocus(true);
    content_ = std::make_unique<Content>(*this);
    viewport_.setViewedComponent(content_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::all);
    viewport_.setScrollBarThickness(10);
    addAndMakeVisible(viewport_);

    closeBtn_.setIcon(Icon::Close);
    closeBtn_.onClick = [this] { closePanel(); };
    copyBtn_.setNoIcon(true);
    copyBtn_.setText(juce::String::fromUTF8("Copiar"));
    copyBtn_.setAccessibleName(juce::String::fromUTF8("Copiar el listado"));
    copyBtn_.onClick = [this]
    {
        if (onCopy)
            onCopy();
    };
    doneBtn_.setNoIcon(true);
    doneBtn_.setText(juce::String::fromUTF8("Cerrar"));
    doneBtn_.setAccessibleName(juce::String::fromUTF8("Cerrar los detalles"));
    doneBtn_.onClick = [this] { closePanel(); };
    help::set(closeBtn_, "notice.close");
    help::set(copyBtn_, "notice.copy");
    help::set(doneBtn_, "notice.done");
    for (auto* b : {&closeBtn_, &copyBtn_, &doneBtn_})
        addChildComponent(*b);
    closeBtn_.setVisible(true);
}

NoticePanel::~NoticePanel() = default;

void NoticePanel::setPassHole(juce::Rectangle<int> hole)
{
    if (hole == hole_)
        return;
    hole_ = hole;
    repaint();
}

void NoticePanel::setAnchor(int topInset, int rightEdge)
{
    if (topInset == topInset_ && rightEdge == rightEdge_)
        return;
    topInset_ = topInset;
    rightEdge_ = rightEdge;
    layoutAll();
    repaint();
}

bool NoticePanel::isOpen() const noexcept
{
    // Embebida: quien la aloja (`CortesPanel`) la muestra sólo mientras su parte «Avisos» está a la vista.
    return open_ && (!embedded_ || isVisible());
}

void NoticePanel::setEmbedded(bool embedded)
{
    if (embedded_ == embedded)
        return;
    embedded_ = embedded;
    closeBtn_.setVisible(!embedded);
    if (embedded)
        setWantsKeyboardFocus(false);
    layoutAll();
    repaint();
}

void NoticePanel::showEmbedded(std::vector<NoticePanelRow> rows)
{
    kind_ = Kind::List;
    const bool wasOpen = open_;
    const auto position = viewport_.getViewPosition();
    open_ = true;
    rows_ = std::move(rows);
    copyBtn_.setVisible(false);
    doneBtn_.setVisible(false);
    rebuild();
    layoutAll(); // la visibilidad es de quien la aloja (`CortesPanel`), no de las filas
    if (wasOpen)
        viewport_.setViewPosition(position);
    repaint();
}

int NoticePanel::embeddedHeightFor(int width, int maxHeight)
{
    const auto& m = metrics();
    std::vector<RowLayout> scratch;
    int h = layoutRows(width, scratch);
    if (rows_.empty())
        h = m.ctl + 2 * m.gap;
    if (h > maxHeight)
    {
        h = layoutRows(width - viewport_.getScrollBarThickness(), scratch);
        if (rows_.empty())
            h = m.ctl + 2 * m.gap;
    }
    return std::min(h, std::max(m.ctl, maxHeight));
}

void NoticePanel::setEmptyText(const std::string& text)
{
    emptyText_ = text;
    repaint();
}

bool NoticePanel::tapOutside(juce::Point<int> where)
{
    if (embedded_)
        return false; // la cierra quien la aloja
    // WS-253 (a): tocar fuera de la lista la cierra (lo de debajo no recibe ese toque). Los detalles de la carga sólo
    // se cierran con sus botones o Esc.
    if (!open_ || !anchored() || card_.contains(where))
        return false;
    closePanel();
    return true;
}

void NoticePanel::mouseDown(const juce::MouseEvent& e)
{
    tapOutside(e.getPosition());
}

bool NoticePanel::hitTest(int x, int y)
{
    if (embedded_)
        return open_ && getLocalBounds().contains(x, y);
    return open_ && !hole_.contains(x, y);
}

void NoticePanel::open(Kind kind, const std::string& title, std::vector<NoticePanelRow> rows)
{
    kind_ = kind;
    title_ = title;
    open_ = true;
    rows_ = std::move(rows);
    setTitle(fromStd(title));
    closeBtn_.setAccessibleName(
        juce::String::fromUTF8(kind == Kind::List ? "Cerrar la lista de avisos" : "Cerrar los detalles"));
    copyBtn_.setVisible(kind == Kind::Details);
    doneBtn_.setVisible(kind == Kind::Details);
    rebuild();
    setVisible(true);
    toFront(false);
    layoutAll();
    repaint();
}

void NoticePanel::setRows(std::vector<NoticePanelRow> rows)
{
    const auto position = viewport_.getViewPosition();
    rows_ = std::move(rows);
    rebuild();
    layoutAll();
    viewport_.setViewPosition(position);
    repaint();
}

void NoticePanel::hide()
{
    open_ = false;
    setVisible(false);
}

void NoticePanel::closePanel()
{
    hide();
    if (onClose)
        onClose();
}

void NoticePanel::focusFirst()
{
    if (open_ && isShowing())
        closeBtn_.grabKeyboardFocus();
}

void NoticePanel::rebuild()
{
    for (auto* v : {&actionBtns_, &closeBtns_})
    {
        for (auto& b : *v)
        {
            if (!b)
                continue; // la fila no llevaba este botón
            b->setVisible(false);
            content_->removeChildComponent(b.get());
            retired_.push_back(std::move(b));
        }
        v->clear();
    }
    if (!retired_.empty())
        juce::MessageManager::callAsync(
            [safe = juce::Component::SafePointer<NoticePanel>(this)]
            {
                if (safe != nullptr)
                    safe->retired_.clear();
            });
    for (const auto& row : rows_)
    {
        std::unique_ptr<IconButton> action;
        if (!row.action.empty())
        {
            action = std::make_unique<IconButton>();
            action->setNoIcon(true);
            action->setText(fromStd(row.action));
            action->setAccessibleName(fromStd(row.action));
            help::set(*action, row.helpId.empty() ? "notice.action" : row.helpId);
            action->setEnabled(row.actionEnabled);
            action->onClick = [this, key = row.key]
            {
                if (onAction)
                    onAction(key);
            };
            action->setStyle(themeMode(), density(), textScale());
            content_->addAndMakeVisible(*action);
        }
        actionBtns_.push_back(std::move(action));
        std::unique_ptr<IconButton> close;
        if (row.closable)
        {
            close = std::make_unique<IconButton>();
            close->setIcon(Icon::Close);
            close->setAccessibleName(juce::String::fromUTF8("Cerrar aviso"));
            close->onClick = [this, key = row.key]
            {
                if (onCloseRow)
                    onCloseRow(key);
            };
            close->setStyle(themeMode(), density(), textScale());
            content_->addAndMakeVisible(*close);
        }
        closeBtns_.push_back(std::move(close));
    }
}

int NoticePanel::layoutRows(int width, std::vector<RowLayout>& out) const
{
    out.clear();
    const auto& m = metrics();
    const int pad = m.gap + 4;
    const auto body = font(TypeRole::Body);
    const auto strong = font(TypeRole::BodyStrong);
    const int lineH = lineOf(TypeRole::Body);
    const NoticeTextMeasure measure = [&body](const std::string& s) { return textWidth(body, fromStd(s)); };
    int labelW = 0;
    for (const auto& r : rows_)
        if (!r.label.empty())
            labelW = std::max(labelW, textWidth(strong, fromStd(r.label)));
    const int labelCol = labelW > 0 ? labelW + m.gap : 0;
    // WS-258 (D2): un fallo vigente lleva un icono ⊗ delante de la hora (no depende sólo del color). El hueco se
    // reserva en todas las filas para que las horas y los textos queden alineados, pero sólo si la lista tiene alguna:
    // sin ninguna la lista es la de siempre.
    const bool anyAlert = std::any_of(rows_.begin(), rows_.end(), [](const NoticePanelRow& r) { return r.alert; });
    const int iconSide = lineH - 2;
    const int iconCol = anyAlert ? iconSide + 4 : 0;
    int y = 0;
    for (const auto& r : rows_)
    {
        RowLayout row;
        const int actionW = r.action.empty() ? 0 : std::max(m.ctl, 2 * pad + textWidth(strong, fromStd(r.action)));
        const int closeW = r.closable ? m.ctl : 0;
        int right = width - pad;
        if (closeW > 0)
            right -= closeW + m.gap;
        if (actionW > 0)
            right -= actionW + m.gap;
        const int textX = pad + iconCol + labelCol;
        const int textW = std::max(80, right - textX);
        row.lines = wrapNoticeText(r.text, textW, kMaxRowLines, measure).lines;
        const bool buttons = actionW > 0 || closeW > 0;
        const int textH = static_cast<int>(row.lines.size()) * lineH;
        const int h = std::max(buttons ? m.ctl + 2 * m.gap : m.ctl, 2 * m.gap + textH);
        row.box = {0, y, width, h};
        row.label = {pad + iconCol, y + m.gap, labelW, lineH};
        if (r.alert)
            row.icon = {pad, y + m.gap + (lineH - iconSide) / 2, iconSide, iconSide};
        row.text = {textX, y + m.gap, textW, textH};
        int x = width - pad;
        if (closeW > 0)
        {
            x -= closeW;
            row.close = {x, y + m.gap, closeW, m.ctl};
            x -= m.gap;
        }
        if (actionW > 0)
            row.action = {x - actionW, y + m.gap, actionW, m.ctl};
        y += h;
        out.push_back(std::move(row));
    }
    return y;
}

void NoticePanel::layoutAll()
{
    if (!open_)
        return;
    const auto& m = metrics();
    const int pad = m.gap + 4;
    if (embedded_)
    {
        // Sin tarjeta ni cabecera: las filas llenan el rectángulo que da quien la aloja.
        const int w = getWidth();
        const int h = getHeight();
        const int sb = viewport_.getScrollBarThickness();
        contentH_ = layoutRows(w, layouts_);
        if (rows_.empty())
            contentH_ = m.ctl + 2 * m.gap;
        int contentW = w;
        if (contentH_ > h)
        {
            contentW = w - sb;
            contentH_ = layoutRows(contentW, layouts_);
            if (rows_.empty())
                contentH_ = m.ctl + 2 * m.gap;
        }
        card_ = getLocalBounds();
        header_ = {};
        footer_ = {};
        viewport_.setBounds(0, 0, w, h);
        content_->setSize(contentW, contentH_);
        for (std::size_t i = 0; i < layouts_.size() && i < actionBtns_.size(); ++i)
        {
            if (actionBtns_[i])
                actionBtns_[i]->setBounds(layouts_[i].action);
            if (closeBtns_[i])
                closeBtns_[i]->setBounds(layouts_[i].close);
        }
        return;
    }
    const int w = getWidth();
    const int h = getHeight();
    const int cardW = std::max(240, std::min(kMaxCardWidth, w - 2 * m.margin));
    const int headerH = m.ctl + 2 * m.gap;
    const int footerH = kind_ == Kind::Details ? m.ctl + 2 * m.gap : 0;
    const bool anchoredNow = anchored();
    const int cardTop = anchoredNow ? std::min(topInset_ + m.gap, std::max(0, h - 2 * m.ctl)) : 0;
    const int avail = anchoredNow ? std::max(m.ctl, h - cardTop - m.margin - headerH - footerH)
                                  : std::max(m.ctl, h - 2 * m.margin - headerH - footerH);
    const int sb = viewport_.getScrollBarThickness();
    contentH_ = layoutRows(cardW, layouts_);
    if (rows_.empty())
        contentH_ = m.ctl + 2 * m.gap; // el hueco del texto «sin avisos»
    int contentW = cardW;
    if (contentH_ > avail)
    {
        contentW = cardW - sb; // la barra de desplazamiento resta ancho
        contentH_ = layoutRows(contentW, layouts_);
        if (rows_.empty())
            contentH_ = m.ctl + 2 * m.gap;
    }
    const int viewH = std::min(contentH_, avail);
    const int cardH = headerH + viewH + footerH;
    if (anchoredNow)
    {
        const int right = std::clamp(rightEdge_ > 0 ? rightEdge_ : w - m.margin, cardW, w);
        card_ = {right - cardW, cardTop, cardW, cardH};
    }
    else
    {
        card_ = {(w - cardW) / 2, std::max(0, (h - cardH) / 2), cardW, cardH};
    }
    header_ = {card_.getX(), card_.getY(), cardW, headerH};
    footer_ = footerH > 0 ? juce::Rectangle<int>(card_.getX(), card_.getBottom() - footerH, cardW, footerH)
                          : juce::Rectangle<int>();
    viewport_.setBounds(card_.getX(), card_.getY() + headerH, cardW, viewH);
    content_->setSize(contentW, contentH_);
    for (std::size_t i = 0; i < layouts_.size() && i < actionBtns_.size(); ++i)
    {
        if (actionBtns_[i])
            actionBtns_[i]->setBounds(layouts_[i].action);
        if (closeBtns_[i])
            closeBtns_[i]->setBounds(layouts_[i].close);
    }
    closeBtn_.setBounds(card_.getRight() - pad / 2 - m.ctl, card_.getY() + m.gap, m.ctl, m.ctl);
    if (footerH > 0)
    {
        const auto strong = font(TypeRole::BodyStrong);
        const int doneW = std::max(m.ctl, 2 * pad + textWidth(strong, juce::String::fromUTF8("Cerrar")));
        const int copyW = std::max(m.ctl, 2 * pad + textWidth(strong, juce::String::fromUTF8("Copiar")));
        const int y = footer_.getY() + m.gap;
        doneBtn_.setBounds(card_.getRight() - pad / 2 - doneW, y, doneW, m.ctl);
        copyBtn_.setBounds(doneBtn_.getX() - m.gap - copyW, y, copyW, m.ctl);
    }
}

void NoticePanel::resized()
{
    layoutAll();
}

void NoticePanel::styleChanged()
{
    for (auto* v : {&actionBtns_, &closeBtns_})
        for (auto& b : *v)
            if (b)
                b->setStyle(themeMode(), density(), textScale());
    layoutAll();
    repaint();
}

bool NoticePanel::keyPressed(const juce::KeyPress& key)
{
    if (!open_ || embedded_)
        return false;
    if (key == juce::KeyPress::escapeKey)
    {
        closePanel();
        return true;
    }
    return false;
}

void NoticePanel::paint(juce::Graphics& g)
{
    if (!open_ || embedded_)
        return; // embebida: la tarjeta, la cabecera y el fondo son del panel que la aloja
    const auto& t = tokens();
    const auto& m = metrics();
    const int pad = m.gap + 4;
    if (!anchored()) // la lista anclada no oscurece nada: sólo los detalles de la carga llevan velo
    {
        g.saveState();
        if (!hole_.isEmpty())
            g.excludeClipRegion(hole_);
        g.fillAll(colour(t.bg).withAlpha(0.78f));
        g.restoreState();
    }
    const auto card = card_.toFloat();
    g.setColour(colour(t.surface2));
    g.fillRoundedRectangle(card, static_cast<float>(m.radiusCard));
    g.setColour(colour(t.lineStrong));
    g.drawRoundedRectangle(card.reduced(0.5f), static_cast<float>(m.radiusCard), 1.0f);
    g.setColour(colour(t.fg));
    g.setFont(font(TypeRole::Heading));
    g.drawText(fromStd(title_), header_.reduced(pad, 0).withTrimmedRight(m.ctl + m.gap),
               juce::Justification::centredLeft, true);
    g.setColour(colour(t.line));
    g.fillRect(header_.getX(), header_.getBottom() - 1, header_.getWidth(), 1);
    if (!footer_.isEmpty())
        g.fillRect(footer_.getX(), footer_.getY(), footer_.getWidth(), 1);
}

void NoticePanel::paintContent(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto body = font(TypeRole::Body);
    const auto strong = font(TypeRole::BodyStrong);
    const int lineH = lineOf(TypeRole::Body);
    if (rows_.empty() && !emptyText_.empty())
    {
        g.setColour(colour(t.fg3));
        g.setFont(body);
        const int pad = metrics().gap + 4;
        g.drawText(fromStd(emptyText_), juce::Rectangle<int>(pad, 0, content_->getWidth() - 2 * pad, contentH_),
                   juce::Justification::centredLeft, true);
    }
    for (std::size_t i = 0; i < layouts_.size() && i < rows_.size(); ++i)
    {
        const auto& l = layouts_[i];
        const auto& r = rows_[i];
        if (!l.icon.isEmpty())
            drawIcon(g, Icon::Error, l.icon.toFloat(), colour(t.dangerText));
        if (!r.label.empty())
        {
            g.setColour(colour(r.alert ? t.dangerText : (r.muted ? t.fg3 : t.accentText)));
            g.setFont(strong);
            g.drawText(fromStd(r.label), l.label.withWidth(l.label.getWidth() + 4), juce::Justification::centredLeft,
                       false);
        }
        g.setColour(colour(t.fg));
        g.setFont(body);
        for (std::size_t k = 0; k < l.lines.size(); ++k)
            g.drawText(fromStd(l.lines[k]),
                       juce::Rectangle<int>(l.text.getX(), l.text.getY() + static_cast<int>(k) * lineH,
                                            l.text.getWidth() + 4, lineH),
                       juce::Justification::centredLeft, false);
        if (i + 1 < layouts_.size())
        {
            g.setColour(colour(t.line));
            g.fillRect(0, l.box.getBottom() - 1, l.box.getWidth(), 1);
        }
    }
}

juce::Rectangle<int> NoticePanel::rowIconBounds(int i) const
{
    if (i < 0 || i >= static_cast<int>(layouts_.size()))
        return {};
    const auto icon = layouts_[static_cast<std::size_t>(i)].icon;
    return icon.isEmpty() ? icon : icon.translated(viewport_.getX(), viewport_.getY());
}

juce::Rectangle<int> NoticePanel::rowTextBounds(int i) const
{
    if (i < 0 || i >= static_cast<int>(layouts_.size()))
        return {};
    return layouts_[static_cast<std::size_t>(i)].text.translated(viewport_.getX(), viewport_.getY());
}

juce::Rectangle<int> NoticePanel::rowBounds(int i) const
{
    if (i < 0 || i >= static_cast<int>(layouts_.size()))
        return {};
    const auto box = layouts_[static_cast<std::size_t>(i)].box;
    return box.translated(viewport_.getX(), viewport_.getY());
}

std::vector<std::string> NoticePanel::rowLines(int i) const
{
    return i >= 0 && i < static_cast<int>(layouts_.size()) ? layouts_[static_cast<std::size_t>(i)].lines
                                                           : std::vector<std::string>{};
}

IconButton* NoticePanel::actionButton(int i) const
{
    return i >= 0 && i < static_cast<int>(actionBtns_.size()) ? actionBtns_[static_cast<std::size_t>(i)].get()
                                                              : nullptr;
}

IconButton* NoticePanel::rowCloseButton(int i) const
{
    return i >= 0 && i < static_cast<int>(closeBtns_.size()) ? closeBtns_[static_cast<std::size_t>(i)].get() : nullptr;
}
} // namespace backlinedsp::ui
