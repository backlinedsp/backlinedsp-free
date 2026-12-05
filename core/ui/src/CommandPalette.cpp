#include "backlinedsp/ui/CommandPalette.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}
} // namespace

// ---- Campo de búsqueda: la paleta ve las teclas antes que el editor (flechas, Intro, Esc)
// -----------------------------

class CommandPalette::SearchEditor final : public TextField
{
public:
    explicit SearchEditor(CommandPalette& owner) : owner_(owner)
    {
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (owner_.handleKey(key))
            return true;
        return TextField::keyPressed(key);
    }

private:
    CommandPalette& owner_;
};

// ---- Filas: un solo componente que pinta la lista y recibe el toque
// -----------------------------------------------------

class CommandPalette::Rows final : public juce::Component
{
public:
    explicit Rows(CommandPalette& owner) : owner_(owner)
    {
        setInterceptsMouseClicks(true, false);
    }

    void paint(juce::Graphics& g) override
    {
        const auto& th = owner_.theme();
        const auto d = owner_.density();
        const auto m = metricsFor(d);
        const int rowH = owner_.rowHeight();
        const auto& results = owner_.results_;

        if (results.empty())
        {
            g.setColour(th.textSecondary());
            g.setFont(th.uiFont(d));
            g.drawFittedText(juce::String::fromUTF8("Sin resultados"),
                             getLocalBounds().withHeight(rowH).reduced(m.margin, 0), juce::Justification::centredLeft,
                             1);
            return;
        }
        const auto clip = g.getClipBounds();
        const int first = std::max(0, clip.getY() / rowH);
        const int last = std::min(static_cast<int>(results.size()) - 1, clip.getBottom() / rowH);
        for (int i = first; i <= last; ++i)
        {
            const auto row = juce::Rectangle<int>(0, i * rowH, getWidth(), rowH);
            const bool selected = i == owner_.selected_;
            if (selected)
            {
                g.setColour(th.selection());
                g.fillRect(row);
            }
            const auto& command = results[static_cast<std::size_t>(i)];
            // WS-269: la entrada de una extensión bloqueada se pinta atenuada (el color de «desactivado» del tema, que
            // conserva el contraste AA) y su rótulo va a la derecha con la letra de la interfaz, no monoespaciada.
            // Elegida, manda el color de la selección (contraste) y el rótulo sigue diciendo por qué.
            const auto text = selected         ? th.stateText(ControlState::Selected)
                              : command.dimmed ? th.stateText(ControlState::Disabled)
                                               : th.textPrimary();
            const auto hintColour = selected         ? th.stateText(ControlState::Selected)
                                    : command.dimmed ? th.stateText(ControlState::Disabled)
                                                     : th.textSecondary();
            auto inner = row.reduced(m.margin, 0);
            if (command.hint.empty())
            {
                g.setColour(text);
                g.setFont(th.uiFont(d));
                g.drawFittedText(utf8(command.title), inner, juce::Justification::centredLeft, 1);
            }
            else if (command.dimmed)
            {
                // WS-269: el rótulo de una entrada bloqueada es texto de la interfaz, no un atajo (letra proporcional).
                const auto labelFont = th.uiFont(d);
                g.setFont(labelFont);
                const int hintW =
                    std::min(inner.getWidth() / 2,
                             juce::GlyphArrangement::getStringWidthInt(labelFont, utf8(command.hint)) + m.gap);
                const auto hintArea = inner.removeFromRight(hintW);
                g.setColour(hintColour);
                g.drawFittedText(utf8(command.hint), hintArea, juce::Justification::centredRight, 1);
                inner.removeFromRight(m.gap);
                g.setColour(text);
                g.drawFittedText(utf8(command.title), inner, juce::Justification::centredLeft, 1);
            }
            else
            {
                g.setFont(th.monoFont(d));
                const int hintW =
                    std::min(inner.getWidth() / 3,
                             juce::GlyphArrangement::getStringWidthInt(th.monoFont(d), utf8(command.hint)) + m.gap);
                const auto hintArea = inner.removeFromRight(hintW);
                g.setColour(hintColour);
                g.drawFittedText(utf8(command.hint), hintArea, juce::Justification::centredRight, 1);
                inner.removeFromRight(m.gap);
                g.setColour(text);
                g.setFont(th.uiFont(d));
                g.drawFittedText(utf8(command.title), inner, juce::Justification::centredLeft, 1);
            }
        }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        // Un toque o clic activa la fila; un arrastre (desplazar la lista con el dedo) no.
        if (!e.mouseWasClicked())
            return;
        const int index = e.y / owner_.rowHeight();
        if (index >= 0 && index < static_cast<int>(owner_.results_.size()))
            owner_.activate(index);
    }

private:
    CommandPalette& owner_;
};

// ---- CommandPalette
// -----------------------------------------------------------------------------------------------------

CommandPalette::CommandPalette()
{
    setTitle(utf8("Paleta de comandos"));
    setWantsKeyboardFocus(true);
    setLookAndFeel(&laf_);

    editor_ = std::make_unique<SearchEditor>(*this);
    editor_->setMultiLine(false);
    editor_->setReturnKeyStartsNewLine(false);
    editor_->setInputRestrictions(60);
    editor_->setTitle(utf8("Buscar comando"));
    editor_->onTextChange = [this] { refilter(); };
    help::set(*editor_, "palette.search"); // WS-160
    addAndMakeVisible(*editor_);

    rows_ = std::make_unique<Rows>(*this);
    help::set(*rows_, "palette.rows"); // WS-160
    list_.setViewedComponent(rows_.get(), false);
    list_.setScrollBarsShown(true, false);
    list_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    list_.setWantsKeyboardFocus(false);
    addAndMakeVisible(list_);
    setVisible(false);
}

CommandPalette::~CommandPalette()
{
    list_.setViewedComponent(nullptr, false);
    setLookAndFeel(nullptr);
}

juce::TextEditor& CommandPalette::searchBox() noexcept
{
    return *editor_;
}

int CommandPalette::rowHeight() const noexcept
{
    return metricsFor(density()).controlHeight;
}

juce::String CommandPalette::rowAccessibleName(int index) const
{
    if (index < 0 || index >= static_cast<int>(results_.size()))
        return {};
    const auto& command = results_[static_cast<std::size_t>(index)];
    auto name = utf8(command.title);
    if (command.dimmed && !command.hint.empty())
        name += ", " + utf8(command.hint);
    return name;
}

juce::Rectangle<int> CommandPalette::listBounds() const
{
    return list_.getBounds();
}

juce::Rectangle<int> CommandPalette::rowBounds(int index) const
{
    return juce::Rectangle<int>(list_.getX(), list_.getY() + index * rowHeight() - list_.getViewPositionY(),
                                list_.getMaximumVisibleWidth(), rowHeight());
}

void CommandPalette::styleChanged()
{
    const auto& th = theme();
    const auto d = density();
    laf_.setStyle(th, d);
    editor_->setFont(th.uiFont(d));
    editor_->applyFontToAllText(th.uiFont(d));
    editor_->setColour(juce::TextEditor::backgroundColourId, th.background());
    editor_->setColour(juce::TextEditor::textColourId, th.textPrimary());
    editor_->setColour(juce::TextEditor::outlineColourId, th.outline());
    editor_->setColour(juce::TextEditor::focusedOutlineColourId, th.focusRing());
    editor_->setColour(juce::CaretComponent::caretColourId, th.textPrimary());
    editor_->setColour(juce::TextEditor::highlightColourId, th.selection());
    editor_->setTextToShowWhenEmpty(utf8("Buscar comando…"), th.textSecondary());
    editor_->setIndents(metricsFor(d).margin, (metricsFor(d).controlHeight - metricsFor(d).fontHeight) / 2 - 2);
    resized();
    rows_->repaint();
}

void CommandPalette::open(std::vector<PaletteCommand> commands)
{
    all_ = std::move(commands);
    editor_->setText({}, false);
    refilter();
    setVisible(true);
    toFront(false);
    if (isShowing())
        editor_->grabKeyboardFocus();
}

void CommandPalette::close()
{
    if (!isVisible())
        return;
    setVisible(false);
    if (onClosed)
        onClosed();
}

void CommandPalette::setQuery(const juce::String& text)
{
    editor_->setText(text, false);
    refilter();
}

juce::String CommandPalette::query() const
{
    return editor_->getText();
}

void CommandPalette::refilter()
{
    results_ = filterPaletteCommands(all_, query().toStdString());
    selected_ = results_.empty() ? -1 : 0;
    list_.setViewPosition(0, 0);
    resized();
    repaint();
}

void CommandPalette::select(int index)
{
    if (results_.empty())
        return;
    selected_ = std::clamp(index, 0, static_cast<int>(results_.size()) - 1);
    ensureSelectionVisible();
    rows_->repaint();
}

void CommandPalette::moveSelection(int delta)
{
    if (results_.empty())
        return;
    // Da la vuelta en los extremos: con el teclado se llega a cualquier comando sin salir de la fila de teclas.
    const int n = static_cast<int>(results_.size());
    int next = selected_ + delta;
    if (std::abs(delta) == 1)
        next = ((next % n) + n) % n;
    select(next);
}

void CommandPalette::ensureSelectionVisible()
{
    if (selected_ < 0)
        return;
    const int rowH = rowHeight();
    const int top = selected_ * rowH;
    const int viewY = list_.getViewPositionY();
    const int viewH = list_.getMaximumVisibleHeight();
    if (top < viewY)
        list_.setViewPosition(0, top);
    else if (top + rowH > viewY + viewH)
        list_.setViewPosition(0, top + rowH - viewH);
}

bool CommandPalette::activate(int index)
{
    if (!isVisible() || index < 0 || index >= static_cast<int>(results_.size()))
        return false;
    const auto command = results_[static_cast<std::size_t>(index)];
    close();
    if (onChoose)
        onChoose(command);
    return true;
}

bool CommandPalette::runSelected()
{
    return activate(selected_);
}

bool CommandPalette::handleKey(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    if (key.getModifiers().isCommandDown() && !key.getModifiers().isShiftDown() &&
        (key.getKeyCode() == 'K' || key.getKeyCode() == 'k'))
    {
        close(); // Ctrl/Cmd+K otra vez la cierra
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        moveSelection(1);
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        moveSelection(-1);
        return true;
    }
    if (key == juce::KeyPress::pageDownKey)
    {
        moveSelection(maxVisibleRows);
        return true;
    }
    if (key == juce::KeyPress::pageUpKey)
    {
        moveSelection(-maxVisibleRows);
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        runSelected();
        return true;
    }
    return false;
}

bool CommandPalette::keyPressed(const juce::KeyPress& key)
{
    handleKey(key);
    return true; // abierta, la paleta se queda con el teclado
}

void CommandPalette::mouseDown(const juce::MouseEvent& e)
{
    // El velo cierra la paleta al tocar fuera de la caja; dentro de la caja no hace nada.
    if (!box_.contains(e.getPosition()))
        close();
}

void CommandPalette::layoutRows()
{
    const int rowH = rowHeight();
    const int count = std::max(1, static_cast<int>(results_.size()));
    rows_->setSize(std::max(1, list_.getMaximumVisibleWidth()), count * rowH);
}

void CommandPalette::resized()
{
    const auto m = metricsFor(density());
    const auto area = getLocalBounds();
    const int rowH = rowHeight();
    const int boxW = std::min(area.getWidth() - 2 * m.margin, 640);
    const int footerH = m.fontHeight + 8;
    const int top = std::max(m.margin, area.getHeight() / 10);
    const int chrome = 4 + m.margin + m.controlHeight + m.gap + footerH + m.margin;
    const int fit = std::max(1, (area.getHeight() - top - m.margin - chrome) / rowH);
    const int shown = std::clamp(static_cast<int>(results_.size()), 1, std::min(maxVisibleRows, fit));
    const int boxH = chrome + shown * rowH;
    box_ = juce::Rectangle<int>(std::max(0, boxW), boxH).withCentre({area.getCentreX(), top + boxH / 2});

    auto inner = box_.reduced(m.margin, 0);
    inner.removeFromTop(4 + m.margin);
    editor_->setBounds(inner.removeFromTop(m.controlHeight));
    inner.removeFromTop(m.gap);
    list_.setBounds(inner.removeFromTop(shown * rowH));
    footer_ = inner.removeFromTop(footerH);
    layoutRows();
    ensureSelectionVisible();
}

void CommandPalette::paint(juce::Graphics& g)
{
    g.excludeClipRegion(hole_); // WS-160 (H2): el botón PÁNICO queda sin oscurecer
    const auto& th = theme();
    const auto d = density();
    g.fillAll(console::scrim(th));
    g.setColour(th.surfaceRaised());
    g.fillRoundedRectangle(box_.toFloat(), th.cornerRadius());
    g.setColour(th.outline());
    g.drawRoundedRectangle(box_.toFloat().reduced(0.5f), th.cornerRadius(), th.hairline());
    g.setColour(th.textSecondary());
    g.setFont(th.uiFontAt(d, static_cast<float>(metricsFor(d).fontHeight) - 1.0f));
    g.drawFittedText(utf8("Flechas: elegir  ·  Intro: ejecutar  ·  Esc: cerrar"), footer_,
                     juce::Justification::centredLeft, 1);
}
} // namespace backlinedsp::ui
