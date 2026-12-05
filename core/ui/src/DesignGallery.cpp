#include "backlinedsp/ui/DesignGallery.h"

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/BudgetBarView.h"
#include "backlinedsp/ui/CardZone.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/MiniPanel.h"
#include "backlinedsp/ui/MoreCard.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/StateChip.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace backlinedsp::ui
{
namespace
{
std::string hex(std::uint32_t argb)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%06x", static_cast<unsigned>(argb & 0xFFFFFFu));
    return buf;
}

std::vector<std::uint32_t> channelColoursVector(ThemeMode mode)
{
    const auto a = channelColoursFor(mode);
    return std::vector<std::uint32_t>(a.begin(), a.end());
}

/// Panel de dibujo propio cuyo alto depende del ancho disponible.
class Panel : public DesignComponent
{
public:
    [[nodiscard]] virtual int heightFor(int width) const = 0;
};

// --- Colores: tokens del tema, 12 colores de canal y 8 familias ---
class SwatchPanel final : public Panel
{
public:
    int heightFor(int width) const override
    {
        const int cols = std::max(1, width / cellWidth());
        const int tokenRows = (static_cast<int>(tokenList().size()) + cols - 1) / cols;
        const int cell = cellHeight();
        const int small = std::max(1, width / smallCell());
        const int channelRows = (12 + small - 1) / small;
        const int familyRows = (8 + small - 1) / small;
        return tokenRows * cell + (channelRows + familyRows) * (smallHeight() + 4) + 2 * metrics().gap +
               2 * lineOf(TypeRole::Heading);
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const int cols = std::max(1, getWidth() / cellWidth());
        const int cell = cellHeight();
        int i = 0;
        for (const auto& [name, value] : tokenList())
        {
            const int x = (i % cols) * cellWidth();
            const int y = (i / cols) * cell;
            const auto sw = juce::Rectangle<int>(x, y + 2, cell - 4, cell - 4);
            g.setColour(colour(value));
            g.fillRoundedRectangle(sw.toFloat(), 4.0f);
            g.setColour(colour(t.lineStrong));
            g.drawRoundedRectangle(sw.toFloat().reduced(0.5f), 4.0f, 1.0f);
            g.setColour(colour(t.fg));
            g.setFont(font(TypeRole::BodyStrong));
            g.drawText(name, x + cell + 4, y, cellWidth() - cell - 8, cell / 2, juce::Justification::bottomLeft, true);
            g.setColour(colour(t.fg3));
            g.setFont(font(TypeRole::ValueSmall));
            g.drawText(hex(value), x + cell + 4, y + cell / 2, cellWidth() - cell - 8, cell / 2,
                       juce::Justification::topLeft, true);
            ++i;
        }
        const int tokenRows = (i + cols - 1) / cols;
        int y = tokenRows * cell + metrics().gap;
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::Heading));
        g.drawText(juce::String::fromUTF8("12 colores de canal (tinta #111)"), 0, y, getWidth(),
                   lineOf(TypeRole::Heading), juce::Justification::centredLeft, false);
        y += lineOf(TypeRole::Heading);
        const int small = std::max(1, getWidth() / smallCell());
        y = paintFills(g, y, small, channelColoursVector(themeMode()), {});
        y += metrics().gap;
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::Heading));
        g.drawText(juce::String::fromUTF8("8 familias de plugin (tinta #111)"), 0, y, getWidth(),
                   lineOf(TypeRole::Heading), juce::Justification::centredLeft, false);
        y += lineOf(TypeRole::Heading);
        std::vector<std::uint32_t> fam;
        for (int f = 0; f < 8; ++f)
            fam.push_back(familyColour(themeMode(), static_cast<PluginFamily>(f)));
        std::vector<juce::String> names;
        for (int f = 0; f < 8; ++f)
            names.push_back(juce::String::fromUTF8(familyName(static_cast<PluginFamily>(f))));
        paintFills(g, y, small, fam, names);
    }

private:
    int cellWidth() const
    {
        return 188;
    }
    int cellHeight() const
    {
        return std::max(44, lineOf(TypeRole::BodyStrong) + lineOf(TypeRole::ValueSmall) + 8);
    }
    int smallCell() const
    {
        return 108;
    }
    int smallHeight() const
    {
        return std::max(40, lineOf(TypeRole::Caption) * 2 + 8);
    }

    int paintFills(juce::Graphics& g, int y, int perRow, const std::vector<std::uint32_t>& colours,
                   const std::vector<juce::String>& names) const
    {
        const auto& t = tokens();
        int i = 0;
        for (const auto c : colours)
        {
            const int x = (i % perRow) * smallCell();
            const int row = i / perRow;
            const auto r = juce::Rectangle<int>(x, y + row * (smallHeight() + 4), smallCell() - 8, smallHeight());
            g.setColour(colour(c));
            g.fillRoundedRectangle(r.toFloat(), 6.0f);
            if (themeMode() == ThemeMode::Light)
            {
                g.setColour(colour(t.lineStrong));
                g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 6.0f, 1.0f);
            }
            g.setColour(colour(kFillInk));
            g.setFont(font(TypeRole::Caption));
            g.drawText(hex(c), r.reduced(6, 0).removeFromTop(r.getHeight() / 2), juce::Justification::bottomLeft, true);
            if (!names.empty())
                g.drawText(names[static_cast<std::size_t>(i)], r.reduced(6, 0).removeFromBottom(r.getHeight() / 2),
                           juce::Justification::topLeft, true);
            ++i;
        }
        const int rows = (i + perRow - 1) / perRow;
        return y + rows * (smallHeight() + 4);
    }

    std::vector<std::pair<std::string, std::uint32_t>> tokenList() const
    {
        const auto& t = tokens();
        return {{"bg", t.bg},
                {"surface", t.surface},
                {"surface2", t.surface2},
                {"surface3", t.surface3},
                {"line", t.line},
                {"lineStrong", t.lineStrong},
                {"fg", t.fg},
                {"fg2", t.fg2},
                {"fg3", t.fg3},
                {"accent", t.accent},
                {"onAccent", t.onAccent},
                {"accentText", t.accentText},
                {"accentTint", t.accentTint},
                {"ok", t.ok},
                {"okText", t.okText},
                {"danger", t.danger},
                {"dangerText", t.dangerText},
                {"dangerFill", t.dangerFill},
                {"onDanger", t.onDanger},
                {"bypass", t.bypass},
                {"onBypass", t.onBypass},
                {"bypassText", t.bypassText},
                {"lock", t.lock},
                {"onLock", t.onLock},
                {"lockText", t.lockText},
                {"meterTrack", t.meterTrack},
                {"meterWarn", t.meterWarn}};
    }
};

// --- Tipografía: los 9 papeles ---
class TypePanel final : public Panel
{
public:
    int heightFor(int) const override
    {
        int h = 0;
        for (int r = 0; r < kTypeRoleCount; ++r)
            h += rowHeight(static_cast<TypeRole>(r));
        return h;
    }

    void paint(juce::Graphics& g) override
    {
        static const char* names[kTypeRoleCount] = {"valueLarge", "title",      "value",   "heading", "body",
                                                    "bodyStrong", "valueSmall", "caption", "label"};
        const auto& t = tokens();
        int y = 0;
        for (int r = 0; r < kTypeRoleCount; ++r)
        {
            const auto role = static_cast<TypeRole>(r);
            const auto tk = typeToken(role, density(), textScale());
            const int rh = rowHeight(role);
            g.setColour(colour(t.fg3));
            g.setFont(font(TypeRole::Caption));
            const juce::String meta = juce::String(names[r]) + "  " + juce::String(tk.emPx) + " / " +
                                      juce::String(lineHeight(role, density(), textScale())) + " px  " +
                                      (tk.mono ? "Mono" : "Sans") + (tk.strong ? " SB" : " R");
            g.drawText(meta, 0, y, labelWidth(), rh, juce::Justification::centredLeft, true);
            g.setColour(colour(t.fg));
            g.setFont(font(role));
            const juce::String sample =
                tk.uppercase ? juce::String::fromUTF8("R\xc3\x93TULO EN MAY\xc3\x9aSCULAS 0123456789")
                             : juce::String::fromUTF8(tk.mono ? "\xe2\x88\x92"
                                                                "18,0 dB   0123456789   +6,0"
                                                              : "Compresor de voz \xc2\xb7 Qu\xc3\xa9 tal, \xc3\xb1"
                                                                "and\xc3\xba \xc2\xb7 0123456789");
            g.drawText(sample, labelWidth() + 12, y, getWidth() - labelWidth() - 12, rh,
                       juce::Justification::centredLeft, true);
            y += rh;
        }
    }

private:
    int labelWidth() const
    {
        return 300;
    }
    int rowHeight(TypeRole role) const
    {
        return lineHeight(role, density(), textScale()) + 8;
    }
};

// --- Iconos: los 45 a 16, 20 y 24 px ---
class IconPanel final : public Panel
{
public:
    int heightFor(int width) const override
    {
        const int cols = std::max(1, width / cellWidth());
        return ((kIconCount + cols - 1) / cols) * cellHeight();
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const int cols = std::max(1, getWidth() / cellWidth());
        for (int i = 0; i < kIconCount; ++i)
        {
            const int x = (i % cols) * cellWidth();
            const int y = (i / cols) * cellHeight();
            const auto icon = static_cast<Icon>(i);
            g.setColour(colour(t.surface2));
            g.fillRoundedRectangle(juce::Rectangle<int>(x + 2, y + 2, cellWidth() - 4, cellHeight() - 4).toFloat(),
                                   6.0f);
            int ix = x + 10;
            for (const int side : {16, 20, 24})
            {
                drawIcon(g, icon,
                         juce::Rectangle<float>(static_cast<float>(ix), static_cast<float>(y + 8),
                                                static_cast<float>(side), static_cast<float>(side)),
                         colour(t.fg));
                ix += side + 10;
            }
            g.setColour(colour(t.fg3));
            g.setFont(font(TypeRole::Caption));
            g.drawText(iconName(icon), x + 10, y + 8 + 24 + 2, cellWidth() - 20, lineOf(TypeRole::Caption),
                       juce::Justification::centredLeft, true);
        }
    }

private:
    int cellWidth() const
    {
        return 176;
    }
    int cellHeight() const
    {
        return 8 + 24 + 2 + lineOf(TypeRole::Caption) + 8;
    }
};

// --- Métricas: tabla de la densidad y escala actuales ---
class MetricsPanel final : public Panel
{
public:
    int heightFor(int width) const override
    {
        const int cols = std::max(1, width / colWidth());
        return ((static_cast<int>(rows().size()) + cols - 1) / cols) * rowHeight();
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const int cols = std::max(1, getWidth() / colWidth());
        int i = 0;
        for (const auto& [k, v] : rows())
        {
            const int x = (i % cols) * colWidth();
            const int y = (i / cols) * rowHeight();
            g.setColour(colour(t.fg3));
            g.setFont(font(TypeRole::Caption));
            g.drawText(k, x, y, colWidth() / 2, rowHeight(), juce::Justification::centredLeft, true);
            g.setColour(colour(t.fg));
            g.setFont(font(TypeRole::ValueSmall));
            g.drawText(v, x + colWidth() / 2, y, colWidth() / 2 - 12, rowHeight(), juce::Justification::centredLeft,
                       true);
            ++i;
        }
    }

private:
    int colWidth() const
    {
        return 300;
    }
    int rowHeight() const
    {
        return lineOf(TypeRole::ValueSmall) + 6;
    }

    std::vector<std::pair<juce::String, juce::String>> rows() const
    {
        const auto& m = metrics();
        const auto n = [](int v) { return juce::String(v) + " px"; };
        return {{"ctl", n(m.ctl)},
                {"gap / margin", n(m.gap) + " / " + n(m.margin)},
                {"barPad / stripPad / cardGap",
                 juce::String(m.barPad) + " / " + juce::String(m.stripPad) + " / " + juce::String(m.cardGap)},
                {"cardFull / cardCompact", juce::String(m.cardFull) + " / " + juce::String(m.cardCompact)},
                {"glyph llena / compacta", juce::String(m.glyphFull) + " / " + juce::String(m.glyphCompact)},
                {"thumbWidth (4:3)", n(m.thumbWidth)},
                {"radio tarjeta / tira", juce::String(m.radiusCard) + " / " + juce::String(m.radiusStrip)},
                {"stripMinWidth", n(m.stripMinWidth)},
                {"paramMin / textMin", juce::String(m.paramMin) + " / " + juce::String(m.textMin)},
                {"meterWidth", n(m.meterWidth)},
                {"outWidth (2 salidas)", n(outWidth(m, 2))},
                {"fader min / max", juce::String(m.faderMin) + " / " + juce::String(m.faderMax)},
                {"valueLine", n(m.valueLine)},
                {"cromo de ventana wc", n(windowChrome(m))},
                {"cromo de tira sc", n(stripChrome(m))},
                {"em del cuerpo (body)", n(typeToken(TypeRole::BodyStrong, density(), textScale()).emPx)}};
    }
};

/// Sección de salida de ejemplo: cabecera con `sum`, dos medidores y el pico compartido encima.
class OutputSection final : public DesignComponent
{
public:
    OutputSection()
    {
        for (auto* m : {&left, &right})
            addAndMakeVisible(*m);
        left.setLabel("1");
        right.setLabel("2");
        left.setLevels({-9.0f, -14.0f});
        left.setHoldDb(-6.2f);
        right.setLevels({-11.0f, -17.0f});
        right.setHoldDb(-8.0f);
    }

    static int heightFor(const LayoutMetrics& m)
    {
        return 4 * m.ctl + 2 * m.stripPad + m.valueLine;
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const float radius = static_cast<float>(metrics().radiusStrip);
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), radius);
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), radius, 1.0f);
        const int pad = metrics().stripPad;
        const int ctl = metrics().ctl;
        const int icon = std::min(24, ctl / 2 + 4);
        drawIcon(g, Icon::Sum,
                 {static_cast<float>(pad + 2), (static_cast<float>(ctl) - static_cast<float>(icon)) * 0.5f,
                  static_cast<float>(icon), static_cast<float>(icon)},
                 colour(t.fg));
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::Heading));
        g.drawText(juce::String::fromUTF8("Salida"), pad + icon + 8, 0, getWidth() - 2 * pad - icon - 8, ctl,
                   juce::Justification::centredLeft, true);
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::ValueSmall));
        const int y = ctl;
        g.drawText(ws(formatDbText(-6.2)), pad, y, getWidth() - 2 * pad, lineOf(TypeRole::ValueSmall),
                   juce::Justification::centred, false);
    }

    void resized() override
    {
        const auto& m = metrics();
        const int pad = m.stripPad;
        const int top = m.ctl + lineOf(TypeRole::ValueSmall) + 2;
        const int h = getHeight() - top - pad;
        const int pair = 2 * m.meterWidth + 4;
        const int x = (getWidth() - pair) / 2;
        left.setBounds(x, top, m.meterWidth, h);
        right.setBounds(x + m.meterWidth + 4, top, m.meterWidth, h);
    }

    BigMeter left, right;
};

/// Imagen de ejemplo para la miniatura de la tarjeta (4:3, procedural: sin recursos de terceros).
juce::Image sampleThumbnail(juce::Colour a, juce::Colour b)
{
    juce::Image img(juce::Image::ARGB, 128, 96, true);
    juce::Graphics g(img);
    g.setGradientFill(juce::ColourGradient(a, 0.0f, 0.0f, b, 128.0f, 96.0f, false));
    g.fillAll();
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.fillRoundedRectangle(14.0f, 16.0f, 100.0f, 64.0f, 6.0f);
    g.setColour(juce::Colours::white.withAlpha(0.85f));
    for (int i = 0; i < 5; ++i)
        g.fillEllipse(24.0f + static_cast<float>(i) * 18.0f, 30.0f + static_cast<float>((i * 7) % 20), 10.0f, 10.0f);
    return img;
}

juce::String percentText(float norm)
{
    return juce::String::fromUTF8(formatPercentText(static_cast<double>(norm)).c_str()); // WS-140
}
// --- Temas (WS-116 b): una fila por tema con sus fichas de color y los mismos componentes ---
class ThemeRow final : public Panel
{
public:
    explicit ThemeRow(ThemeMode rowMode) : rowMode_(rowMode)
    {
        auto add = [this](std::unique_ptr<juce::Component> c, Kind kind)
        {
            addAndMakeVisible(*c);
            cells_.push_back({c.get(), kind});
            owned_.push_back(std::move(c));
        };
        const auto card = [&](const char* name, const char* vendor, CardState st, PluginFamily fam, float db)
        {
            auto c = std::make_unique<PluginCard>();
            PluginCardModel pm;
            pm.name = name;
            pm.format = "VST3";
            pm.vendor = vendor;
            pm.latencyMs = 0.4;
            pm.state = st;
            pm.family = fam;
            pm.activityDb = db;
            c->setForm(CardForm::Full);
            c->setModel(pm);
            return c;
        };
        add(card("EQ voz", "Eclipse", CardState::Active, PluginFamily::EqFilter, -18.0f), Kind::Card);
        add(card("Compresor", "Nova", CardState::Bypass, PluginFamily::Dynamics, -60.0f), Kind::Card);
        struct B
        {
            Icon icon;
            const char* text;
            ButtonTone tone;
            bool toggleable, toggled;
        };
        const B buttons[] = {{Icon::Settings, "", ButtonTone::Neutral, false, false},
                             {Icon::Lock, "", ButtonTone::Neutral, true, true},
                             {Icon::Add,
                              "A\xc3\xb1"
                              "adir",
                              ButtonTone::Accent, false, false},
                             {Icon::Bypass, "", ButtonTone::Bypass, true, true},
                             {Icon::Error, "", ButtonTone::Danger, true, true}};
        for (const auto& b : buttons)
        {
            auto btn = std::make_unique<IconButton>();
            btn->setIcon(b.icon);
            btn->setText(juce::String::fromUTF8(b.text));
            btn->setTone(b.tone);
            btn->setToggleable(b.toggleable);
            btn->setToggled(b.toggled);
            btn->setAccessibleName(juce::String::fromUTF8("Bot\xc3\xb3n de ejemplo"));
            add(std::move(btn), b.text[0] != '\0' ? Kind::WideButton : Kind::Button);
        }
        for (const auto& lv : {std::pair<MeterLevels, float>{{-24.0f, -30.0f}, -22.0f},
                               std::pair<MeterLevels, float>{{-3.0f, -9.0f}, -3.0f}})
        {
            auto meter = std::make_unique<BigMeter>();
            meter->setReadoutVisible(true);
            meter->setLevels(lv.first);
            meter->setHoldDb(lv.second);
            add(std::move(meter), Kind::Meter);
        }
        auto fader = std::make_unique<BigFader>();
        fader->setValueDb(-6.0f);
        add(std::move(fader), Kind::Fader);
    }

    ~ThemeRow() override
    {
        for (auto& c : owned_)
            removeChildComponent(c.get());
    }

    int heightFor(int width) const override
    {
        return flow(width, false);
    }

    void resized() override
    {
        flow(getWidth(), true);
    }

    void paint(juce::Graphics& g) override
    {
        const auto t = tokensFor(rowMode_);
        const auto lm = rowLayout();
        g.fillAll(colour(t.bg));
        g.setColour(colour(t.line));
        g.drawRect(getLocalBounds(), 1);
        const int pad = lm.gap;
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::Heading));
        g.drawText(themeLabel(), pad, pad, getWidth() - 2 * pad, lineOf(TypeRole::Heading),
                   juce::Justification::centredLeft, true);
        g.setColour(colour(t.fg3));
        g.setFont(font(TypeRole::Caption));
        g.drawText(themeNote(), pad, pad + lineOf(TypeRole::Heading), getWidth() - 2 * pad, lineOf(TypeRole::Caption),
                   juce::Justification::centredLeft, true);
        // Fichas: 9 tokens clave, 12 colores de canal y 8 familias, con el trazo `lineStrong` del tema.
        const auto chips = chipColours();
        const int cols = std::max(1, (getWidth() - 2 * pad) / (kChip + 4));
        int i = 0;
        for (const auto c : chips)
        {
            const auto r = juce::Rectangle<float>(static_cast<float>(pad + (i % cols) * (kChip + 4)),
                                                  static_cast<float>(chipTop() + (i / cols) * (kChip + 4)),
                                                  static_cast<float>(kChip), static_cast<float>(kChip));
            g.setColour(colour(c));
            g.fillRoundedRectangle(r, static_cast<float>(lm.radiusCard));
            g.setColour(colour(t.lineStrong));
            g.drawRoundedRectangle(r.reduced(0.5f), static_cast<float>(lm.radiusCard), 1.0f);
            ++i;
        }
    }

protected:
    void styleChanged() override
    {
        for (auto& c : owned_)
            if (auto* d = dynamic_cast<DesignComponent*>(c.get()))
                d->setStyle(rowMode_, density(), textScale());
        resized();
    }
    [[nodiscard]] bool cascadesStyle() const override
    {
        return false; // cada fila conserva su tema
    }

private:
    static constexpr int kChip = 28;
    enum class Kind
    {
        Card,
        Button,
        WideButton,
        Meter,
        Fader
    };
    struct Cell
    {
        juce::Component* comp;
        Kind kind;
    };
    static juce::Point<int> sizeOf(Kind kind, const LayoutMetrics& lm)
    {
        switch (kind)
        {
        case Kind::Card:
            return {cardWidth(lm), PluginCard::heightFor(lm, CardForm::Full)};
        case Kind::Button:
            return {lm.ctl, lm.ctl};
        case Kind::WideButton:
            return {3 * lm.ctl, lm.ctl};
        case Kind::Meter:
            return {std::max(lm.meterWidth + 24, 56), faderHeight(lm)};
        case Kind::Fader:
            return {96, faderHeight(lm)};
        }
        return {lm.ctl, lm.ctl};
    }

    LayoutMetrics rowLayout() const
    {
        return layoutForTheme(rowMode_, density(), textScale());
    }
    static int cardWidth(const LayoutMetrics& lm)
    {
        return std::max(lm.stripMinWidth + 60, 280);
    }
    static int faderHeight(const LayoutMetrics& lm)
    {
        return 3 * lm.ctl + lm.valueLine;
    }
    juce::String themeLabel() const
    {
        return juce::String::fromUTF8(gen::kThemeLabels[themeIndex(rowMode_)]);
    }
    juce::String themeNote() const
    {
        const auto f = finishFor(rowMode_);
        const auto lm = rowLayout();
        const std::string s = "radio " + std::to_string(lm.radiusCard) + " / " + std::to_string(lm.radiusStrip) +
                              " \xc2\xb7 borde " + std::to_string(f.cardBorderPx) + " px \xc2\xb7 medidor " +
                              (f.meterSegmented ? "segmentado" : "continuo") + " \xc2\xb7 relleno " +
                              (f.neutralFill ? "neutro" : "de acento");
        return juce::String::fromUTF8(s.c_str());
    }
    std::vector<std::uint32_t> chipColours() const
    {
        const auto t = tokensFor(rowMode_);
        std::vector<std::uint32_t> out{t.surface, t.surface2, t.surface3, t.accent,   t.ok,
                                       t.danger,  t.bypass,   t.lock,     t.meterWarn};
        for (const auto c : channelColoursFor(rowMode_))
            out.push_back(c);
        for (int f = 0; f < 8; ++f)
            out.push_back(familyColour(rowMode_, static_cast<PluginFamily>(f)));
        return out;
    }
    int chipTop() const
    {
        const auto lm = rowLayout();
        return lm.gap + lineOf(TypeRole::Heading) + lineOf(TypeRole::Caption) + lm.gap;
    }
    int chipsHeight(int width) const
    {
        const auto lm = rowLayout();
        const int cols = std::max(1, (width - 2 * lm.gap) / (kChip + 4));
        const int rows = (static_cast<int>(chipColours().size()) + cols - 1) / cols;
        return rows * (kChip + 4);
    }
    int flow(int width, bool apply) const
    {
        const auto lm = rowLayout();
        const int pad = lm.gap;
        int y = chipTop() + chipsHeight(width) + pad;
        int x = pad;
        int rowH = 0;
        for (const auto& c : cells_)
        {
            const auto size = sizeOf(c.kind, lm);
            const int w = std::min(size.x, std::max(1, width - 2 * pad));
            if (x > pad && x + w > width - pad)
            {
                y += rowH + pad;
                x = pad;
                rowH = 0;
            }
            if (apply)
                c.comp->setBounds(x, y, w, size.y);
            x += w + pad;
            rowH = std::max(rowH, size.y);
        }
        return y + rowH + pad;
    }

    ThemeMode rowMode_;
    std::vector<std::unique_ptr<juce::Component>> owned_;
    std::vector<Cell> cells_;
};
} // namespace

struct DesignGallery::Item
{
    enum class Kind
    {
        Title,
        Note,
        Component,
        Panel,
        Break
    };
    Kind kind = Kind::Break;
    juce::String text;
    juce::Component* comp = nullptr;
    Panel* panel = nullptr;
    juce::String label; // rótulo sobre un componente
    int w = 0, h = 0;
};

DesignGallery::DesignGallery()
{
    setOpaque(true);
}

DesignGallery::~DesignGallery()
{
    owned_.clear(); // los componentes escuchan a los motores simulados: primero ellos
    keepAlive_.clear();
}

const char* DesignGallery::pageName(DesignPage page) noexcept
{
    switch (page)
    {
    case DesignPage::Colors:
        return "Colores";
    case DesignPage::Typography:
        return "Tipograf\xc3\xad"
               "a";
    case DesignPage::Icons:
        return "Iconos";
    case DesignPage::Metrics:
        return "M\xc3\xa9tricas";
    case DesignPage::PluginCard:
        return "Tarjeta de plugin";
    case DesignPage::MiniPanel:
        return "Mini-panel";
    case DesignPage::MoreCard:
        return "+N m\xc3\xa1s";
    case DesignPage::Controls:
        return "Controles";
    case DesignPage::Output:
        return "Salida y fader";
    case DesignPage::Strips:
        return "Tiras con datos";
    case DesignPage::Themes:
        return "Temas";
    }
    return "";
}

const char* DesignGallery::pageSlug(DesignPage page) noexcept
{
    switch (page)
    {
    case DesignPage::Colors:
        return "colores";
    case DesignPage::Typography:
        return "tipografia";
    case DesignPage::Icons:
        return "iconos";
    case DesignPage::Metrics:
        return "metricas";
    case DesignPage::PluginCard:
        return "tarjeta";
    case DesignPage::MiniPanel:
        return "minipanel";
    case DesignPage::MoreCard:
        return "masn";
    case DesignPage::Controls:
        return "controles";
    case DesignPage::Output:
        return "salida";
    case DesignPage::Strips:
        return "tiras";
    case DesignPage::Themes:
        return "temas";
    }
    return "";
}

void DesignGallery::setPage(DesignPage page)
{
    page_ = page;
    rebuild();
}

void DesignGallery::styleChanged()
{
    rebuild();
}

std::vector<DesignComponent*> DesignGallery::auditedComponents() const
{
    std::vector<DesignComponent*> out;
    const auto walk = [&out](auto&& self, juce::Component& c) -> void
    {
        for (auto* child : c.getChildren())
        {
            if (!child->isVisible())
                continue;
            if (auto* d = dynamic_cast<DesignComponent*>(child); d != nullptr && dynamic_cast<Panel*>(child) == nullptr)
                out.push_back(d);
            self(self, *child);
        }
    };
    walk(walk, const_cast<DesignGallery&>(*this));
    return out;
}

void DesignGallery::rebuild()
{
    items_.clear();
    titles_.clear();
    for (auto& c : owned_)
        removeChildComponent(c.get());
    owned_.clear();
    keepAlive_.clear(); // los motores simulados, después de los componentes que los escuchan

    const auto& m = metrics();
    const auto mode = themeMode();
    const auto dens = density();
    const auto scale = textScale();

    const auto title = [this](const juce::String& text)
    {
        auto it = std::make_shared<Item>();
        it->kind = Item::Kind::Title;
        it->text = text;
        items_.push_back(it);
    };
    const auto note = [this](const juce::String& text)
    {
        auto it = std::make_shared<Item>();
        it->kind = Item::Kind::Note;
        it->text = text;
        items_.push_back(it);
    };
    const auto lineBreak = [this]
    {
        auto it = std::make_shared<Item>();
        it->kind = Item::Kind::Break;
        items_.push_back(it);
    };
    const auto place = [&](std::unique_ptr<juce::Component> c, int w, int h,
                           const juce::String& label = {}) -> juce::Component*
    {
        auto* raw = c.get();
        if (auto* d = dynamic_cast<DesignComponent*>(raw))
            d->setStyle(mode, dens, scale);
        addAndMakeVisible(raw);
        auto it = std::make_shared<Item>();
        it->kind = Item::Kind::Component;
        it->comp = raw;
        it->label = label;
        it->w = w;
        it->h = h;
        items_.push_back(it);
        owned_.push_back(std::move(c));
        return raw;
    };
    const auto placePanel = [&](std::unique_ptr<Panel> p)
    {
        auto* raw = p.get();
        raw->setStyle(mode, dens, scale);
        addAndMakeVisible(raw);
        auto it = std::make_shared<Item>();
        it->kind = Item::Kind::Panel;
        it->comp = raw;
        it->panel = raw;
        items_.push_back(it);
        owned_.push_back(std::move(p));
    };
    const auto u = [](const char* s) { return juce::String::fromUTF8(s); };

    const int cardW = std::max(m.stripMinWidth + 80, 300);
    const int narrowCardW = m.stripMinWidth - 2 * m.stripPad; // ancho de una tarjeta dentro de ella

    switch (page_)
    {
    case DesignPage::Themes:
        title(u("Los cinco temas con los mismos componentes (WS-116 b; valores en tools/themes/themes.json)"));
        note(u("Estudio es el de por defecto. Cada fila usa los tokens, los 12 colores de canal, las 8 familias y las "
               "reglas de acabado de su tema."));
        for (const auto theme : kAllThemes)
            placePanel(std::make_unique<ThemeRow>(theme));
        break;
    case DesignPage::Colors:
        title(u("Tokens de color (ADR-0010, anexo B)"));
        note(u("Texto >= 4,5:1 y bordes/foco/medidor >= 3:1 sobre las cuatro superficies; lo comprueba un test."));
        placePanel(std::make_unique<SwatchPanel>());
        break;
    case DesignPage::Typography:
        title(u("Escala tipogr\xc3\xa1"
                "fica en px de em / alto de l\xc3\xadnea (IBM Plex)"));
        note(u("Sans para todo; Mono SemiBold s\xc3\xb3lo para valores que se operan. El tama\xc3\xb1o de texto "
               "multiplica y redondea."));
        placePanel(std::make_unique<TypePanel>());
        break;
    case DesignPage::Icons:
        title(u("45 iconos propios en rejilla de 24 px a 16, 20 y 24 px"));
        placePanel(std::make_unique<IconPanel>());
        break;
    case DesignPage::Metrics:
        title(u("M\xc3\xa9tricas de la densidad y el tama\xc3\xb1o de texto actuales"));
        placePanel(std::make_unique<MetricsPanel>());
        break;

    case DesignPage::PluginCard:
    {
        struct Spec
        {
            const char* label;
            PluginCardModel model;
            bool open = false;
        };
        std::vector<Spec> specs;
        const auto make =
            [](const char* name, const char* format, const char* vendor, double lat, CardState st, PluginFamily fam)
        {
            PluginCardModel pm;
            pm.name = name;
            pm.format = format;
            pm.vendor = vendor;
            pm.latencyMs = lat;
            pm.state = st;
            pm.family = fam;
            return pm;
        };
        {
            auto a = make("EQ voz", "CLAP", "Eclipse", 0.4, CardState::Active, PluginFamily::EqFilter);
            a.activityDb = -18.0f;
            specs.push_back({"Activo", a});
            auto th = make("Reverb sala grande", "VST3", "Plata", 2.1, CardState::Active, PluginFamily::Reverb);
            th.activityDb = -9.0f;
            th.thumbnail = sampleThumbnail(juce::Colour(0xff355c7d), juce::Colour(0xffc06c84));
            specs.push_back({"Activo con miniatura", th});
            auto clip = make("Limitador", "VST3", "Nova", 1.0, CardState::Active, PluginFamily::Dynamics);
            clip.activityDb = 0.0f;
            clip.clipping = true;
            specs.push_back({"Activo en clip", clip});
            specs.push_back(
                {"En bypass", make("Compresor", "VST3", "Nova", 0.0, CardState::Bypass, PluginFamily::Dynamics)});
            specs.push_back(
                {"Cargando", make("Pro-Q 4", "VST3", "FabFilter", -1.0, CardState::Loading, PluginFamily::EqFilter)});
            specs.push_back(
                {"Fallo", make("Delay cinta", "AU", "Retro", -1.0, CardState::Failed, PluginFamily::DelayMod)});
            auto fail2 = make("Plugin antiguo", "VST3", "Desconocido", -1.0, CardState::Failed, PluginFamily::Other);
            fail2.reason = "No est\xc3\xa1 en el cat\xc3\xa1logo";
            specs.push_back({"Fallo: motivo", fail2});
            specs.push_back({"Salida saneada",
                             make("Saturador", "CLAP", "Calor", 0.2, CardState::Sanitized, PluginFamily::Saturation)});
            specs.push_back({"Inactivo", make("TDR Nova", "VST3", "Tokyo Dawn", -1.0, CardState::Inactive,
                                              PluginFamily::EqFilter)});
            auto pinned = make("Afinador", "CLAP", "Tune", 5.3, CardState::Active, PluginFamily::Pitch);
            pinned.pinned = true;
            pinned.position = 3;
            pinned.activityDb = -30.0f;
            specs.push_back({"Fijado, con posici\xc3\xb3n", pinned});
            auto open = make("Compresor de voz", "VST3", "Nova", 0.4, CardState::Active, PluginFamily::Dynamics);
            open.activityDb = -12.0f;
            specs.push_back({"Abierta (mini-panel)", open, true});
        }
        for (const bool full : {true, false})
        {
            title(u(full ? "Tarjeta llena" : "Tarjeta compacta"));
            for (const auto& s : specs)
            {
                auto card = std::make_unique<PluginCard>();
                card->setStyle(mode, dens, scale);
                card->setForm(full ? CardForm::Full : CardForm::Compact);
                card->setModel(s.model);
                card->setOpen(s.open);
                auto* raw = card.get();
                raw->onBypass = [raw](bool on)
                {
                    auto pm = raw->model();
                    pm.state = on ? CardState::Bypass : CardState::Active;
                    raw->setModel(pm);
                };
                raw->onActivate = [raw] { raw->setOpen(!raw->isOpen()); };
                place(std::move(card), cardW, PluginCard::heightFor(m, full ? CardForm::Full : CardForm::Compact),
                      u(s.label));
            }
            lineBreak();
        }
        title(
            u("Ancho m\xc3\xadnimo de tira: el bot\xc3\xb3n de m\xc3\xa1s acciones se oculta si el texto quedar\xc3\xad"
              "a por debajo de textMin"));
        for (const bool full : {true, false})
        {
            auto card = std::make_unique<PluginCard>();
            card->setStyle(mode, dens, scale);
            card->setForm(full ? CardForm::Full : CardForm::Compact);
            auto pm = specs[0].model;
            pm.name = "EQ de voz principal";
            pm.position = 2;
            card->setModel(pm);
            place(std::move(card), narrowCardW, PluginCard::heightFor(m, full ? CardForm::Full : CardForm::Compact),
                  u(full ? "Llena, ancho m\xc3\xadnimo" : "Compacta, ancho m\xc3\xadnimo"));
        }
        break;
    }

    case DesignPage::MiniPanel:
    {
        const auto params = []
        {
            std::vector<ParamModel> p;
            const auto cont = [&p](const char* name, const char* text, float norm, bool bip = false)
            {
                ParamModel pm;
                pm.name = name;
                pm.valueText = text;
                pm.norm = norm;
                pm.defaultNorm = bip ? 0.5f : 0.0f;
                pm.bipolar = bip;
                p.push_back(pm);
            };
            cont("Umbral",
                 "\xe2\x88\x92"
                 "18,0 dB",
                 0.45f);
            cont("Ratio", "3,0:1", 0.3f);
            cont("Ataque", "12 ms", 0.2f);
            cont("Mezcla", "100 %", 1.0f);
            cont("Salida", "+1,5 dB", 0.62f, true);
            cont("Release", "80 ms", 0.35f);
            ParamModel tg;
            tg.name = "Auto";
            tg.valueText = "S\xc3\xad";
            tg.norm = 1.0f;
            tg.kind = ParamKind::Toggle;
            p.push_back(tg);
            ParamModel ch;
            ch.name = "Modo";
            ch.valueText = "Suave";
            ch.norm = 0.5f;
            ch.kind = ParamKind::Choice;
            ch.choiceCount = 3;
            p.push_back(ch);
            return p;
        };
        const int wide = 2 * m.paramMin + m.gap + 2 * m.stripPad + 8;
        struct Variant
        {
            const char* label;
            int count;
            int width;
            bool showMore;
            bool unavailable;
        };
        const Variant variants[] = {{"2 par\xc3\xa1metros, 1 columna", 2, narrowCardW, true, false},
                                    {"4 par\xc3\xa1metros, 1 columna", 4, narrowCardW, false, false},
                                    {"4 par\xc3\xa1metros, 2 columnas", 4, wide, true, false},
                                    {"8 par\xc3\xa1metros, 2 columnas", 8, wide, true, false},
                                    {"Plugin no listo (\xe2\x80\x94)", 4, wide, false, true}};
        for (const auto& v : variants)
        {
            auto panel = std::make_unique<MiniPanel>();
            panel->setStyle(mode, dens, scale);
            auto p = params();
            p.resize(static_cast<std::size_t>(v.count));
            if (v.unavailable)
                for (auto& x : p)
                {
                    x.available = false;
                    x.norm = 0.0f;
                }
            panel->setParams(std::move(p));
            panel->setShowMoreButton(v.showMore);
            auto* raw = panel.get();
            raw->onParamChanged = [raw](int index, float norm)
            {
                auto pm = raw->bar(index).param();
                if (pm.kind == ParamKind::Continuous)
                    pm.valueText = percentText(norm).toStdString();
                else if (pm.kind == ParamKind::Toggle)
                    pm.valueText = norm >= 0.5f ? "S\xc3\xad" : "No";
                else
                {
                    static const char* names[] = {"Duro", "Suave", "Medio"};
                    pm.valueText = names[std::clamp(static_cast<int>(std::lround(norm * 2.0f)), 0, 2)];
                }
                pm.norm = norm;
                raw->bar(index).setParam(pm);
            };
            const int cols = MiniPanel::columnsFor(v.width, m);
            place(std::move(panel), v.width, MiniPanel::heightFor(v.count, cols, m), u(v.label));
        }
        break;
    }

    case DesignPage::MoreCard:
    {
        struct Variant
        {
            const char* label;
            MoreSummary summary;
            int width;
        };
        std::vector<Variant> variants;
        {
            MoreSummary full;
            full.hidden = 3;
            full.bypassed = 1;
            full.failed = 1;
            full.latencyMs = 2.4;
            full.positions = {4, 5, 7};
            variants.push_back({"Con todo el resumen", full, cardW + 140});
            variants.push_back({"El mismo, ancho de tarjeta", full, cardW});
            variants.push_back({"El mismo, ancho m\xc3\xadnimo de tira", full, narrowCardW});
            MoreSummary simple;
            simple.hidden = 1;
            variants.push_back({"Un solo oculto, sin resumen", simple, cardW});
            MoreSummary failing;
            failing.hidden = 2;
            failing.failed = 2;
            failing.positions = {5, 6};
            variants.push_back({"Con fallos", failing, cardW});
            MoreSummary show = full;
            show.showMode = true;
            variants.push_back({"Con SHOW activo: \xe2\x80\x9c"
                                "Abrir\xe2\x80\x9d",
                                show, cardW + 140});
        }
        for (const auto& v : variants)
        {
            auto card = std::make_unique<MoreCard>();
            card->setStyle(mode, dens, scale);
            card->setSummary(v.summary);
            place(std::move(card), v.width, m.cardCompact, u(v.label));
        }
        break;
    }

    case DesignPage::Controls:
    {
        title(u("Bot\xc3\xb3n de icono (\xe2\x89\xa5 ctl x ctl; nada depende de hover)"));
        struct B
        {
            const char* label;
            Icon icon;
            const char* text;
            ButtonTone tone;
            bool toggleable;
            bool toggled;
            bool enabled;
            bool trailing;
        };
        const B buttons[] = {
            {"Reposo", Icon::Settings, "", ButtonTone::Neutral, false, false, true, false},
            {"Encendido", Icon::Lock, "", ButtonTone::Neutral, true, true, true, false},
            {"Acci\xc3\xb3n principal", Icon::Add,
             "A\xc3\xb1"
             "adir",
             ButtonTone::Accent, false, false, true, false},
            {"Bypass encendido", Icon::Bypass, "", ButtonTone::Bypass, true, true, true, false},
            {"Peligro encendido", Icon::Error, "", ButtonTone::Danger, true, true, true, false},
            {"Desactivado", Icon::Copy, "", ButtonTone::Neutral, false, false, false, false},
            {"Con texto", Icon::Folder, "Carpeta", ButtonTone::Neutral, false, false, true, false},
            {"Texto y flecha", Icon::ChevronRight, "Abrir todo", ButtonTone::Neutral, false, false, true, true},
            {"Atr\xc3\xa1s", Icon::Back, "", ButtonTone::Neutral, false, false, true, false},
            {"M\xc3\xa1s", Icon::More, "", ButtonTone::Neutral, false, false, true, false}};
        for (const auto& b : buttons)
        {
            auto btn = std::make_unique<IconButton>();
            btn->setStyle(mode, dens, scale);
            btn->setIcon(b.icon);
            btn->setText(u(b.text));
            btn->setTone(b.tone);
            btn->setToggleable(b.toggleable);
            btn->setToggled(b.toggled);
            btn->setEnabled(b.enabled);
            btn->setIconTrailing(b.trailing);
            btn->setAccessibleName(u(b.label));
            const int w = btn->idealWidth();
            place(std::move(btn), std::max(w, m.ctl), m.ctl, u(b.label));
        }
        lineBreak();
        title(u("Etiquetas de estado (siempre icono y palabra)"));
        struct C
        {
            ChipKind kind;
            const char* text;
        };
        const C chips[] = {{ChipKind::Neutral, "Informaci\xc3\xb3n"},
                           {ChipKind::Ok, "Dentro"},
                           {ChipKind::Warn, "Cerca del l\xc3\xadmite"},
                           {ChipKind::Danger, "Excede"},
                           {ChipKind::Bypass, "En bypass"},
                           {ChipKind::Lock, "SHOW activo"}};
        for (const auto& c : chips)
        {
            auto chip = std::make_unique<StateChip>();
            chip->setStyle(mode, dens, scale);
            chip->setKind(c.kind);
            chip->setText(u(c.text));
            const int w = chip->idealWidth();
            const int h = chip->chipHeight();
            place(std::move(chip), w, h);
        }
        lineBreak();
        title(u("Barra de presupuesto de latencia"));
        struct D
        {
            const char* label;
            float budget;
            double used;
        };
        const D bars[] = {{"Dentro", 5.0f, 1.2},
                          {"Cerca del l\xc3\xadmite", 5.0f, 4.2},
                          {"Excede", 5.0f, 6.3},
                          {"Sin presupuesto (no se dibuja)", 0.0f, 1.0}};
        for (const auto& d : bars)
        {
            auto bar = std::make_unique<BudgetBarView>();
            bar->setStyle(mode, dens, scale);
            bar->setBudget(d.budget, d.used);
            const int h = std::max(bar->preferredHeight(), m.ctl / 2);
            place(std::move(bar), 260, h, u(d.label));
        }
        break;
    }

    case DesignPage::Output:
    {
        title(u("Fader grande (valor Mono arriba, marcas 0 \xe2\x88\x92"
                "12 \xe2\x88\x92"
                "24 \xe2\x88\x92"
                "48 dB)"));
        const int faderH = 4 * m.ctl + m.valueLine;
        const float values[] = {0.0f, -6.0f, -24.0f};
        for (const float v : values)
        {
            auto fader = std::make_unique<BigFader>();
            fader->setStyle(mode, dens, scale);
            fader->setValueDb(v);
            const int w = std::max(fader->minWidth() + 28, 96);
            place(std::move(fader), w, faderH,
                  juce::String::fromUTF8(formatDbText(static_cast<double>(v), 1, true).c_str()) + " dB");
        }
        lineBreak();
        title(u("Medidor grande (pozo oscuro en los dos temas; pico retenido y clip)"));
        struct M
        {
            const char* label;
            MeterLevels levels;
            float hold;
            bool clip;
            const char* number;
        };
        const M meters[] = {{"Silencio", {kMinDb, kMinDb}, kMinDb, false, "1"},
                            {"Se\xc3\xb1"
                             "al",
                             {-24.0f, -30.0f},
                             -22.0f,
                             false,
                             "2"},
                            {"Ca"
                             "liente",
                             {-3.0f, -9.0f},
                             -3.0f,
                             false,
                             "3"},
                            {"Clip", {1.0f, -2.0f}, 1.0f, true, "4"}};
        for (const auto& mm : meters)
        {
            auto meter = std::make_unique<BigMeter>();
            meter->setStyle(mode, dens, scale);
            meter->setReadoutVisible(true);
            meter->setLabel(mm.number);
            meter->setLevels(mm.levels);
            meter->setHoldDb(mm.hold);
            meter->setClip(mm.clip);
            const int w = std::max(meter->preferredWidth(), m.meterWidth) + 20;
            place(std::move(meter), w, faderH, u(mm.label));
        }
        lineBreak();
        title(u("Secci\xc3\xb3n de salida (2 salidas)"));
        place(std::make_unique<OutputSection>(), outWidth(m, 2), OutputSection::heightFor(m));
        break;
    }

    case DesignPage::Strips:
    {
        // WS-073: la zona de tarjetas de una tira sobre el motor simulado. Cada tira tiene su propio MockEngine (la
        // fuente sólo admite un oyente). `Hc` es el alto de cliente de la ventana; el reparto sale de `layoutStrip`.
        const int pageW = getWidth() >= 400 ? getWidth() : 1280;
        const int innerW = pageW - 2 * m.margin;
        const int stripW = std::clamp((innerW - 3 * m.gap) / 4, m.stripMinWidth, 420);

        struct Spec
        {
            const char* label;
            const char* channel;
            std::vector<const char*> plugins;
            int hc = 786;
            int open = -1;
            int pinned = -1;
            bool show = false;
            bool thumbs = true;
            std::function<void(MockEngine&, const std::vector<PluginId>&)> setup;
            int width = 0; ///< 0 = el ancho de tira de la página
        };
        const auto build = [&](const Spec& spec)
        {
            auto engine = std::make_shared<MockEngine>(SessionModel{}, EditionLimits::unlimited());
            (void)engine->addChannel(spec.channel);
            const auto channel = engine->state().channels.back().id;
            for (const char* name : spec.plugins)
                (void)engine->addPlugin(channel, name);
            std::vector<PluginId> ids;
            for (const auto& slot : engine->state().channels.back().slots)
                ids.push_back(slot.id);
            auto zone = std::make_unique<CardZone>(*engine);
            zone->setStyle(mode, dens, scale);
            zone->setShowThumbnails(spec.thumbs);
            auto* raw = zone.get();
            engine->setListener([raw](const RackChange& change) { raw->handleChange(change); });
            const int width = spec.width > 0 ? spec.width : stripW;
            if (spec.show)
                (void)engine->setShowMode(true);
            zone->setChannel(channel);
            zone->setWindowContext(spec.hc, width);
            if (spec.setup) // con la zona ya escuchando: «salida silenciada» necesita ver subir el contador
                spec.setup(*engine, ids);
            if (spec.pinned >= 0 && spec.pinned < static_cast<int>(ids.size()))
            {
                auto prefs = std::make_shared<UiPrefs>(); // sólo en memoria: la galería no escribe nada en disco
                prefs->setPinned(engine->state().sessionId, ids[static_cast<std::size_t>(spec.pinned)], true);
                zone->setPrefs(nullptr, prefs.get());
                keepAlive_.push_back(prefs);
            }
            if (spec.open >= 0 && spec.open < static_cast<int>(ids.size()))
                zone->activateCard(ids[static_cast<std::size_t>(spec.open)]);
            const auto size = zone->zoneSize();
            keepAlive_.push_back(engine);
            place(std::move(zone), size.x, size.y, u(spec.label));
        };

        title(u("Cuatro canales (Hc 786): miniatura real, bypass, cargando, fallo y salida silenciada"));
        build({"Voz",
               "Voz",
               {"EQ voz", "Compresor de voz", "Reverb sala"},
               786,
               -1,
               -1,
               false,
               true,
               [](MockEngine& e, const std::vector<PluginId>& ids)
               {
                   e.setThumbnail(ids[0], true);
                   (void)e.setBypass(ids[1], true);
                   e.setSlotInstance(ids[2], SlotInstance::Loading);
               }});
        build({"Guitarra",
               "Guitarra",
               {"Pre guitarra", "Delay cinta"},
               786,
               -1,
               -1,
               false,
               true,
               [](MockEngine& e, const std::vector<PluginId>& ids)
               {
                   e.setThumbnail(ids[0], true);
                   e.setSlotInstance(ids[1], SlotInstance::NotInCatalog);
               }});
        build({"Bajo",
               "Bajo",
               {"Gate", "Comp bajo", "EQ bajo", "Saturador"},
               786,
               -1,
               -1,
               false,
               false,
               [](MockEngine& e, const std::vector<PluginId>& ids)
               {
                   e.setSlotInstance(ids[0], SlotInstance::LoadFailed);
                   e.setNonFiniteBlocks(ids[3], 1);
               }});
        build({"Ambiente", "Ambiente", {"Reverb sala"}, 786});
        lineBreak();

        title(u("Mini-panel abierto con los parametros clave (Hc 786) y la misma tira en SHOW"));
        build({"Mini-panel abierto", "Voz", {"EQ voz", "Compresor de voz", "Reverb sala"}, 786, 1});
        build(
            {"SHOW: el panel sigue operativo", "Voz", {"EQ voz", "Compresor de voz", "Reverb sala"}, 786, 1, -1, true});
        lineBreak();

        title(u("Cadena larga (Hc 690): tarjetas compactas, posiciones, +N, un fijado y el abierto"));
        const std::vector<const char*> longChain = {"Tuner",  "Gate",  "Comp",      "EQ",      "De-esser",
                                                    "Reverb", "Delay", "Limitador", "Afinador"};
        build({"Cadena larga", "Larga", longChain, 690});
        build({"Con el ultimo fijado", "Larga", longChain, 690, -1, 8});
        build({"Con un panel abierto", "Larga", longChain, 690, 3});
        build({"SHOW: +N abre la pantalla del plugin", "Larga", longChain, 690, -1, -1, true});
        lineBreak();

        title(u("Preferencia Miniaturas en el rack = No (la inicial) y poca altura (Hc 640)"));
        build({"Miniaturas: No",
               "Voz",
               {"EQ voz", "Compresor de voz"},
               786,
               -1,
               -1,
               false,
               false,
               [](MockEngine& e, const std::vector<PluginId>& ids) { e.setThumbnail(ids[0], true); }});
        build({"1024 x 640 (tira de 206): sin panel, el toque abre la pantalla",
               "Voz",
               {"EQ voz", "Compresor de voz", "Reverb sala"},
               640,
               1,
               -1,
               false,
               true,
               {},
               206});
        break;
    }
    }

    layoutItems();
    repaint();
}

void DesignGallery::layoutItems()
{
    const auto& m = metrics();
    const int margin = m.margin;
    const int gap = m.gap;
    const int width = std::max(getWidth(), 1);
    const int innerW = std::max(width - 2 * margin, 1);
    int x = margin;
    int y = margin;
    int rowH = 0;
    titles_.clear();
    const int headingLine = lineOf(TypeRole::Heading);
    const int captionLine = lineOf(TypeRole::Caption);

    const auto endRow = [&]
    {
        if (rowH > 0)
            y += rowH + gap;
        rowH = 0;
        x = margin;
    };
    for (const auto& it : items_)
    {
        switch (it->kind)
        {
        case Item::Kind::Title:
            endRow();
            titles_.push_back({{margin, y, innerW, headingLine}, it->text, false});
            y += headingLine + gap;
            break;
        case Item::Kind::Note:
            endRow();
            titles_.push_back({{margin, y, innerW, captionLine}, it->text, true});
            y += captionLine + gap;
            break;
        case Item::Kind::Break:
            endRow();
            break;
        case Item::Kind::Panel:
        {
            endRow();
            const int h = it->panel->heightFor(innerW);
            it->comp->setBounds(margin, y, innerW, h);
            y += h + gap;
            break;
        }
        case Item::Kind::Component:
        {
            const int labelH = it->label.isEmpty() ? 0 : captionLine + 2;
            const int w = std::min(it->w, innerW);
            // La celda es tan ancha como su rótulo (los botones de 44 px no lo recortan).
            const int cellW =
                std::min(std::max(w, labelH > 0 ? textWidth(font(TypeRole::Caption), it->label) + 2 : 0), innerW);
            if (x > margin && x + cellW > width - margin)
                endRow();
            if (labelH > 0)
                titles_.push_back({{x, y, cellW, captionLine}, it->label, true});
            it->comp->setBounds(x, y + labelH, w, it->h);
            x += cellW + gap;
            rowH = std::max(rowH, it->h + labelH);
            break;
        }
        }
    }
    endRow();
    contentHeight_ = y - gap + margin;
    if (items_.empty())
        contentHeight_ = 2 * margin;
}

void DesignGallery::resized()
{
    layoutItems();
}

void DesignGallery::paint(juce::Graphics& g)
{
    const auto& t = tokens();
    g.fillAll(colour(t.bg));
    for (const auto& title : titles_)
    {
        g.setColour(colour(title.note ? t.fg3 : t.fg));
        g.setFont(font(title.note ? TypeRole::Caption : TypeRole::Heading));
        g.drawText(title.text, title.bounds, juce::Justification::centredLeft, true);
    }
}
} // namespace backlinedsp::ui
