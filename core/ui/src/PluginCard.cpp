#include "backlinedsp/ui/PluginCard.h"

#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
constexpr int kTextPad = 8; // relleno horizontal de la celda del nombre (maqueta: 9px 8px)
constexpr int kRowGap = 5;  // hueco entre el nombre y la meta (maqueta: gap 5)
constexpr int kBadgeSide = 16;
constexpr int kSketchHeight = 20;
constexpr int kSketchWide = 48;
constexpr int kPlateWide = 34;
constexpr int kIdPad = 4; // margen mínimo de la miniatura dentro de la columna de identidad
constexpr float kSketchStroke = 1.6f;

// ---- Miniaturas de trazo (dibujo propio con juce::Path, sin imágenes). Cajón de 100 x 50, como la maqueta. ----
struct SketchPaths
{
    juce::Path faint;  // rejilla y referencias, atenuadas
    juce::Path strong; // el trazo principal
    juce::Path fill;   // banda sombreada
    bool bars = false; // `strong` son barras verticales (grosor según el paso)
};

void addDashed(juce::Path& path, float x1, float y1, float x2, float y2, int dashes)
{
    for (int i = 0; i < dashes; ++i)
    {
        const float a = static_cast<float>(i) / static_cast<float>(dashes);
        const float b = (static_cast<float>(i) + 0.5f) / static_cast<float>(dashes);
        path.startNewSubPath(x1 + (x2 - x1) * a, y1 + (y2 - y1) * a);
        path.lineTo(x1 + (x2 - x1) * b, y1 + (y2 - y1) * b);
    }
}

std::array<SketchPaths, 7> buildSketches()
{
    std::array<SketchPaths, 7> out;
    { // EQ: rejilla y curva con dos lomas
        auto& s = out[static_cast<std::size_t>(ModuleSketch::Eq)];
        s.faint.startNewSubPath(0, 25);
        s.faint.lineTo(100, 25);
        for (const float x : {20.0f, 40.0f, 60.0f, 80.0f})
        {
            s.faint.startNewSubPath(x, 0);
            s.faint.lineTo(x, 50);
        }
        s.strong.startNewSubPath(0, 30);
        s.strong.cubicTo(10, 30, 14, 38, 22, 34);
        s.strong.cubicTo(30, 30, 40, 20, 50, 14);
        s.strong.cubicTo(60, 8, 70, 16, 78, 24);
        s.strong.cubicTo(86, 32, 92, 22, 100, 20);
    }
    { // Compresor: ejes, curva de transferencia con rodilla y la diagonal de referencia a trazos
        auto& s = out[static_cast<std::size_t>(ModuleSketch::Compressor)];
        s.faint.startNewSubPath(0, 50);
        s.faint.lineTo(100, 50);
        s.faint.startNewSubPath(0, 0);
        s.faint.lineTo(0, 50);
        addDashed(s.faint, 0, 50, 100, 0, 12);
        s.strong.startNewSubPath(0, 50);
        s.strong.lineTo(40, 20);
        s.strong.quadraticTo(52, 12, 62, 11);
        s.strong.lineTo(100, 4);
    }
    { // Gate: pulso con umbral
        auto& s = out[static_cast<std::size_t>(ModuleSketch::Gate)];
        s.strong.startNewSubPath(0, 36);
        s.strong.lineTo(30, 36);
        s.strong.lineTo(32, 10);
        s.strong.lineTo(62, 10);
        s.strong.lineTo(64, 36);
        s.strong.lineTo(100, 36);
        addDashed(s.faint, 0, 28, 100, 28, 12);
    }
    { // De-esser: curva con la banda de sibilantes sombreada
        auto& s = out[static_cast<std::size_t>(ModuleSketch::DeEsser)];
        s.strong.startNewSubPath(0, 40);
        s.strong.cubicTo(15, 20, 25, 14, 40, 18);
        s.strong.cubicTo(55, 22, 60, 10, 75, 22);
        s.strong.cubicTo(90, 34, 90, 36, 100, 38);
        s.fill.addRectangle(62.0f, 0.0f, 20.0f, 50.0f);
    }
    { // Reverb: cola de barras que decaen
        auto& s = out[static_cast<std::size_t>(ModuleSketch::Reverb)];
        s.bars = true;
        for (int i = 0; i < 24; ++i)
        {
            const float x = 2.0f + static_cast<float>(i) * 4.1f;
            const float y = 6.0f + 40.0f * (1.0f - std::exp(-static_cast<float>(i) / 7.0f)) * 0.9f +
                            static_cast<float>(i % 3) * 1.5f;
            s.strong.startNewSubPath(x, 50.0f);
            s.strong.lineTo(x, std::min(48.0f, y));
        }
    }
    { // Delay: ecos que decaen
        auto& s = out[static_cast<std::size_t>(ModuleSketch::Delay)];
        s.bars = true;
        const float xs[] = {6.0f, 28.0f, 48.0f, 66.0f, 82.0f, 94.0f};
        const float tops[] = {4.0f, 14.0f, 22.0f, 29.0f, 35.0f, 40.0f};
        for (int i = 0; i < 6; ++i)
        {
            s.strong.startNewSubPath(xs[i], 50.0f);
            s.strong.lineTo(xs[i], tops[i]);
        }
        s.faint.startNewSubPath(0, 49.5f);
        s.faint.lineTo(100, 49.5f);
    }
    return out;
}

const SketchPaths& sketchPaths(ModuleSketch kind)
{
    static const auto all = buildSketches();
    return all[static_cast<std::size_t>(kind)];
}
} // namespace

std::string cardStatusText(const PluginCardModel& model)
{
    switch (model.state)
    {
    case CardState::Active:
        return {};
    case CardState::Bypass:
        return i18n::tr("app.plugin.card.status.bypass");
    case CardState::Loading:
        return i18n::tr("app.plugin.card.status.loading");
    case CardState::Failed:
        return model.reason.empty() ? i18n::tr("app.plugin.card.status.loadFailed") : model.reason;
    case CardState::Sanitized:
        return i18n::tr("app.plugin.card.status.sanitized");
    case CardState::Inactive:
        return model.reason.empty() ? i18n::tr("app.plugin.card.status.limit") : model.reason;
    }
    return {};
}

CardMetaParts cardMetaParts(const PluginCardModel& model)
{
    CardMetaParts p;
    if (model.position > 0)
        p.position = std::to_string(model.position);
    p.format = model.format;
    if (model.latencyMs >= 0.0)
    {
        p.latency = formatMs(model.latencyMs);
        p.latencyBare = formatNumberText(model.latencyMs, 1); // la misma cifra sin « ms» (WS-308)
    }
    p.vendor = model.vendor;
    return p;
}

std::string joinMeta(const CardMetaParts& parts, bool dropVendor, bool dropFormat)
{
    std::string out;
    const auto add = [&out](const std::string& s)
    {
        if (s.empty())
            return;
        out = out.empty() ? s : i18n::tr("app.plugin.join", {{"a", out}, {"b", s}});
    };
    add(parts.position);
    if (!dropFormat)
        add(parts.format);
    add(parts.latency);
    if (!dropVendor)
        add(parts.vendor);
    return out;
}

// ---- Celdas del módulo ----

void ModuleBypassCell::setLook(const ModuleLook& look)
{
    look_ = look;
    repaint();
}

void ModuleBypassCell::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    if (look_.tone == ModuleTone::Bypass)
    {
        g.setColour(colour(t.bypass).withAlpha(0.12f)); // maqueta: #2a1f08 sobre el rayado
        g.fillRect(bounds);
    }
    else if (isMouseButtonDown())
    {
        g.setColour(colour(t.surface3));
        g.fillRect(bounds);
    }
    std::uint32_t led = t.ok;
    std::uint32_t ink = t.fg;
    switch (look_.tone)
    {
    case ModuleTone::Ok:
        break;
    case ModuleTone::Bypass:
        led = t.bypass;
        ink = t.bypassText;
        break;
    case ModuleTone::Danger:
        led = t.danger;
        ink = t.dangerText;
        break;
    case ModuleTone::Neutral:
        led = t.fg3;
        ink = t.fg2;
        break;
    }
    const juce::String label = ws(look_.label);
    auto font = consoleFont(ConsoleRole::ButtonCaps);
    const int maxW = std::max(1, getWidth() - 4);
    while (textWidth(font, label) > maxW && font.getHeight() > 9.0f)
        font = font.withHeight(font.getHeight() - 1.0f);
    const int ledSide = metrics().ctl >= 56 ? 12 : 10;
    const int lineH = static_cast<int>(std::ceil(font.getHeight())) + 2;
    const int total = ledSide + kRowGap + lineH;
    const int y0 = std::max(0, (getHeight() - total) / 2);
    const auto ledBox = juce::Rectangle<float>(static_cast<float>(getWidth() - ledSide) * 0.5f, static_cast<float>(y0),
                                               static_cast<float>(ledSide), static_cast<float>(ledSide));
    g.setColour(colour(led));
    if (look_.ledFilled)
        g.fillEllipse(ledBox);
    else
        g.drawEllipse(ledBox.reduced(1.0f), 2.0f); // hueco: aro de 2 px
    g.setColour(colour(ink));
    g.setFont(font);
    g.drawText(label, 0, y0 + ledSide + kRowGap, getWidth(), lineH, juce::Justification::centred, false);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds.reduced(1.0f), 0.0f);
}

void ModuleKeyCell::setOrigins(std::vector<std::string> origins)
{
    if (origins_ == origins)
        return;
    origins_ = std::move(origins);
    repaint();
}

void ModuleKeyCell::setLocked(bool locked)
{
    if (locked_ == locked)
        return;
    locked_ = locked;
    repaint();
}

juce::String ModuleKeyCell::displayText() const
{
    const auto font = consoleFont(ConsoleRole::Caption);
    const int maxW = std::max(1, getWidth() - 2 * 8 - 14); // relleno a los lados y el triángulo del selector
    return juce::String::fromUTF8(keyCellText(origins_, maxW, [&font](const std::string& s)
                                              { return textWidth(font, juce::String::fromUTF8(s.c_str())); })
                                      .c_str());
}

void ModuleKeyCell::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const bool keyed = !origins_.empty();
    if (keyed)
    {
        g.setColour(colour(t.accentTint));
        g.fillRect(bounds);
    }
    else if (isMouseButtonDown())
    {
        g.setColour(colour(t.surface3));
        g.fillRect(bounds);
    }
    g.setColour(colour(t.line)); // filete que separa la celda del nombre
    g.fillRect(0, 0, getWidth(), 1);
    const float alpha = locked_ ? 0.55f : 1.0f;
    g.setColour(colour(keyed ? t.accentText : t.fg2).withMultipliedAlpha(alpha));
    g.setFont(consoleFont(ConsoleRole::Caption));
    const int pad = 8;
    g.drawText(displayText(), pad, 0, std::max(1, getWidth() - 2 * pad - 14), getHeight(),
               juce::Justification::centredLeft, false);
    // Triángulo «▾»: avisa de que es un selector (dibujado, no un glifo de la fuente).
    const float cx = static_cast<float>(getWidth() - pad - 5);
    const float cy = static_cast<float>(getHeight()) * 0.5f;
    juce::Path tri;
    tri.addTriangle(cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
    g.fillPath(tri);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds.reduced(1.0f), 0.0f);
}

void ModulePatchCell::setPort(const juce::String& port)
{
    setPortForms({port});
}

void ModulePatchCell::setPortForms(std::vector<juce::String> forms)
{
    if (forms.empty())
        forms.emplace_back();
    if (forms == forms_)
        return;
    forms_ = std::move(forms);
    port_ = forms_.front();
    repaint();
}

void ModulePatchCell::setLocked(bool locked)
{
    if (locked_ == locked)
        return;
    locked_ = locked;
    repaint();
}

void ModulePatchCell::setFramed(bool framed)
{
    if (framed_ == framed)
        return;
    framed_ = framed;
    repaint();
}

juce::String ModulePatchCell::displayText() const
{
    const auto font = consoleFont(ConsoleRole::Stat);
    const int maxW = std::max(1, getWidth() - 2 * 8 - 14); // relleno a los lados y el triángulo del selector
    // WS-308 (X5): la primera forma que cabe, tal cual: cada forma sale de su clave y no se recorta.
    for (const auto& form : forms_)
        if (textWidth(font, form) <= maxW)
            return form;
    // Ninguna cabe: recorte de AJUSTE de la última (la más corta) por caracteres, con «…»; no depende de la frase ni
    // del idioma y nunca queda vacío.
    const auto ellipsis = juce::String::fromUTF8("\xe2\x80\xa6");
    juce::String text = forms_.back();
    while (text.isNotEmpty() && textWidth(font, text + ellipsis) > maxW)
        text = text.dropLastCharacters(1).trimEnd();
    return text.isEmpty() ? forms_.back().substring(0, 1) + ellipsis : text + ellipsis;
}

void ModulePatchCell::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    g.setColour(colour(isMouseButtonDown() ? t.surface3 : t.surface2));
    g.fillRect(bounds);
    if (framed_) // WS-226: caja con borde propio (el nodo deja el margen alrededor)
    {
        g.setColour(colour(t.lineStrong));
        g.drawRect(getLocalBounds(), 1);
    }
    else
    {
        g.setColour(colour(t.line)); // filete que separa la celda de la banda del tipo
        g.fillRect(0, 0, getWidth(), 1);
    }
    const float alpha = locked_ ? 0.55f : 1.0f;
    g.setColour(colour(t.fg).withMultipliedAlpha(alpha));
    g.setFont(consoleFont(ConsoleRole::Stat));
    const int pad = 8;
    g.drawText(displayText(), pad, 0, std::max(1, getWidth() - 2 * pad - 14), getHeight(),
               juce::Justification::centredLeft, false);
    // Triángulo «▾»: avisa de que es un selector (dibujado, no un glifo de la fuente).
    const float cx = static_cast<float>(getWidth() - pad - 5);
    const float cy = static_cast<float>(getHeight()) * 0.5f;
    juce::Path tri;
    tri.addTriangle(cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
    g.fillPath(tri);
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds.reduced(1.0f), 0.0f);
}

void ModuleEyeCell::setInk(ModuleEyeInk ink)
{
    if (ink_ == ink)
        return;
    ink_ = ink;
    repaint();
}

void ModuleEyeCell::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    std::uint32_t ink = t.fg;
    switch (ink_)
    {
    case ModuleEyeInk::Normal:
        if (isMouseButtonDown())
        {
            g.setColour(colour(t.surface3));
            g.fillRect(bounds);
        }
        break;
    case ModuleEyeInk::Open:
        g.setColour(colour(t.accent));
        g.fillRect(bounds);
        ink = t.onAccent;
        break;
    case ModuleEyeInk::Over:
    case ModuleEyeInk::Hidden:
        g.setColour(colour(t.dangerFill));
        g.fillRect(bounds);
        ink = t.onDanger;
        break;
    case ModuleEyeInk::Dim:
        ink = t.fg3;
        break;
    }
    const float side = static_cast<float>(iconSide());
    const auto box = bounds.withSizeKeepingCentre(side, side);
    if (ink_ == ModuleEyeInk::Open)
    {
        // Ventana abierta: ojo RELLENO (almendra sólida con la pupila vaciada), distinto del contorno de los demás.
        const float k = side / 24.0f;
        juce::Path almond;
        almond.startNewSubPath(box.getX() + 1.5f * k, box.getY() + 12.0f * k);
        almond.quadraticTo(box.getX() + 12.0f * k, box.getY() - 1.0f * k, box.getX() + 22.5f * k,
                           box.getY() + 12.0f * k);
        almond.quadraticTo(box.getX() + 12.0f * k, box.getY() + 25.0f * k, box.getX() + 1.5f * k,
                           box.getY() + 12.0f * k);
        almond.closeSubPath();
        g.setColour(colour(ink));
        g.fillPath(almond);
        g.setColour(colour(t.accent));
        g.fillEllipse(box.getX() + 8.6f * k, box.getY() + 8.6f * k, 6.8f * k, 6.8f * k);
    }
    else
        drawIcon(g, Icon::Eye, box, colour(ink).withMultipliedAlpha(ink_ == ModuleEyeInk::Dim ? 0.75f : 1.0f));
    if (ink_ == ModuleEyeInk::Dim || ink_ == ModuleEyeInk::Hidden)
    {
        // Tachado (sin editor, no disponible u oculto por tapar PÁNICO): no depende sólo del color
        g.setColour(colour(ink));
        g.drawLine(box.getX(), box.getY() + 2.0f, box.getRight(), box.getBottom() - 2.0f, 2.0f);
    }
    if (ink_ == ModuleEyeInk::Over || ink_ == ModuleEyeInk::Hidden)
    {
        // Marca de aviso en la esquina: la ventana tapa (o tapaba) PÁNICO, SHOW o los cues
        const float m = std::max(14.0f, side * 0.6f);
        drawIcon(g, Icon::Warning, juce::Rectangle<float>(bounds.getRight() - m - 2.0f, bounds.getY() + 3.0f, m, m),
                 colour(ink));
    }
    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds.reduced(1.0f), 0.0f);
}

PluginCard::PluginCard()
{
    setWantsKeyboardFocus(true);
    bypassButton_.setAccessibleName(tr("app.plugin.card.bypass"));
    help::set(*this, "rack.card");
    help::set(bypassButton_, "rack.card-bypass");
    bypassButton_.onClick = [this]
    {
        if (onBypass)
            onBypass(cardBypassTarget(model_));
    };
    eyeButton_.setIcon(Icon::Eye); // WS-155
    eyeButton_.setAccessibleName(tr("app.plugin.card.eye.default"));
    help::set(eyeButton_, eyeHelpId(EyeStatus::Closed));
    eyeButton_.onClick = [this]
    {
        if (onEye)
            onEye();
    };
    eyeButton_.setVisible(false);
    addAndMakeVisible(bypassButton_);
    addChildComponent(eyeButton_);
}

void PluginCard::setModel(PluginCardModel model)
{
    model_ = std::move(model);
    refreshChildren();
    resized();
    repaint();
}

void PluginCard::setForm(CardForm form)
{
    form_ = form;
    resized();
    repaint();
}

void PluginCard::setOpen(bool open)
{
    open_ = open;
    repaint();
}

void PluginCard::setShowMode(bool show)
{
    showMode_ = show;
}

void PluginCard::setNameOpensScreen(bool opensScreen)
{
    if (nameOpensScreen_ == opensScreen)
        return;
    nameOpensScreen_ = opensScreen;
    resized();
    repaint();
}

int PluginCard::preferredHeight() const
{
    return heightFor(metrics(), form_);
}

void PluginCard::styleChanged()
{
    resized();
    repaint();
}

void PluginCard::refreshChildren()
{
    const auto look = moduleLookFor(model_.state, model_.missing);
    bypassButton_.setLook(look);
    bypassButton_.setToggled(model_.state == CardState::Bypass);
    bypassButton_.setEnabled(look.bypassEnabled);
    const bool redEye = model_.eye == EyeStatus::PanicHidden || model_.eye == EyeStatus::PanicOver;
    eyeButton_.setToggled(model_.eye == EyeStatus::Open || redEye);
    eyeButton_.setTone(redEye ? ButtonTone::Danger : ButtonTone::Neutral); // WS-179 (b)
    eyeButton_.setInk(moduleEyeLookFor(model_.eye));
    eyeButton_.setEnabled(eyeEnabled(model_.eye));
    eyeButton_.setAccessibleName(ws(eyeAccessibleName(model_.eye, model_.name)));
    help::set(eyeButton_, eyeHelpId(model_.eye));
    setTitle(accessibleDescription());
}

juce::String PluginCard::accessibleDescription() const
{
    auto text = model_.name;
    const auto status = cardStatusText(model_);
    if (!status.empty())
        text = i18n::tr("app.plugin.card.a11y.withStatus", {{"text", text}, {"status", status}});
    if (model_.floating)
        text = i18n::tr("app.plugin.card.a11y.withFloating", {{"text", text}});
    return ws(text);
}

PluginCard::Layout PluginCard::computeLayout() const
{
    const auto& m = metrics();
    const int w = getWidth();
    const int h = getHeight();

    ModuleCellsInput in;
    in.width = w;
    in.ctl = m.ctl;
    in.textMin = m.textMin;
    in.eye = model_.eye != EyeStatus::Hidden;
    in.solo = kModuleSoloCell; // WS-181: apagada
    in.namePad = kTextPad;
    in.nameOpensScreen = nameOpensScreen_;
    const auto cells = moduleCellsFor(in);

    Layout l;
    l.bypass = {cells.bypassX, 0, cells.bypassW, h};
    l.name = {cells.nameX, 0, cells.nameW, h};
    l.text = l.name.withTrimmedLeft(kTextPad).withTrimmedRight(kTextPad);
    l.identity = {cells.idX, 0, cells.idW, h};
    // La miniatura (o la placa) va centrada en la columna de identidad, que es el objetivo táctil.
    const bool plateOnly = moduleSketchFor(model_.family, model_.name) == ModuleSketch::Plate ||
                           (model_.state != CardState::Active && model_.state != CardState::Bypass);
    const int sketchW = std::min(plateOnly ? kPlateWide : kSketchWide, std::max(0, cells.idW - 2 * kIdPad));
    if (sketchW > 0)
        l.sketch = juce::Rectangle<int>(sketchW, kSketchHeight).withCentre(l.identity.getCentre());
    l.soloVisible = cells.soloVisible;
    if (cells.soloVisible)
        l.solo = {cells.soloX, 0, cells.soloW, h};
    l.eyeVisible = cells.eyeVisible;
    if (cells.eyeVisible)
        l.eye = {cells.eyeX, 0, cells.eyeW, h};

    if (form_ != CardForm::Full)
        return l;

    // Meta (sólo con el plugin activo o en bypass; los demás estados cuentan su estado). Con la miniatura en su propia
    // columna, la meta tiene todo el ancho del texto: pierde el fabricante, luego la unidad, luego el formato o la
    // latencia.
    const auto metaFont = consoleFont(ConsoleRole::Stat);
    const auto widthOf = [&](const std::string& s) { return textWidth(metaFont, ws(s)); };
    const bool plain = model_.state == CardState::Active || model_.state == CardState::Bypass;
    const auto parts = cardMetaParts(model_);
    if (!plain)
    {
        // WS-271 (c): como en los estados normales, la primera forma que quepa: «pos · estado», «estado» y, para cada
        // forma corta de `stateCaptionOptions` (las de la Cadena y la columna lateral), «pos · corta» y «corta». Un
        // motivo propio (distinto del texto predeterminado) no tiene forma corta: se corta en la última palabra entera.
        const auto status = cardStatusText(model_);
        const auto withPos = [&](const std::string& s)
        { return parts.position.empty() ? s : i18n::tr("app.plugin.join", {{"a", parts.position}, {"b", s}}); };
        std::vector<std::string> candidates;
        if (!parts.position.empty())
            candidates.push_back(withPos(status));
        candidates.push_back(status);
        bool hasShortForm = false;
        const auto options = stateCaptionOptions(model_.state, model_.missing);
        if (!options.empty() && options.front().toStdString() == status)
            for (std::size_t i = 1; i < options.size(); ++i)
            {
                const auto shortForm = options[i].toStdString();
                if (shortForm == status)
                    continue;
                if (!parts.position.empty())
                    candidates.push_back(withPos(shortForm));
                candidates.push_back(shortForm);
                hasShortForm = true;
            }
        const auto choice = chooseModuleMeta(candidates, 0, l.text.getWidth(), 0, 0, 0, widthOf);
        l.meta = candidates[choice.index];
        // Sin forma corta y sin sitio para el estado (un motivo largo): última palabra entera + «…», nunca una letra
        // cortada (WS-271 c; fijado por `Ws257bWidgetTests`). WS-308: es un recorte de AJUSTE al ancho, no una búsqueda
        // de una pieza de la frase; es la regla de ADR-0019 §7 (c) y del anexo C (decisión del proyecto). Con formas
        // cortas se queda la más corta aunque no quepa (el pintado la recorta; sólo a anchos mínimos).
        if (!hasShortForm && widthOf(l.meta) > l.text.getWidth())
        {
            const std::string ellipsis = "\xe2\x80\xa6";
            std::string text = status; // sin posición: el estado es lo que explica la tarjeta
            while (!text.empty() && widthOf(text + ellipsis) > l.text.getWidth())
            {
                const auto space = text.find_last_of(' ');
                text = space == std::string::npos ? std::string() : text.substr(0, space);
                // Por caracteres UTF-8 completos: «·» son dos bytes (C2 B7); pop_back dejaría un 0xC2 suelto.
                while (!text.empty() && (text.back() == ' ' || text.ends_with("\xc2\xb7")))
                    text.erase(text.size() - (text.back() == ' ' ? 1 : 2));
            }
            if (!text.empty())
                l.meta = text + ellipsis;
        }
        return l;
    }
    auto shortParts = parts;
    if (!shortParts.latencyBare.empty()) // WS-308 (X5): la cifra sin unidad viene hecha, no se le quita nada a un texto
        shortParts.latency = shortParts.latencyBare;
    auto formatOnly = parts;
    formatOnly.latency.clear();
    auto latencyOnly = shortParts;
    latencyOnly.format.clear();
    const std::vector<std::string> candidates = {joinMeta(parts, false, false), joinMeta(parts, true, false),
                                                 joinMeta(shortParts, true, false), joinMeta(formatOnly, true, false),
                                                 joinMeta(latencyOnly, true, false)};
    const auto choice = chooseModuleMeta(candidates, 0, l.text.getWidth(), 0, 0, 0, widthOf);
    l.meta = candidates[choice.index];
    return l;
}

void PluginCard::resized()
{
    layout_ = computeLayout();
    const auto& l = layout_;
    bypassButton_.setBounds(l.bypass);
    eyeButton_.setVisible(l.eyeVisible);
    if (l.eyeVisible)
        eyeButton_.setBounds(l.eye);
}

void paintModuleSketch(juce::Graphics& g, juce::Rectangle<int> area, ModuleSketch sketch, const TokenSet& t,
                       std::uint32_t border, bool dim, const juce::String& initials)
{
    if (sketch == ModuleSketch::Plate)
    {
        // Familia sin dibujo propio o desconocida: placa neutra con las iniciales.
        const auto plate = area.toFloat();
        g.setColour(DesignComponent::colour(t.surface3));
        g.fillRoundedRectangle(plate, 2.0f);
        g.setColour(DesignComponent::colour(border));
        g.drawRoundedRectangle(plate.reduced(0.5f), 2.0f, 1.0f);
        g.setColour(DesignComponent::colour(dim ? t.fg3 : t.fg2));
        g.setFont(FontRegistry::instance().fontForEm(12.0f, true, false));
        g.drawText(initials, area, juce::Justification::centred, false);
        return;
    }
    const auto& src = sketchPaths(sketch);
    const auto transform = juce::AffineTransform::scale(static_cast<float>(area.getWidth()) / 100.0f,
                                                        static_cast<float>(area.getHeight()) / 50.0f)
                               .translated(static_cast<float>(area.getX()), static_cast<float>(area.getY()));
    const auto ink = DesignComponent::colour(dim ? t.fg3 : t.ok);
    const float alpha = dim ? 0.55f : 0.95f;
    if (!src.fill.isEmpty())
    {
        juce::Path p(src.fill);
        p.applyTransform(transform);
        g.setColour(ink.withAlpha(0.22f));
        g.fillPath(p);
    }
    if (!src.faint.isEmpty())
    {
        juce::Path p(src.faint);
        p.applyTransform(transform);
        g.setColour(ink.withAlpha(0.30f));
        g.strokePath(p, juce::PathStrokeType(1.0f));
    }
    juce::Path p(src.strong);
    p.applyTransform(transform);
    float stroke = kSketchStroke;
    if (src.bars)
    {
        const float pitch = static_cast<float>(area.getWidth()) * (sketch == ModuleSketch::Reverb ? 0.041f : 0.18f);
        stroke = std::clamp(pitch * 0.6f, 0.8f, kSketchStroke);
    }
    g.setColour(ink.withAlpha(alpha));
    g.strokePath(p, juce::PathStrokeType(stroke, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
}

void paintModuleStripes(juce::Graphics& g, juce::Rectangle<float> bounds, float radius, const TokenSet& t)
{
    // Rayado ámbar a 45° (maqueta: repeating-linear-gradient 135°): bandas de ~10 px cada ~20 px.
    juce::Graphics::ScopedSaveState state(g);
    juce::Path clip;
    clip.addRoundedRectangle(bounds, radius);
    g.reduceClipRegion(clip);
    g.setColour(DesignComponent::colour(t.bypass).withAlpha(0.04f));
    g.fillRect(bounds);
    g.setColour(DesignComponent::colour(t.bypass).withAlpha(0.10f));
    const float hh = bounds.getHeight();
    const float x0 = bounds.getX();
    const float y0 = bounds.getY();
    for (float x = -hh; x < bounds.getWidth(); x += 20.0f)
    {
        juce::Path band;
        band.startNewSubPath(x0 + x, y0 + hh);
        band.lineTo(x0 + x + 10.0f, y0 + hh);
        band.lineTo(x0 + x + 10.0f + hh, y0);
        band.lineTo(x0 + x + hh, y0);
        band.closeSubPath();
        g.fillPath(band);
    }
}

void PluginCard::paintSketch(juce::Graphics& g, juce::Rectangle<int> area, bool dim) const
{
    const bool plain = model_.state == CardState::Active || model_.state == CardState::Bypass;
    const auto sketch = plain ? moduleSketchFor(model_.family, model_.name) : ModuleSketch::Plate;
    paintModuleSketch(g, area, sketch, tokens(), controlBorder(), dim, ws(glyphText(model_.name, model_.vendor)));
}

void PluginCard::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    const auto& l = layout_;
    const auto look = moduleLookFor(model_.state, model_.missing);

    // Fondo: `surface2`, o `accentTint` con el módulo seleccionado (mini-panel abierto).
    g.setColour(colour(open_ ? t.accentTint : t.surface2));
    g.fillRoundedRectangle(bounds, radius);
    if (look.stripes)
        paintModuleStripes(g, bounds, radius, t);

    // Separadores de celda
    const auto sep = colour(controlBorder());
    g.setColour(look.tone == ModuleTone::Bypass ? colour(t.bypass).withAlpha(0.55f) : sep);
    g.fillRect(l.bypass.getRight() - 1, 0, 1, getHeight());
    if (l.soloVisible)
        g.fillRect(l.solo.getX(), 0, 1, getHeight());
    if (!l.identity.isEmpty())
        g.fillRect(l.identity.getX(), 0, 1, getHeight());
    if (l.eyeVisible)
        g.fillRect(l.eye.getX(), 0, 1, getHeight());

    // Borde: el del tema (ninguno en Estudio); ámbar en bypass, rojo si falla; el módulo seleccionado, `accent` de 2
    // px.
    {
        float bw = static_cast<float>(finish().cardBorderPx);
        std::uint32_t border = bw >= 2.0f ? t.lineStrong : t.line;
        if (model_.state == CardState::Bypass)
        {
            border = t.bypass;
            bw = std::max(bw, 1.0f);
        }
        else if (model_.state == CardState::Failed)
        {
            border = t.danger;
            bw = std::max(bw, 1.0f);
        }
        if (open_)
        {
            border = t.accent;
            bw = 2.0f;
        }
        if (bw > 0.0f)
        {
            g.setColour(colour(border));
            g.drawRoundedRectangle(bounds.reduced(bw * 0.5f), radius, bw);
        }
    }

    // Nombre (y, con la forma llena, la meta debajo)
    const auto nameFont = font(TypeRole::BodyStrong);
    const auto metaFont = consoleFont(ConsoleRole::Stat);
    const int nameLine = lineOf(TypeRole::BodyStrong);
    const bool full = form_ == CardForm::Full;
    const int metaLine = static_cast<int>(std::ceil(metaFont.getHeight())) + 2;
    const int blockH = full ? nameLine + kRowGap + metaLine : nameLine;
    const int top = std::max(0, (getHeight() - blockH) / 2);
    auto nameArea = juce::Rectangle<int>(l.text.getX(), top, l.text.getWidth(), nameLine);
    if (model_.pinned)
    {
        const int iconW = kBadgeSide + 4;
        const int nameW = std::min(textWidth(nameFont, ws(model_.name)), std::max(0, nameArea.getWidth() - iconW));
        drawIcon(g, Icon::PinFilled,
                 juce::Rectangle<float>(static_cast<float>(nameArea.getX() + nameW + 4),
                                        static_cast<float>(top) +
                                            (static_cast<float>(nameLine) - static_cast<float>(kBadgeSide)) * 0.5f,
                                        static_cast<float>(kBadgeSide), static_cast<float>(kBadgeSide)),
                 colour(t.fg2));
        nameArea.setWidth(std::max(0, nameArea.getWidth() - iconW));
    }
    if (model_.floating && !l.eyeVisible) // WS-113: «ventana abierta» (con el ojo a la vista, el ámbar ya lo dice)
    {
        const int iconW = kBadgeSide + 4;
        const int nameW = std::min(textWidth(nameFont, ws(model_.name)), std::max(0, nameArea.getWidth() - iconW));
        drawIcon(g, Icon::OpenExternal,
                 juce::Rectangle<float>(static_cast<float>(nameArea.getX() + nameW + 4),
                                        static_cast<float>(top) +
                                            (static_cast<float>(nameLine) - static_cast<float>(kBadgeSide)) * 0.5f,
                                        static_cast<float>(kBadgeSide), static_cast<float>(kBadgeSide)),
                 colour((model_.eye == EyeStatus::PanicHidden || model_.eye == EyeStatus::PanicOver)
                            ? t.dangerText
                            : t.accentText)); // WS-179 (b): en rojo si está oculta
        nameArea.setWidth(std::max(0, nameArea.getWidth() - iconW));
    }
    std::uint32_t nameInk = t.fg;
    if (look.strike)
        nameInk = t.bypassText;
    else if (look.dimName)
        nameInk = t.fg2;
    g.setColour(colour(nameInk));
    g.setFont(nameFont);
    g.drawText(ws(model_.name), nameArea, juce::Justification::centredLeft, true);
    if (look.strike)
    {
        // Nombre tachado: línea de 2 px a media altura del texto (no depende sólo del color).
        const int tw = std::min(textWidth(nameFont, ws(model_.name)), nameArea.getWidth());
        g.fillRect(nameArea.getX(), nameArea.getCentreY(), tw, 2);
    }

    if (full)
    {
        std::uint32_t metaInk = t.fg3;
        switch (model_.state)
        {
        case CardState::Loading:
        case CardState::Bypass: // sobre el rayado ámbar la meta sube a fg2 (AA)
            metaInk = t.fg2;
            break;
        case CardState::Failed:
        case CardState::Sanitized:
            metaInk = t.dangerText;
            break;
        default:
            break;
        }
        g.setColour(colour(metaInk));
        g.setFont(metaFont);
        g.drawText(ws(l.meta), l.text.getX(), top + nameLine + kRowGap, l.text.getWidth(), metaLine,
                   juce::Justification::centredLeft, true);
    }
    if (!l.sketch.isEmpty()) // la columna de identidad, en todas las formas
        paintSketch(g, l.sketch, model_.state != CardState::Active);

    if (model_.state == CardState::Active && model_.activityDb > kMinDb + 0.5f)
    {
        // Barra de actividad de 2 px al pie de la celda del nombre (el pico de salida del plugin; la galería lo
        // alimenta y el Rack aún no, como antes): verde, o rojo si llega a 0 dBFS. Sin dato no se pinta nada.
        const float fraction = std::clamp((model_.activityDb + 60.0f) / 60.0f, 0.0f, 1.0f);
        const auto bar =
            juce::Rectangle<float>(static_cast<float>(l.name.getX() + 1), static_cast<float>(l.name.getBottom() - 3),
                                   static_cast<float>(l.name.getWidth() - 2), 2.0f);
        g.setColour(colour(t.meterTrack));
        g.fillRect(bar);
        g.setColour(colour(model_.clipping ? t.danger : t.ok));
        g.fillRect(bar.withWidth(model_.clipping ? bar.getWidth() : bar.getWidth() * fraction));
    }

    if (model_.state == CardState::Sanitized)
    {
        // Aviso en la esquina del nombre: sobre un fondo propio para que se lea.
        const auto badge = juce::Rectangle<float>(static_cast<float>(l.name.getRight() - kBadgeSide - 2),
                                                  static_cast<float>(l.name.getY() + 2), static_cast<float>(kBadgeSide),
                                                  static_cast<float>(kBadgeSide));
        g.setColour(colour(t.surface2));
        g.fillEllipse(badge.expanded(1.0f));
        drawIcon(g, Icon::Warning, badge, colour(t.dangerText));
    }

    if (hasKeyboardFocus(false))
        paintFocusRing(g, bounds, radius);
}

void PluginCard::mouseDown(const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    if (e.mods.isPopupMenu())
    {
        longPressFired_ = true;
        pressed_ = false;
        if (onMenu)
            onMenu();
        return;
    }
    pressed_ = true;
    longPressFired_ = false;
    dragStarted_ = false;
    armed_ = false;
    // WS-076: con el dedo (o en densidad Táctil) el arrastre exige mantener 300 ms; el menú sigue a los 500 ms.
    touchLike_ = e.source.isTouch() || density() == Density::Touch;
    startTimer(touchLike_ ? kArmMs : timing::longPressMs);
}

void PluginCard::timerCallback()
{
    stopTimer();
    if (!pressed_ || longPressFired_ || dragStarted_)
        return;
    if (touchLike_ && !armed_)
    {
        armed_ = true; // «vibración» visual: el borde de la tarjeta se marca
        repaint();
        startTimer(std::max(1, timing::longPressMs - kArmMs));
        return;
    }
    longPressFired_ = true;
    pressed_ = false;
    if (onMenu)
        onMenu();
}

void PluginCard::mouseDrag(const juce::MouseEvent& e)
{
    if (!pressed_ || longPressFired_ || dragStarted_ || e.mods.isPopupMenu())
        return;
    if (e.getDistanceFromDragStart() < kDragThreshold)
        return;
    if (touchLike_ && !armed_)
    {
        // Se movió antes de los 300 ms: es un gesto de desplazamiento, no un arrastre ni un toque.
        pressed_ = false;
        stopTimer();
        return;
    }
    stopTimer();
    pressed_ = false;
    dragStarted_ = true;
    if (showMode_)
    {
        if (onDragBlocked)
            onDragBlocked();
        return;
    }
    if (onDragStart)
        onDragStart(e);
}

void PluginCard::mouseUp(const juce::MouseEvent& e)
{
    stopTimer();
    const bool fire = pressed_ && !longPressFired_ && !dragStarted_ && getLocalBounds().contains(e.getPosition());
    pressed_ = false;
    dragStarted_ = false;
    if (armed_)
    {
        armed_ = false;
        repaint();
    }
    if (fire)
    {
        // WS-113 / WS-180 (b): un toque en la columna de identidad (miniatura de trazo o placa de iniciales, siempre
        // presente y de `ctl` de ancho) abre la pantalla del plugin; un toque en el nombre despliega el mini-panel.
        const auto& l = layout_;
        if (onOpenScreen && l.identity.contains(e.getPosition()))
            onOpenScreen();
        else if (onActivate)
            onActivate();
    }
}

void PluginCard::setDragging(bool dragging)
{
    if (dragging_ == dragging)
        return;
    dragging_ = dragging;
    repaint();
}

void PluginCard::paintOverChildren(juce::Graphics& g)
{
    const auto& t = tokens();
    const auto bounds = getLocalBounds().toFloat();
    const float radius = static_cast<float>(metrics().radiusCard);
    if (dragging_)
    {
        // Hueco de origen: la tarjeta se retira y queda un contorno de trazos `lineStrong`.
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(bounds, radius);
        juce::Path outline;
        outline.addRoundedRectangle(bounds.reduced(1.0f), radius);
        juce::Path dashed;
        const float dashes[] = {6.0f, 4.0f};
        juce::PathStrokeType(1.5f).createDashedStroke(dashed, outline, dashes, 2);
        g.setColour(colour(t.lineStrong));
        g.fillPath(dashed);
    }
    else if (armed_)
    {
        g.setColour(colour(t.accent));
        g.drawRoundedRectangle(bounds.reduced(1.0f), radius, 2.0f);
    }
}

void PluginCard::mouseDoubleClick(const juce::MouseEvent&)
{
    if (onOpenScreen)
        onOpenScreen();
}

bool PluginCard::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (onActivate)
            onActivate();
        return true;
    }
    if (key.getModifiers().isCommandDown() && !key.getModifiers().isAltDown())
    {
        // WS-076: mover con el teclado (Ctrl+↑/↓ en la tira, Ctrl+←/→ a la tira vecina).
        std::optional<MoveDir> dir;
        if (key.getKeyCode() == juce::KeyPress::upKey)
            dir = MoveDir::Up;
        else if (key.getKeyCode() == juce::KeyPress::downKey)
            dir = MoveDir::Down;
        else if (key.getKeyCode() == juce::KeyPress::leftKey)
            dir = MoveDir::PrevStrip;
        else if (key.getKeyCode() == juce::KeyPress::rightKey)
            dir = MoveDir::NextStrip;
        if (dir)
        {
            if (onKeyMove)
                onKeyMove(*dir);
            return true;
        }
    }
    if (key.getKeyCode() == juce::KeyPress::returnKey && key.getModifiers().isShiftDown() &&
        !key.getModifiers().isCommandDown() && !key.getModifiers().isAltDown())
    {
        // WS-105: Mayús+Intro abre la pantalla del plugin, igual que el doble clic.
        if (onOpenScreen)
            onOpenScreen();
        return true;
    }
    const bool shiftF10 = key.getKeyCode() == juce::KeyPress::F10Key && key.getModifiers().isShiftDown();
    const bool menuKey = key.getKeyCode() == menuKeyCode && !key.getModifiers().isShiftDown();
    if (shiftF10 || menuKey)
    {
        if (onMenu)
            onMenu();
        return true;
    }
    return false;
}

bool PluginCard::keyStateChanged(bool isKeyDown)
{
    // La tecla Menú sólo se detecta aquí (flanco de bajada) porque JUCE no la entrega a keyPressed.
    const bool down = isKeyDown && juce::KeyPress::isKeyCurrentlyDown(menuKeyCode);
    const bool edge = down && !menuKeyDown_;
    menuKeyDown_ = down;
    if (!edge)
        return false;
    if (onMenu)
        onMenu();
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> PluginCard::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::button,
        juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                               [this]
                                               {
                                                   if (onActivate)
                                                       onActivate();
                                               }));
}
} // namespace backlinedsp::ui
