#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"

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

/// WS-299: textos de la insignia de SHOW (catálogo). Se miden y se pintan con la misma cadena.
juce::String badgeFullText()
{
    return tr("app.topbar.badge.full");
}

juce::String badgeMediumText()
{
    return tr("app.topbar.badge.medium");
}

/// «{nombre}: {motivo}»: nombre accesible o aviso de un botón de la franja atenuado.
juce::String blockedText(std::string_view name, const juce::String& reason)
{
    return tr("app.shell.modebar.blocked", {{"name", name}, {"reason", reason.toStdString()}});
}

/// «CPU 23 %»: el valor ya sale con el estilo numérico del idioma.
juce::String cpuLabel(double fraction)
{
    const auto value = formatPercentText(fraction);
    return tr("app.topbar.cpu", {{"value", std::string_view(value)}});
}

/// Pastilla del chip de cambios: ancho del texto más 8 px a cada lado.
int chipPillWidth(int textWidth)
{
    return textWidth + 16;
}

int iconSideFor(int ctl)
{
    return std::clamp(ctl / 2, 16, 24);
}

/// Una coma decimal como en el resto de la v2.
juce::String oneDecimal(double value)
{
    return juce::String::fromUTF8(formatNumberText(value, 1).c_str()); // WS-140
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// SnapshotBlock
// ---------------------------------------------------------------------------------------------------------------------
void SnapshotBlock::setContent(const Content& content)
{
    content_ = content;
    updateTitle();
    repaint();
}

void SnapshotBlock::setVisibleParts(bool showNext, bool showChip, bool numberOnly)
{
    if (showNext_ == showNext && showChip_ == showChip && numberOnly_ == numberOnly)
        return;
    showNext_ = showNext;
    showChip_ = showChip;
    numberOnly_ = numberOnly;
    repaint();
}

void SnapshotBlock::updateTitle()
{
    // El nombre accesible lleva siempre el nombre completo aunque la barra estrecha sólo enseñe el número.
    const auto name = content_.name.toStdString();
    const auto next = content_.next.toStdString();
    const auto chip = content_.chip.toStdString();
    const bool hasNext = content_.next.isNotEmpty();
    const bool hasChip = content_.chip.isNotEmpty();
    if (hasNext && hasChip)
        setTitle(tr("app.topbar.cue.a11yNextChip", {{"name", name}, {"next", next}, {"chip", chip}}));
    else if (hasNext)
        setTitle(tr("app.topbar.cue.a11yNext", {{"name", name}, {"next", next}}));
    else if (hasChip)
        setTitle(tr("app.topbar.cue.a11yChip", {{"name", name}, {"chip", chip}}));
    else
        setTitle(tr("app.topbar.cue.a11y", {{"name", name}}));
}

void SnapshotBlock::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& m = metrics();
    const auto bounds = getLocalBounds().toFloat();
    if (pressed_)
    {
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(bounds, static_cast<float>(m.radiusCard));
    }

    // Muestra de color: 6 px de ancho y `ctl` - 16 de alto. Sin color propio se pinta el contorno.
    const int swatchH = std::max(8, m.ctl - 16);
    const juce::Rectangle<float> swatch(0.0f, (bounds.getHeight() - static_cast<float>(swatchH)) * 0.5f, 6.0f,
                                        static_cast<float>(swatchH));
    if (content_.colourArgb != 0)
    {
        g.setColour(colour(content_.colourArgb));
        g.fillRoundedRectangle(swatch, 2.0f);
    }
    else if (content_.hasCue) // sin cue no hay muestra: ni siquiera el contorno
    {
        g.setColour(colour(t.lineStrong));
        g.drawRoundedRectangle(swatch.reduced(0.5f), 2.0f, 1.0f);
    }

    const bool chip = showChip_ && !numberOnly_ && content_.chip.isNotEmpty();
    const auto captionFont = font(TypeRole::Caption);
    const int chipW = chip ? chipPillWidth(textWidth(captionFont, content_.chip)) : 0;
    auto area = getLocalBounds();
    area.removeFromLeft(6 + 8);
    if (chip)
    {
        auto pill = area.removeFromRight(chipW);
        area.removeFromRight(m.gap);
        const int ph = lineOf(TypeRole::Caption) + 6;
        const auto box = pill.withSizeKeepingCentre(pill.getWidth(), ph).toFloat();
        g.setColour(colour(t.surface3));
        g.fillRoundedRectangle(box, box.getHeight() * 0.5f);
        g.setColour(colour(t.fg2));
        g.setFont(captionFont);
        g.drawText(content_.chip, box.toNearestInt(), juce::Justification::centred, true);
    }

    const bool twoLines = showNext_ && !numberOnly_ && content_.next.isNotEmpty();
    const int nameLine = lineOf(TypeRole::Title);
    const int nextLine = lineOf(TypeRole::Caption);
    const int total = nameLine + (twoLines ? nextLine : 0);
    auto text = area.withSizeKeepingCentre(area.getWidth(), total);
    g.setColour(colour(t.fg));
    g.setFont(consoleFont(ConsoleRole::CueTitle));
    g.drawText(numberOnly_ ? content_.number : content_.name, text.removeFromTop(nameLine),
               juce::Justification::centredLeft, true);
    if (twoLines)
    {
        g.setColour(colour(t.fg3));
        g.setFont(captionFont);
        g.drawText(content_.next, text, juce::Justification::centredLeft, true);
    }
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, static_cast<float>(m.radiusCard));
}

void SnapshotBlock::mouseDown(const juce::MouseEvent&)
{
    pressed_ = true;
    repaint();
}

void SnapshotBlock::mouseUp(const juce::MouseEvent& e)
{
    const bool fire = pressed_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    repaint();
    if (fire && onClick)
        onClick();
}

bool SnapshotBlock::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onClick)
            onClick();
        return true;
    }
    return false;
}

std::unique_ptr<juce::AccessibilityHandler> SnapshotBlock::createAccessibilityHandler()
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

// ---------------------------------------------------------------------------------------------------------------------
// RackTopBar
// ---------------------------------------------------------------------------------------------------------------------
RackTopBar::RackTopBar()
    : show_(tr("app.topbar.show.button"), true, tr("app.topbar.show.a11y")),
      panic_(tr("app.topbar.panic.button"), false, tr("app.topbar.panic.a11yOff"))
{
    prev_.setIcon(Icon::ChevronLeft);
    prev_.setAccessibleName(tr("app.topbar.cue.previous"));
    next_.setIcon(Icon::ChevronRight);
    next_.setAccessibleName(tr("app.topbar.cue.next"));
    addAndMakeVisible(prev_);
    addAndMakeVisible(next_);
    addAndMakeVisible(block_);
    addAndMakeVisible(show_);
    addAndMakeVisible(panic_);
    addChildComponent(statusZone_);
    addChildComponent(cuts_);
    help::set(cuts_, "topbar.xruns"); // WS-253 (a), ronda 4: el mismo indicador lleva cortes y avisos
    cuts_.onClick = [this]
    {
        if (onCuts)
            onCuts();
    };
    addChildComponent(solo_); // WS-252 (c): sólo se ve con algún solo puesto
    solo_.onClick = [this]
    {
        if (onSoloClear)
            onSoloClear(solo_.chip().channels);
    };
    help::set(prev_, "topbar.cue-prev");
    help::set(next_, "topbar.cue-next");
    help::set(block_, "topbar.cue-block");
    help::set(show_, "topbar.show");
    help::set(panic_, "topbar.panic");
    prev_.onClick = [this]
    {
        if (onSnapshotStep)
            onSnapshotStep(-1);
    };
    next_.onClick = [this]
    {
        if (onSnapshotStep)
            onSnapshotStep(+1);
    };
    // Con onLongPress, IconButton arma el temporizador de 500 ms: lo necesita la vista previa de WS-081.
    wirePreview(prev_, -1);
    wirePreview(next_, +1);
    block_.onClick = [this]
    {
        if (onSnapshotBlock)
            onSnapshotBlock();
    };
    show_.setActivateOnTap(true);
    show_.setIcon(Icon::Lock);
    show_.setArmedText(tr("app.topbar.show.armed"));
    show_.onActivate = [this]
    {
        if (onShowMode)
            onShowMode(true);
    };
    show_.onConfirmed = [this]
    {
        if (onShowMode)
            onShowMode(false);
    };
    show_.onArmed = [this]
    {
        if (onShowDisableArmed)
            onShowDisableArmed();
    };
    // WS-050 (b): un toque enciende; apagar = pulsación larga (sin doble toque).
    panic_.setActivateOnTap(true);
    panic_.setLook(ConfirmButton::Look::Panic);
    panic_.onActivate = [this]
    {
        if (onPanic)
            onPanic(true);
    };
    panic_.onConfirmed = [this]
    {
        if (onPanic)
            onPanic(false);
    };
    panic_.onArmed = [this]
    {
        if (onPanicHoldHint)
            onPanicHoldHint();
    };
    setTitle(tr("app.topbar.a11y"));
    cpuText_ = cpuLabel(0.0);
}

// WS-081: la vista previa dura mientras se mantiene pulsado (la pulsación larga no da el paso) o el ratón está encima.
// Nada depende del ratón: el dedo usa la pulsación larga.
void RackTopBar::wirePreview(IconButton& button, int delta)
{
    const int slot = delta < 0 ? 0 : 1;
    button.onLongPress = [this, delta, slot]
    {
        previewHold_[slot] = true;
        setPreview(delta, true, previewHover_[slot]);
    };
    button.onLongPressEnd = [this, delta, slot]
    {
        previewHold_[slot] = false;
        setPreview(delta, false, previewHover_[slot]);
    };
    button.onHover = [this, delta, slot](bool inside)
    {
        previewHover_[slot] = inside;
        setPreview(delta, previewHold_[slot], inside);
    };
}

void RackTopBar::setPreview(int delta, bool hold, bool hover)
{
    if (onSnapshotPreview)
        onSnapshotPreview(delta, hold || hover);
}

void RackTopBar::setPanic(const PanicInfo& panic, std::int64_t nowLocalMs)
{
    panicInfo_ = panic;
    panic_.setLatched(panic.on);
    panic_.setText(fromStd(panicButtonText(panic, nowLocalMs)));
    // El nombre accesible no lleva los segundos (cambiaría cada segundo): el lector anuncia sólo el estado.
    const auto title = panic.on ? tr("app.topbar.panic.a11yOn") : tr("app.topbar.panic.a11yOff");
    if (panic_.getTitle() != title)
        panic_.setTitle(title);
}

void RackTopBar::setAlerts(const AlertsState& state)
{
    if (state == alerts_)
        return;
    alerts_ = state;
    cuts_.setAlerts(state);
    relayout(); // el ancho del indicador depende de si hay avisos
    repaint();
}

void RackTopBar::styleChanged()
{
    const Theme theme(themeMode());
    show_.setStyle(theme, density());
    panic_.setStyle(theme, density());
    show_.setDesignStyle(themeMode(), density(), textScale());
    panic_.setDesignStyle(themeMode(), density(), textScale());
    cuts_.setStyle(themeMode(), density(), textScale()); // WS-153 (c): su ancho entra en el reparto de la barra
    solo_.setStyle(themeMode(), density(), textScale()); // WS-252 (c)
    relayout();
}

void RackTopBar::setState(const RackState& s)
{
    showName_ = fromStd(sessionLabel(shownSessionName(s.showName, s.sessionPath),
                                     s.sessionDirty)); // WS-249 (b): con el punto «●» si hay cambios
    rateText_ = fromStd(rateText(s));
    xruns_ = static_cast<int>(std::min<std::uint64_t>(s.io.xruns, 999999));
    // WS-153 (c): con el audio cerrado y sin cortes no hay medida y el contador no se pinta («sin dato de audio»).
    cutsVisible_ = s.io.engine != EngineState::Closed || s.io.xruns > 0;
    cuts_.setCutsVisible(cutsVisible_);
    auto summary = s.io.cuts;
    summary.total = s.io.xruns; // un único número: `io.xruns` (en un motor anterior es lo único que hay)
    cuts_.setSummary(summary, clockNow());
    canPrev_ = s.activeSnapshotIndex > 0;
    canNext_ = s.activeSnapshotIndex >= 0 && s.activeSnapshotIndex + 1 < static_cast<int>(s.snapshots.size());
    // WS-081: cuántos cambios traería el snapshot siguiente (chip del bloque).
    nextChanges_ = canNext_ ? diffAgainstSnapshot(s, s.activeSnapshotIndex + 1).total : 0;
    next_.setDescription(nextChanges_ > 0 ? fromStd(changesText(nextChanges_)) : juce::String());
    // Anterior / siguiente sin destino se atenúan; el bloque sigue diciendo cuál es el actual.
    prev_.setAlpha(canPrev_ ? 1.0f : 0.45f);
    next_.setAlpha(canNext_ ? 1.0f : 0.45f);

    SnapshotBlock::Content c;
    if (s.activeSnapshotIndex >= 0 && s.activeSnapshotIndex < static_cast<int>(s.snapshots.size()))
    {
        const auto& sn = s.snapshots[static_cast<std::size_t>(s.activeSnapshotIndex)];
        c.number = juce::String(s.activeSnapshotIndex + 1);
        c.name = c.number + utf8(" \xc2\xb7 ") + fromStd(sn.name);
        c.colourArgb = sn.colourArgb;
    }
    else
    {
        c.number = utf8("\xe2\x80\x93");
        c.name = tr("app.topbar.cue.none");
        c.hasCue = false;
    }
    if (canNext_)
        c.next = tr("app.topbar.cue.upNext",
                    {{"name", s.snapshots[static_cast<std::size_t>(s.activeSnapshotIndex + 1)].name}});
    c.chip = nextChanges_ > 0 ? fromStd(changesText(nextChanges_)) : juce::String();
    block_.setContent(c);

    solo_.setChip(listen::soloChipOf(s)); // WS-252 (c)
    showMode_ = s.showMode;
    show_.setLatched(s.showMode);
    show_.setTitle(s.showMode ? tr("app.topbar.show.on") : tr("app.topbar.show.off"));
    relayout();
    repaint();
}

juce::String RackTopBar::cpuPartText() const
{
    return rateText_ + utf8(" \xc2\xb7 ") + cpuText_;
}

juce::String RackTopBar::xrunsText() const
{
    return fromStd(cuts::counterText(static_cast<std::uint64_t>(xruns_)));
}

juce::String RackTopBar::statusText() const
{
    auto text = cpuPartText();
    if (cutsVisible_)
        text += utf8(" \xc2\xb7 ") + xrunsText();
    return text;
}

std::int64_t RackTopBar::clockNow() const
{
    return clock_ ? clock_() : juce::Time::currentTimeMillis();
}

void RackTopBar::setClock(std::function<std::int64_t()> clock)
{
    clock_ = std::move(clock);
    tickCuts();
}

void RackTopBar::tickCuts()
{
    cuts_.tick(clockNow());
}

void RackTopBar::setCpuPercent(float cpu)
{
    const auto text = cpuLabel(static_cast<double>(cpu) / 100.0);
    if (text == cpuText_)
        return;
    cpuText_ = text;
    repaint(cpuArea_); // el ancho reservado ya cubre «CPU 100 %»: no hace falta recolocar
}

void RackTopBar::resized()
{
    relayout();
}

std::vector<juce::Rectangle<int>> RackTopBar::visibleParts() const
{
    std::vector<juce::Rectangle<int>> parts;
    const auto add = [&parts](const juce::Rectangle<int>& r)
    {
        if (!r.isEmpty())
            parts.push_back(r);
    };
    add(title_.brand);
    add(title_.name);
    add(title_.badge);
    add(prev_.getBounds());
    add(block_.getBounds());
    add(next_.getBounds());
    add(statusArea_);
    add(soloArea_);
    add(show_.getBounds());
    add(panic_.getBounds());
    return parts;
}

void RackTopBar::relayout()
{
    const auto& lm = metrics();
    const int ctl = lm.ctl;
    const auto inner = getLocalBounds().reduced(lm.margin, lm.barPad);
    if (inner.getWidth() <= 0)
        return;
    const int y = (getHeight() - ctl) / 2;
    const int x0 = inner.getX();

    const auto strong = font(TypeRole::BodyStrong);
    const auto body = font(TypeRole::Body);
    const auto caption = font(TypeRole::Caption);
    const int side = iconSideFor(ctl);
    const int em = typeToken(TypeRole::BodyStrong, density(), textScale()).emPx;
    const int maxText = 24 * em;

    TopBarMeasure m;
    m.width = inner.getWidth();
    m.gap = lm.gap;
    m.ctl = ctl;
    m.showMode = showMode_;
    m.brandW = measureBrand().total(); // WS-180 (a); WS-230 (d): el mismo origen que el dibujo
    m.nameW = textWidth(body, showName_) + 2;
    m.minNameW = 7 * metricsFor(density(), textScale()).fontHeight;
    m.badgeFull = side + 6 + textWidth(strong, badgeFullText()) + 2;
    m.badgeMedium = side + 6 + textWidth(strong, badgeMediumText()) + 2;
    // WS-258 (D3): el escalón más estrecho de la insignia es sólo el candado: el botón SHOW de la derecha ya dice la
    // palabra.
    m.badgeShort = side;
    const auto& content = block_.content();
    const auto cueFont = consoleFont(ConsoleRole::CueTitle);
    m.snapNameW = std::min(maxText, textWidth(cueFont, content.name) + 2);
    m.snapNumW = textWidth(cueFont, content.number) + 2;
    m.nextW = content.next.isEmpty() ? 0 : std::min(maxText, textWidth(caption, content.next) + 2);
    m.chipW = content.chip.isEmpty() ? 0 : chipPillWidth(textWidth(caption, content.chip));
    // El CPU reserva el ancho de «CPU 100 %» para que no baile con cada cifra.
    const int cpuW = textWidth(consoleFont(ConsoleRole::Stat), rateText_ + utf8(" \xc2\xb7 ") + cpuLabel(1.0)) + 2;
    // WS-153 (c), WS-253 (a) ronda 4 (N7 = Q): el indicador de cortes y avisos es un botón del alto de la barra (44 /
    // 56 px) y SIEMPRE está (es la entrada a la lista de avisos): sobrevive solo cuando el estado ya no cabe y se
    // acorta por niveles (`IndicatorLevel`) antes de que se recorte nada.
    const int indFull = cuts_.widthFor(IndicatorLevel::Full);
    const int indShort = cuts_.widthFor(IndicatorLevel::Short);
    const int indBadge = cuts_.widthFor(IndicatorLevel::Badge);
    m.statusW = cpuW + 2 * lm.gap + indFull;
    m.counterW = indFull;
    m.counterShortW = indShort;
    m.counterBadgeW = indBadge;
    m.showW = std::max({2 * ctl, 96, show_.idealWidthV2()});
    m.panicW = std::max(3 * ctl, 10 * em);
    m.soloW = solo_.chip().visible ? solo_.idealWidth() : 0;  // WS-252 (c): el preferido
    m.soloMinW = solo_.chip().visible ? solo_.minWidth() : 0; // WS-253 (ronda 7b): hasta dónde cede
    plan_ = planTopBar(m);
    measure_ = m;
    cuts_.setLevel(plan_.indicator);
    const int indW = plan_.indicator == IndicatorLevel::Full    ? indFull
                     : plan_.indicator == IndicatorLevel::Short ? indShort
                                                                : indBadge;

    const auto place = [&](juce::Component& c, Span s) { c.setBounds(x0 + s.x, y, s.width, ctl); };
    place(prev_, plan_.prev);
    place(next_, plan_.next);
    place(block_, plan_.block);
    place(show_, plan_.show);
    place(panic_, plan_.panic);
    block_.setVisibleParts(plan_.showNext, plan_.showNext && m.chipW > 0, plan_.numberOnly);

    statusArea_ = {};
    cpuArea_ = {};
    xrunArea_ = {};
    if (plan_.showStatus)
    {
        statusArea_ = {x0 + plan_.status.x, y, plan_.status.width, ctl};
        auto rest = statusArea_;
        xrunArea_ = rest.removeFromRight(indW);
        rest.removeFromRight(2 * lm.gap);
        cpuArea_ = rest;
    }
    else if (plan_.counterOnly)
    {
        statusArea_ = {x0 + plan_.status.x, y, plan_.status.width, ctl};
        xrunArea_ = statusArea_;
    }
    statusZone_.setBounds(cpuArea_);
    statusZone_.setVisible(!cpuArea_.isEmpty());
    cuts_.setBounds(xrunArea_);
    cuts_.setVisible(!xrunArea_.isEmpty());
    // WS-252 (c): el indicador de solo (sólo si hay algún solo puesto)
    soloArea_ =
        plan_.solo.empty() ? juce::Rectangle<int>() : juce::Rectangle<int>(x0 + plan_.solo.x, y, plan_.solo.width, ctl);
    solo_.setBounds(soloArea_);
    solo_.setVisible(!soloArea_.isEmpty());
    // Zona de título: lo que el planificador deja a la izquierda del bloque de snapshot.
    titleArea_ = {x0 + plan_.title.x, y, plan_.title.width, ctl};
    TopBarTitleInputs in;
    in.areaWidth = titleArea_.getWidth();
    in.gap = lm.gap;
    in.showMode = showMode_;
    in.brandWidth = m.brandW;
    in.nameWidth = m.nameW;
    in.minNameWidth = m.minNameW;
    in.badgeFull = m.badgeFull;
    in.badgeMedium = m.badgeMedium;
    in.badgeShort = m.badgeShort;
    const auto layout = layoutTopBarTitle(in);
    const auto placeTitle = [&](Span span)
    {
        return span.empty() ? juce::Rectangle<int>()
                            : juce::Rectangle<int>(titleArea_.getX() + span.x, titleArea_.getY(), span.width,
                                                   titleArea_.getHeight());
    };
    title_.brand = placeTitle(layout.brand);
    title_.name = plan_.showName ? placeTitle(layout.name) : juce::Rectangle<int>();
    title_.badge = placeTitle(layout.badge);
    title_.badgeText = layout.badgeText;
}

int RackTopBar::requiredWindowWidth(Density density, TextScale scale)
{
    // Barra de prueba a esa densidad y letra, tan ancha que todo cabe: de ella sólo se usan las medidas de las piezas.
    RackTopBar bar;
    bar.DesignComponent::setStyle(ThemeMode::Dark, density, scale);
    const auto& lm = bar.metrics();
    bar.setSize(8192, lm.ctl + 2 * lm.barPad);

    // Número de cue del bloque en «sólo número». El modelo no limita cuántos cues tiene un show y el número es el
    // índice + 1 (entero, sin decimales): se mide con TRES cifras del dígito más ancho («888»), que cubre un show de
    // hasta 999 cues. Con cuatro o más cifras el número crece y la barra puede quedarse corta unos píxeles (ver
    // `ws253r6b`).
    SnapshotBlock::Content cue;
    cue.number = "888";
    cue.name = "888 \xc2\xb7 Cancion";
    bar.block_.setContent(cue);

    // Los solos que lleva el indicador: el peor texto REAL de `listen::soloChipOf`. Un solo canal con un nombre de
    // `kChipChannelChars` (14) caracteres de los glifos más anchos de la fuente («W»), o varios canales con el recuento
    // más largo («99+ canales»: a partir de 100 el rótulo dice 99+); en la PA («SOLO EN LA PA», el prefijo más largo) y
    // en la escucha. Un nombre más largo se recorta con «…» a 14 caracteres en el propio rótulo.
    // El mínimo se mide con el ancho MÍNIMO del indicador (ronda 7b: el nombre cede antes que la ventana):
    // `minTopBarWidth` usa el último escalón de `planTopBar`, donde el indicador está en `soloMinW`.
    const auto chip = [](bool onListen, const std::string& tail, int count = 0)
    {
        listen::SoloChip c;
        c.visible = true;
        c.onListen = onListen;
        c.count = count == 0 ? 1 : count; // un solo canal (con nombre) o varios (sólo el recuento)
        if (count == 0)
            c.channel = tail;
        c.text = listen::chipText(onListen, c.count, c.channel); // el rótulo real, no una copia (WS-305)
        c.accessibleName = c.text;
        return c;
    };
    const std::string widestName(static_cast<std::size_t>(listen::kChipChannelChars), 'W');
    const std::vector<listen::SoloChip> chips = {listen::SoloChip{}, chip(true, widestName), chip(false, widestName),
                                                 chip(true, "", 120), chip(false, "", 120)};

    // Lo que NO entra en la sonda, a propósito: `rateText_` («48 kHz · 64 · CPU 23 %») y `showName_` (el nombre del
    // show) sólo cuentan en los escalones anchos de `planTopBar` (el estado cae en `NoStatus`, el nombre en
    // `NoShowName`); el mínimo se mide en el último escalón, donde ninguno de los dos está, así que no cambian el ancho
    // mínimo.
    int widest = 0;
    for (const bool show : {false, true})
        for (const auto& c : chips)
            for (const bool audioOpen : {false, true})
                for (const auto look : {AlertsLook::Off, AlertsLook::Amber, AlertsLook::Red})
                {
                    bar.showMode_ = show;
                    bar.show_.setLatched(show);
                    bar.solo_.setChip(c);
                    bar.cutsVisible_ = audioOpen;
                    bar.cuts_.setCutsVisible(audioOpen);
                    CutsSummary summary;
                    summary.total = audioOpen ? 7 : 0;
                    bar.cuts_.setSummary(summary, 0);
                    bar.alerts_ = AlertsState{look, look == AlertsLook::Off ? 0 : 3};
                    bar.cuts_.setAlerts(bar.alerts_);
                    bar.relayout();
                    widest = std::max(widest, minTopBarWidth(bar.measure_));
                }
    // Ancho de ventana = ancho interior de la barra + los dos márgenes laterales + un hueco de holgura.
    return widest + 2 * lm.margin + lm.gap;
}

namespace
{
/// WS-258 (D6): suelo explícito del ancho mínimo de la ventana por densidad y letra: los mínimos de la beta.27 (WS-253,
/// ronda 6). La medida de la barra (`requiredWindowWidth`) puede bajar con una barra más corta (D3); la ventana no
/// cambia de tamaño mínimo sin decisión del proyecto. Si la barra crece por encima del suelo, manda la medida.
constexpr int windowWidthFloor(Density density, TextScale scale) noexcept
{
    constexpr int table[3][3] = {{1024, 1024, 1024}, {1024, 1038, 1129}, {1180, 1188, 1308}};
    const int d = density == Density::Compact ? 0 : (density == Density::Normal ? 1 : 2);
    const int s = scale == TextScale::Normal ? 0 : (scale == TextScale::Large ? 1 : 2);
    return table[d][s];
}
} // namespace

WindowSize minimumWindowSizeFor(Density density, TextScale scale)
{
    return minimumWindowSize(
        density, std::max(RackTopBar::requiredWindowWidth(density, scale), windowWidthFloor(density, scale)));
}

RackTopBar::BrandMeasure RackTopBar::measureBrand() const
{
    const auto brandFont = consoleFont(ConsoleRole::Brand);
    return {textWidth(brandFont, juce::String(kBrandLight.data())),
            textWidth(brandFont, juce::String(kBrandDim.data()))};
}

void RackTopBar::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto& lm = metrics();
    g.fillAll(colour(t.surface));
    // Borde inferior `line`; en SHOW una franja `lock` de 3 px, para que el modo se vea (y se lea en la insignia).
    g.setColour(colour(showMode_ ? t.lock : t.line));
    g.fillRect(0, getHeight() - (showMode_ ? 3 : 1), getWidth(), showMode_ ? 3 : 1);

    if (!title_.brand.isEmpty())
    {
        // WS-230 (d): «BACKLINE» (fg) + «DSP» atenuado (fg3), sin espacio entre ambos y con la misma fuente.
        const auto brandFont = consoleFont(ConsoleRole::Brand);
        const auto bm = measureBrand();
        auto area = title_.brand;
        const auto lightArea = area.removeFromLeft(bm.light);
        g.setFont(brandFont);
        g.setColour(colour(t.fg));
        g.drawText(juce::String(kBrandLight.data()), lightArea.withWidth(bm.light + 1),
                   juce::Justification::centredLeft, false);
        g.setColour(colour(t.fg3));
        g.drawText(juce::String(kBrandDim.data()), area.withWidth(bm.dim + 1), juce::Justification::centredLeft, false);
    }
    if (!title_.name.isEmpty())
    {
        g.setColour(colour(t.fg2));
        g.setFont(font(TypeRole::Body));
        g.drawText(showName_, title_.name, juce::Justification::centredLeft, true);
    }
    if (showMode_ && !title_.badge.isEmpty())
    {
        const int side = iconSideFor(lm.ctl);
        const auto badge = title_.badge;
        drawIcon(g, Icon::Lock,
                 juce::Rectangle<float>(static_cast<float>(badge.getX()),
                                        static_cast<float>(badge.getCentreY()) - static_cast<float>(side) * 0.5f,
                                        static_cast<float>(side), static_cast<float>(side)),
                 colour(t.lockText));
        if (title_.badgeText != BadgeText::Short) // WS-258 (D3): la corta es sólo el candado
        {
            g.setColour(colour(t.lockText));
            g.setFont(font(TypeRole::BodyStrong));
            const auto text = title_.badgeText == BadgeText::Full ? badgeFullText() : badgeMediumText();
            g.drawText(text, badge.withTrimmedLeft(side + 6), juce::Justification::centredLeft, true);
        }
    }

    // Estado: «48 kHz · 64 · CPU 23 %» en fg2. El contador de cortes es un componente propio (CutsCounter).
    if (!statusArea_.isEmpty())
    {
        g.setFont(consoleFont(ConsoleRole::Stat));
        g.setColour(colour(t.fg2));
        g.drawText(cpuPartText(), cpuArea_, juce::Justification::centredRight, true);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// RackModeBar (WS-114 b)
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
Icon iconForMode(Mode m)
{
    switch (m)
    {
    case Mode::Rack:
        return Icon::Rack;
    case Mode::Chain:
        return Icon::Chain;
    case Mode::Cues:
        return Icon::Snapshots;
    case Mode::Channels:
        return Icon::Io;
    case Mode::Mapping:
        return Icon::Midi;
    }
    return Icon::Rack;
}
} // namespace

RackModeBar::RackModeBar()
{
    for (const auto mode : kModes)
    {
        auto b = std::make_unique<IconButton>();
        const auto label = utf8(modeLabel(mode));
        b->setIcon(iconForMode(mode));
        b->setTabStyle(true); // WS-180 (a): pestañas de la dirección A
        b->setAccessibleName(label);
        b->setText(label);
        b->onClick = [this, mode]
        {
            const auto& reason = blockedReason_[static_cast<std::size_t>(modeIndex(mode))];
            if (!reason.isEmpty())
            {
                if (onModeBlocked)
                    onModeBlocked(blockedText(modeLabel(mode), reason));
                return;
            }
            if (onMode)
                onMode(mode);
        };
        help::set(*b, std::string("mode.") + modeKey(mode));
        addAndMakeVisible(*b);
        modes_[static_cast<std::size_t>(modeIndex(mode))] = std::move(b);
    }
    // Canales y Mapping existen en la franja desde ya, atenuados con su motivo (bloques c y d de WS-114).
    for (const auto mode : kModes)
        if (!isModeAvailable(mode))
            setModeBlocked(mode, true, utf8(modeUnavailableReason(mode).c_str()));
    settings_.setIcon(Icon::Settings);
    settings_.setAccessibleName(tr("app.shell.modebar.settings"));
    settings_.onClick = [this]
    {
        if (onSettings)
            onSettings();
    };
    addAndMakeVisible(settings_);
    library_.setIcon(Icon::Plugins);
    library_.setAccessibleName(tr("app.shell.modebar.library"));
    library_.onClick = [this]
    {
        if (!libraryBlockedReason_.isEmpty())
        {
            if (onModeBlocked)
                onModeBlocked(blockedText(tr("app.shell.modebar.library").toStdString(), libraryBlockedReason_));
            return;
        }
        if (onLibrary)
            onLibrary();
    };
    addAndMakeVisible(library_);
    palette_.setIcon(Icon::Palette);
    palette_.setAccessibleName(tr("app.shell.modebar.palette"));
    palette_.onClick = [this]
    {
        if (onPalette)
            onPalette();
    };
    addAndMakeVisible(palette_);
    help_.setAccessibleName(tr("app.shell.modebar.help"));
    addAndMakeVisible(help_);
    addChildComponent(counterZone_);
    addChildComponent(latencyZone_);
    addChildComponent(reasonZone_);
    help::set(settings_, "mode.settings");
    help::set(library_, "mode.library");
    help::set(palette_, "mode.palette");
    help::set(help_, "mode.help");
    setTitle(tr("app.shell.modebar.a11y"));
}

void RackModeBar::styleChanged()
{
    relayout();
}

int RackModeBar::labelledWidth(const juce::String& label) const
{
    // Misma fórmula que IconButton::idealWidth(): relleno + icono + hueco + texto en bodyStrong.
    const int ctl = metrics().ctl;
    return std::max(ctl, metrics().gap + iconSideFor(ctl) + metrics().gap / 2 +
                             textWidth(consoleFont(ConsoleRole::ModeLabel), label.toUpperCase()));
}

void RackModeBar::setState(const RackState& s)
{
    auto counter = fromStd(freeIndicatorText(s));
    counter = counter.replace(" (Free)", "");
    const auto latencyValue = oneDecimal(static_cast<double>(s.latencyMs)).toStdString();
    const juce::String latency = tr("app.shell.modebar.latency", {{"value", std::string_view(latencyValue)}});
    const bool changed = counter != counterText_ || latency != latencyText_;
    counterText_ = counter;
    latencyText_ = latency;
    // CA-b6: la biblioteca no se abre con SHOW (invariante 5): el icono sale atenuado con su motivo
    if (s.showMode != libraryBlocked())
        setLibraryBlocked(s.showMode, tr("app.shell.modebar.libraryShow"));
    if (changed)
        relayout();
    repaint();
}

void RackModeBar::setActiveMode(std::optional<Mode> mode)
{
    active_ = mode;
    for (const auto m : kModes)
        modeButton(m).setToggled(mode.has_value() && *mode == m);
}

void RackModeBar::setSettingsActive(bool active)
{
    settings_.setToggled(active);
}

void RackModeBar::setCompact(bool compact)
{
    if (compact_ == compact)
        return;
    compact_ = compact;
    relayout();
    repaint();
}

void RackModeBar::setModeBlocked(Mode mode, bool blocked, const juce::String& reason)
{
    const auto i = static_cast<std::size_t>(modeIndex(mode));
    const auto name = utf8(modeLabel(mode));
    blockedReason_[i] = blocked ? (reason.isEmpty() ? tr("app.shell.modebar.unavailable") : reason) : juce::String();
    modes_[i]->setAlpha(blocked ? 0.45f : 1.0f);
    modes_[i]->setAccessibleName(blocked ? blockedText(modeLabel(mode), blockedReason_[i]) : name);
}

void RackModeBar::setLibraryBlocked(bool blocked, const juce::String& reason)
{
    libraryBlockedReason_ =
        blocked ? (reason.isEmpty() ? tr("app.shell.modebar.libraryLocked") : reason) : juce::String();
    library_.setAlpha(blocked ? 0.45f : 1.0f);
    const auto name = tr("app.shell.modebar.library");
    library_.setAccessibleName(blocked ? blockedText(name.toStdString(), libraryBlockedReason_) : name);
}

void RackModeBar::setLibraryActive(bool active)
{
    library_.setToggled(active);
}

void RackModeBar::setReason(const juce::String& text, ReasonKind kind)
{
    if (text == reason_ && kind == reasonKind_)
        return;
    reason_ = text;
    reasonKind_ = kind;
    // El motivo ocupa el sitio del contador y la latencia: se callan mientras dura (y sus zonas de ayuda con ellos).
    counterZone_.setVisible((reason_.isEmpty() || reasonArea_.isEmpty()) && !counterArea_.isEmpty());
    latencyZone_.setVisible((reason_.isEmpty() || reasonArea_.isEmpty()) && !latencyArea_.isEmpty());
    setTitle(reason_.isEmpty() ? tr("app.shell.modebar.a11y")
                               : tr("app.shell.modebar.a11yReason", {{"reason", reason_.toStdString()}}));
    reasonZone_.setVisible(!reason_.isEmpty() && !reasonArea_.isEmpty());
    repaint();
}

void RackModeBar::resized()
{
    relayout();
}

std::vector<juce::Rectangle<int>> RackModeBar::visibleParts() const
{
    std::vector<juce::Rectangle<int>> parts;
    for (const auto& b : modes_)
        parts.push_back(b->getBounds());
    parts.push_back(palette_.getBounds());
    parts.push_back(library_.getBounds());
    parts.push_back(settings_.getBounds());
    parts.push_back(help_.getBounds());
    if (reasonArea().isEmpty() && !counterArea_.isEmpty())
        parts.push_back(counterArea_);
    if (reasonArea().isEmpty() && !latencyArea_.isEmpty())
        parts.push_back(latencyArea_);
    if (!reasonArea().isEmpty())
        parts.push_back(reasonArea());
    return parts;
}

void RackModeBar::relayout()
{
    const auto& lm = metrics();
    const int ctl = lm.ctl;
    const auto inner = getLocalBounds().reduced(lm.margin, lm.barPad);
    if (inner.getWidth() <= 0)
        return;
    const int y = (getHeight() - ctl) / 2;
    const int x0 = inner.getX();

    ModeBarMeasure m;
    m.width = inner.getWidth();
    m.gap = lm.gap;
    m.ctl = ctl;
    for (const auto mode : kModes)
        m.modeLabelled[static_cast<std::size_t>(modeIndex(mode))] = labelledWidth(utf8(modeLabel(mode)));
    m.paletteW = ctl;
    m.libraryW = ctl;
    m.settingsW = ctl;
    m.helpW = ctl;
    const auto statFont = font(TypeRole::Caption); // la franja usa la leyenda de Plex Sans: deja sitio a los rótulos
    m.counterW = counterText_.isEmpty() ? 0 : textWidth(statFont, counterText_) + 2;
    m.latencyW = latencyText_.isEmpty() ? 0 : textWidth(statFont, latencyText_) + 2;
    m.compact = compact_;
    plan_ = planModeBar(m);

    for (const auto mode : kModes)
    {
        const auto i = static_cast<std::size_t>(modeIndex(mode));
        const auto s = plan_.mode[i];
        modes_[i]->setText(plan_.labels ? utf8(modeLabel(mode)) : juce::String());
        modes_[i]->setBounds(x0 + s.x, y, s.width, ctl);
    }
    palette_.setBounds(x0 + plan_.palette.x, y, plan_.palette.width, ctl);
    library_.setBounds(x0 + plan_.library.x, y, plan_.library.width, ctl);
    settings_.setBounds(x0 + plan_.settings.x, y, plan_.settings.width, ctl);
    help_.setBounds(x0 + plan_.help.x, y, plan_.help.width, ctl);
    counterArea_ = plan_.showCounter && !plan_.counter.empty()
                       ? juce::Rectangle<int>(x0 + plan_.counter.x, y, plan_.counter.width, ctl)
                       : juce::Rectangle<int>();
    latencyArea_ = plan_.showLatency && !plan_.latency.empty()
                       ? juce::Rectangle<int>(x0 + plan_.latency.x, y, plan_.latency.width, ctl)
                       : juce::Rectangle<int>();
    reasonArea_ = plan_.reason.empty() ? juce::Rectangle<int>()
                                       : juce::Rectangle<int>(x0 + plan_.reason.x, y, plan_.reason.width, ctl);
    reasonZone_.setBounds(reasonArea_);
    reasonZone_.setVisible(!reason_.isEmpty() && !reasonArea_.isEmpty());
    counterZone_.setBounds(counterArea_);
    counterZone_.setVisible((reason_.isEmpty() || reasonArea_.isEmpty()) && !counterArea_.isEmpty());
    latencyZone_.setBounds(latencyArea_);
    latencyZone_.setVisible((reason_.isEmpty() || reasonArea_.isEmpty()) && !latencyArea_.isEmpty());
}

juce::String RackModeBar::reasonDisplayText() const
{
    if (reason_.isEmpty() || reasonArea_.isEmpty())
        return reason_;
    const auto f = font(TypeRole::Body);
    const int maxW = reasonArea_.getWidth();
    if (textWidth(f, reason_) <= maxW)
        return reason_;
    const auto ellipsis = juce::String::fromUTF8("\xe2\x80\xa6");
    juce::StringArray words;
    words.addTokens(reason_, " ", "");
    words.removeEmptyStrings();
    for (int keep = words.size() - 1; keep >= 1; --keep) // la última palabra entera que quepa
    {
        juce::StringArray first;
        for (int i = 0; i < keep; ++i)
            first.add(words[i]);
        const auto candidate = first.joinIntoString(" ") + ellipsis;
        if (textWidth(f, candidate) <= maxW)
            return candidate;
    }
    return reason_; // ni la primera palabra cabe: como hasta ahora
}

void RackModeBar::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    g.fillAll(colour(t.surface));
    // Borde inferior `line`: separa la franja del contenido (la barra superior ya trae el suyo, o la franja `lock`).
    g.setColour(colour(t.line));
    g.fillRect(0, getHeight() - 1, getWidth(), 1);
    // WS-180 (a): la franja de A cierra con un filo del color del fondo (2 px) bajo el borde.
    g.setColour(colour(t.bg));
    g.fillRect(0, getHeight() - 2, getWidth(), 1);

    // WS-253 (a): el motivo, en letra de cuerpo, sin caja, pegado a la derecha (donde estaba la latencia).
    const bool showReason = !reasonArea().isEmpty();
    if (showReason)
    {
        g.setFont(font(TypeRole::Body));
        g.setColour(colour(reasonKind_ == ReasonKind::Error ? t.dangerText : t.fg));
        g.drawText(reasonDisplayText(), reasonArea_, juce::Justification::centredRight, true);
    }
    g.setFont(font(TypeRole::Caption));
    // Contador de la edición Free: discreto, sin color de aviso. Pro no lo muestra.
    if (!showReason && !counterArea_.isEmpty())
    {
        g.setColour(colour(t.fg3));
        g.drawText(counterText_, counterArea_, juce::Justification::centredRight, true);
    }
    if (!showReason && !latencyArea_.isEmpty())
    {
        g.setColour(colour(t.fg2));
        g.drawText(latencyText_, latencyArea_, juce::Justification::centredRight, true);
    }
}
} // namespace backlinedsp::ui
