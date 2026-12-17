#include "backlinedsp/ui/PairingPanel.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

/// Líneas que ocupa un texto de este ancho (con un margen del 12 % por las palabras que no caben y saltan de línea).
int linesFor(const std::string& text, const juce::Font& font, int width)
{
    if (text.empty() || width <= 0)
        return 0;
    const int w = juce::GlyphArrangement::getStringWidthInt(font, utf8(text));
    return w <= width ? 1 : static_cast<int>(std::ceil(static_cast<double>(w) * 1.12 / width));
}
} // namespace

PairingPanel::PairingPanel() : close_(tr("app.pairing.close")), toggle_(""), token_("")
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.pairing.title"));
    for (auto* b : {&close_, &toggle_, &token_})
        addChildComponent(*b);
    close_.setVisible(true);
    toggle_.setVisible(true);
    help::set(close_, "pairing.close"); // WS-160
    help::set(toggle_, "pairing.toggle");
    help::set(token_, "pairing.token");
    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    toggle_.onClick = [this]
    {
        if (view_.toggleEnabled && onToggleLan)
            onToggleLan(!view_.toggleOn);
    };
    token_.onClick = [this]
    {
        if (onToggleToken)
            onToggleToken();
    };
}

PairingPanel::~PairingPanel() = default;

void PairingPanel::styleChanged()
{
    for (auto* b : {&close_, &toggle_, &token_})
        b->setStyle(theme(), density());
    for (auto& b : addressButtons_)
        b->setStyle(theme(), density());
    resized();
}

void PairingPanel::rebuildAddressButtons()
{
    addressButtons_.clear(); // quita también los hijos
    // Con una sola dirección no hay nada que elegir.
    if (view_.addresses.size() < 2)
        return;
    for (std::size_t i = 0; i < view_.addresses.size(); ++i)
    {
        auto b = std::make_unique<WsButton>(utf8(view_.addresses[i]));
        help::set(*b, "pairing.address"); // WS-160
        b->setStyle(theme(), density());
        b->setSelected(i == view_.selected);
        b->onClick = [this, i]
        {
            if (onSelectAddress)
                onSelectAddress(i);
        };
        addAndMakeVisible(*b);
        addressButtons_.push_back(std::move(b));
    }
}

void PairingPanel::setView(const PairingView& view)
{
    if (view == view_ && (view.qrPayload.empty() || qr_.has_value()))
        return;
    const bool addressesChanged = view.addresses != view_.addresses || view.selected != view_.selected;
    view_ = view;

    if (view_.qrPayload != qrFor_)
    {
        qrFor_ = view_.qrPayload;
        qr_ = view_.qrPayload.empty() ? std::nullopt : encodeQr(view_.qrPayload);
    }
    toggle_.setText(view_.toggleOn ? tr("app.pairing.toggleOn") : tr("app.pairing.toggleOff"));
    toggle_.setSelected(view_.toggleOn);
    toggle_.setEnabled(view_.toggleEnabled);
    toggle_.setAlpha(view_.toggleEnabled ? 1.0f : 0.5f);
    token_.setText(utf8(view_.tokenButtonLabel));
    token_.setVisible(!view_.tokenButtonLabel.empty());
    if (addressesChanged || addressButtons_.size() != (view_.addresses.size() < 2 ? 0 : view_.addresses.size()))
        rebuildAddressButtons();
    resized();
    repaint();
}

void PairingPanel::resized()
{
    const auto m = metricsFor(density());
    const auto& th = theme();
    const auto ui = th.uiFont(density());
    const auto area = getLocalBounds();
    const int lh = m.fontHeight + 6;
    const int boxW = juce::jmin(area.getWidth() - 2 * m.margin, 800);
    const int innerW = juce::jmax(80, boxW - 2 * m.margin);
    const bool wide = boxW >= 640;
    const auto urlFont = th.monoFontAt(density(), static_cast<float>(m.fontHeight) * 1.5f);

    // Un solo recorrido que mide y, con `place`, coloca. Devuelve la altura que necesita la caja.
    const auto flow = [&](int qrSide, bool place, juce::Rectangle<int> box) -> int
    {
        int y = m.margin;
        const int x0 = box.getX() + m.margin;
        const auto at = [&](int yy, int h, int x, int w) { return juce::Rectangle<int>(x, box.getY() + yy, w, h); };
        const auto next = [&](int h) { y += h + m.gap; };

        const int closeW = juce::jmax(close_.idealWidth(), 120);
        if (place)
        {
            titleArea_ = at(y, m.controlHeight, x0, innerW - closeW - m.gap);
            close_.setBounds(at(y, m.controlHeight, x0 + innerW - closeW, closeW));
        }
        next(m.controlHeight);

        if (place)
            toggle_.setBounds(at(y, m.controlHeight, x0, juce::jmin(innerW, 560)));
        next(m.controlHeight);

        const int statusLines = linesFor(view_.status, ui, innerW);
        if (place)
            statusArea_ = at(y, statusLines * lh, x0, innerW);
        if (statusLines > 0)
            next(statusLines * lh);

        const bool hasUrl = !view_.url.empty();
        if (place)
            qrArea_ = urlArea_ = tokenArea_ = {};
        if (hasUrl)
        {
            const bool hasQr = qr_.has_value() && qrSide > 0;
            const int leftW = hasQr && wide ? qrSide + m.margin : 0;
            const int rightX = x0 + leftW;
            const int rightW = innerW - leftW;
            // Columna de texto: URL grande, direcciones y token.
            int ry = 0;
            const int urlLines = juce::jmax(1, linesFor(view_.url, urlFont, rightW));
            const int urlH = urlLines * static_cast<int>(urlFont.getHeight() + 4);
            if (place)
                urlArea_ = at(y + ry, urlH, rightX, rightW);
            ry += urlH + m.gap;
            if (!addressButtons_.empty())
            {
                int bx = 0;
                int rowY = ry;
                for (auto& b : addressButtons_)
                {
                    const int w = juce::jmax(b->idealWidth(), 120);
                    if (bx > 0 && bx + w > rightW)
                    {
                        bx = 0;
                        rowY += m.controlHeight + m.gap;
                    }
                    if (place)
                        b->setBounds(at(y + rowY, m.controlHeight, rightX + bx, w));
                    bx += w + m.gap;
                }
                ry = rowY + m.controlHeight + m.gap;
            }
            if (token_.isVisible())
            {
                const int w = juce::jmax(token_.idealWidth(), 180);
                if (place)
                    token_.setBounds(at(y + ry, m.controlHeight, rightX, w));
                ry += m.controlHeight + m.gap;
                if (!view_.tokenText.empty())
                {
                    if (place)
                        tokenArea_ = at(y + ry, lh + 4, rightX, rightW);
                    ry += lh + 4 + m.gap;
                }
            }
            int blockH = ry;
            if (hasQr)
            {
                if (wide)
                {
                    if (place)
                        qrArea_ = at(y, qrSide, x0, qrSide);
                    blockH = juce::jmax(blockH, qrSide + m.gap);
                }
                else
                {
                    // Apilado: el QR va centrado sobre el texto.
                    if (place)
                    {
                        qrArea_ = at(y, qrSide, x0 + (innerW - qrSide) / 2, qrSide);
                        urlArea_ = urlArea_.translated(0, qrSide + m.gap);
                        for (auto& b : addressButtons_)
                            b->setBounds(b->getBounds().translated(0, qrSide + m.gap));
                        if (token_.isVisible())
                            token_.setBounds(token_.getBounds().translated(0, qrSide + m.gap));
                        tokenArea_ = tokenArea_.translated(0, qrSide + m.gap);
                    }
                    blockH += qrSide + m.gap;
                }
            }
            y += blockH;
        }

        const int detailLines = linesFor(view_.detail, ui, innerW);
        if (place)
            detailArea_ = at(y, detailLines * lh, x0, innerW);
        if (detailLines > 0)
            next(detailLines * lh);

        const int warnLines = linesFor(view_.warning, ui, innerW);
        if (place)
            warningArea_ = at(y, warnLines * lh, x0, innerW);
        if (warnLines > 0)
            next(warnLines * lh);

        const int footLines = linesFor(view_.remotesText, ui, innerW) + linesFor(view_.note, ui, innerW);
        if (place)
            footArea_ = at(y, footLines * lh, x0, innerW);
        y += footLines * lh;
        return y + m.margin;
    };

    const int maxH = area.getHeight() - 2 * m.margin;
    int qrSide = qr_.has_value() ? (density() == Density::Touch ? 280 : 240) : 0;
    qrSide = juce::jmin(qrSide, innerW);
    int needed = flow(qrSide, false, {});
    while (qr_.has_value() && needed > maxH && qrSide > 140)
    {
        qrSide = juce::jmax(140, qrSide - 20);
        needed = flow(qrSide, false, {});
    }
    const int boxH = juce::jmin(needed, maxH);
    box_ = juce::Rectangle<int>(boxW, boxH).withCentre(area.getCentre());
    flow(qrSide, true, box_);
}

void PairingPanel::paint(juce::Graphics& g)
{
    g.excludeClipRegion(hole_); // WS-160 (H2): el botón PÁNICO queda sin oscurecer
    const auto& th = theme();
    const auto d = density();
    const auto m = metricsFor(d);
    const auto ui = th.uiFont(d);

    g.fillAll(console::scrim(th));
    g.setColour(th.surfaceRaised());
    g.fillRoundedRectangle(box_.toFloat(), th.cornerRadius());
    g.setColour(th.outline());
    g.drawRoundedRectangle(box_.toFloat().reduced(0.5f), th.cornerRadius(), th.hairline());

    g.setColour(th.textPrimary());
    g.setFont(th.uiFontAt(d, static_cast<float>(m.fontHeight) * 1.4f, true));
    g.drawFittedText(utf8(view_.title), titleArea_, juce::Justification::centredLeft, 1);

    g.setFont(ui);
    g.setColour(th.textPrimary());
    g.drawFittedText(utf8(view_.status), statusArea_, juce::Justification::topLeft, 6);

    if (!view_.url.empty())
    {
        g.setColour(th.textPrimary());
        g.setFont(th.monoFontAt(d, static_cast<float>(m.fontHeight) * 1.5f));
        g.drawFittedText(utf8(view_.url), urlArea_, juce::Justification::topLeft, 3);
    }
    if (!view_.tokenText.empty())
    {
        g.setColour(th.textSecondary());
        g.setFont(th.monoFont(d));
        g.drawFittedText(tr("app.pairing.token.line", {{"token", std::string_view(view_.tokenText)}}), tokenArea_,
                         juce::Justification::centredLeft, 1);
    }

    if (qr_.has_value() && !qrArea_.isEmpty())
    {
        // Negro sobre blanco con zona de silencio de 4 módulos, sea cual sea el tema: así lo leen todas las cámaras.
        constexpr int quiet = 4;
        const int modules = qr_->size + 2 * quiet;
        const int px = juce::jmax(1, qrArea_.getWidth() / modules);
        const int side = px * modules;
        const auto square = juce::Rectangle<int>(side, side).withCentre(qrArea_.getCentre());
        g.setColour(juce::Colours::white);
        g.fillRoundedRectangle(square.toFloat(), th.cornerRadius());
        g.setColour(juce::Colours::black);
        for (int y = 0; y < qr_->size; ++y)
            for (int x = 0; x < qr_->size; ++x)
                if (qr_->dark(x, y))
                    g.fillRect(square.getX() + (x + quiet) * px, square.getY() + (y + quiet) * px, px, px);
    }

    g.setColour(th.textSecondary());
    g.setFont(ui);
    g.drawFittedText(utf8(view_.detail), detailArea_, juce::Justification::topLeft, 6);

    g.setColour(th.warnText());
    g.setFont(th.uiFont(d, true));
    g.drawFittedText(utf8(view_.warning), warningArea_, juce::Justification::topLeft, 6);

    g.setColour(th.textSecondary());
    g.setFont(ui);
    g.drawFittedText(utf8(view_.remotesText + "\n" + view_.note), footArea_, juce::Justification::topLeft, 8);
}

bool PairingPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose)
            onClose();
        return true;
    }
    return true; // el panel se queda con el teclado mientras está abierto
}
} // namespace backlinedsp::ui
