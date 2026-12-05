#include "backlinedsp/ui/CortesPanel.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/DesignText.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace backlinedsp::ui
{
namespace
{
using cuts::HistoryFilter;
using cuts::HistoryRow;

constexpr int kCardWidthNormal = 420;
constexpr int kTimerMs = 1000;
constexpr int kRetryMs = 3000;

juce::TextLayout makeLayout(const juce::String& text, const juce::Font& font, juce::Colour colour, float width,
                            juce::Justification just = juce::Justification::topLeft)
{
    juce::AttributedString s;
    s.setJustification(just);
    s.setWordWrap(juce::AttributedString::byWord);
    s.append(text, font, colour);
    juce::TextLayout layout;
    layout.createLayout(s, width);
    return layout;
}

int layoutHeight(const juce::TextLayout& l)
{
    return static_cast<int>(std::ceil(l.getHeight()));
}

int iconSideFor(int ctl)
{
    return std::clamp(ctl / 2, 16, 24);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Filas del historial
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
class HistoryRowsView final : public DesignComponent
{
public:
    HistoryRowsView()
    {
        help::set(*this, "cortes.historial");
        setTitle("Historial de cortes de audio");
    }

    void setRows(std::vector<HistoryRow> rows)
    {
        rows_ = std::move(rows);
    }
    [[nodiscard]] const std::vector<HistoryRow>& rows() const noexcept
    {
        return rows_;
    }
    /// Rectángulo de cada fila en las coordenadas de esta lista (para comprobar el tamaño del objetivo táctil).
    [[nodiscard]] std::vector<juce::Rectangle<int>> rowRects() const
    {
        std::vector<juce::Rectangle<int>> out;
        for (const auto& s : slots_)
            out.push_back(s.rect);
        return out;
    }
    void setSelected(std::uint64_t seq)
    {
        selected_ = seq;
    }
    [[nodiscard]] std::uint64_t selected() const noexcept
    {
        return selected_;
    }
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    /// Rehace los rectángulos con el ancho dado y devuelve el alto.
    int layoutFor(int width)
    {
        const auto& m = metrics();
        const int gap = m.gap;
        const int dotCol = 12 + gap;
        const int timeW = textWidth(font(TypeRole::ValueSmall), "00:00:00") + gap;
        const int textW = std::max(60, width - dotCol - timeW - gap);
        slots_.clear();
        int y = 0;
        for (const auto& r : rows_)
        {
            Slot s;
            s.seq = r.seq;
            s.style = r.style;
            s.time = ws(r.time);
            const auto ink = r.style == HistoryRow::Style::Cut       ? tokens().fg
                             : r.style == HistoryRow::Style::NoCount ? tokens().fg3
                                                                     : tokens().fg2;
            s.text = makeLayout(ws(r.text), font(TypeRole::Body), colour(ink), static_cast<float>(textW));
            s.textX = dotCol + timeW;
            int h = std::max(m.ctl, layoutHeight(s.text) + gap);
            if (r.seq == selected_ && (!r.detail.empty() || !r.extension.empty()))
            {
                // WS-190 (b): tras el detalle del corte, lo que añadan las extensiones de la interfaz (`cutDetail`; la
                // Pro explica quién trabajaba entonces), en su línea.
                std::string detailText = r.detail;
                if (!r.extension.empty())
                    detailText += (detailText.empty() ? "" : "\n") + r.extension;
                s.detail = makeLayout(ws(detailText), font(TypeRole::Caption), colour(tokens().fg3),
                                      static_cast<float>(textW));
                s.detailH = layoutHeight(s.detail);
                h += s.detailH + gap / 2;
            }
            s.rect = {0, y, width, h};
            s.textH = layoutHeight(s.text);
            slots_.push_back(std::move(s));
            y += h;
        }
        return y;
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const int gap = metrics().gap;
        for (const auto& s : slots_)
        {
            const auto r = s.rect;
            if (s.seq == selected_)
            {
                g.setColour(colour(t.surface2));
                g.fillRoundedRectangle(r.toFloat(), static_cast<float>(metrics().radiusCard));
            }
            g.setColour(colour(t.line));
            g.fillRect(r.getX(), r.getBottom() - 1, r.getWidth(), 1);
            const int cy = r.getY() + std::max(metrics().ctl, s.textH + gap) / 2;
            const juce::Rectangle<float> dot(static_cast<float>(gap / 2 + 2), static_cast<float>(cy - 4), 8.0f, 8.0f);
            if (s.style == HistoryRow::Style::Cut)
            {
                g.setColour(colour(t.dangerText));
                g.fillEllipse(dot);
            }
            else if (s.style == HistoryRow::Style::NoCount)
            {
                g.setColour(colour(t.fg3));
                g.drawEllipse(dot.reduced(0.75f), 1.5f);
            }
            else
            {
                drawIcon(g, Icon::Info, dot.expanded(2.0f), colour(t.fg3));
            }
            g.setColour(colour(t.fg2));
            g.setFont(font(TypeRole::ValueSmall));
            g.drawText(s.time, 12 + gap, cy - lineOf(TypeRole::ValueSmall) / 2, s.textX - 12 - gap,
                       lineOf(TypeRole::ValueSmall), juce::Justification::centredLeft, true);
            const int ty = r.getY() + (std::max(metrics().ctl, s.textH + gap) - s.textH) / 2;
            s.text.draw(g, juce::Rectangle<float>(static_cast<float>(s.textX), static_cast<float>(ty),
                                                  static_cast<float>(r.getWidth() - s.textX),
                                                  static_cast<float>(s.textH)));
            if (s.detailH > 0)
            {
                const int dy = r.getY() + std::max(metrics().ctl, s.textH + gap) - gap / 2;
                s.detail.draw(g, juce::Rectangle<float>(static_cast<float>(s.textX), static_cast<float>(dy),
                                                        static_cast<float>(r.getWidth() - s.textX),
                                                        static_cast<float>(s.detailH)));
            }
        }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!getLocalBounds().contains(e.getPosition()) || e.getDistanceFromDragStart() > 6)
            return;
        for (const auto& s : slots_)
            if (s.rect.contains(e.getPosition()))
            {
                if (onRowTapped)
                    onRowTapped(s.seq);
                return;
            }
    }

    std::function<void(std::uint64_t)> onRowTapped;

private:
    struct Slot
    {
        std::uint64_t seq = 0;
        HistoryRow::Style style = HistoryRow::Style::Cut;
        juce::String time;
        juce::TextLayout text, detail;
        int textX = 0, textH = 0, detailH = 0;
        juce::Rectangle<int> rect;
    };
    std::vector<HistoryRow> rows_;
    std::vector<Slot> slots_;
    std::uint64_t selected_ = 0;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Cuerpo desplazable
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
class Body final : public DesignComponent
{
public:
    Body()
    {
        for (auto* z : {&sinceZone_, &overloadZone_, &lateZone_, &driverZone_, &lastZone_, &startupZone_,
                        &interruptZone_, &adviceZone_, &historyZone_})
            addChildComponent(*z);
        reset_.setIcon(Icon::Undo);
        reset_.setText(ws("Poner a cero"));
        reset_.setAccessibleName(ws("Poner a cero el contador de cortes de audio"));
        device_.setIcon(Icon::Io);
        device_.setText(ws("Ir a Dispositivo"));
        device_.setAccessibleName(ws("Ir a Canales, Dispositivo"));
        export_.setIcon(Icon::Folder);
        export_.setText(ws("Exportar informe"));
        export_.setAccessibleName(ws("Exportar informe de diagnóstico"));
        copy_.setIcon(Icon::Copy);
        copy_.setText(ws("Copiar"));
        copy_.setAccessibleName(ws("Copiar resumen de cortes"));
        const std::pair<HistoryFilter, const char*> filters[] = {{HistoryFilter::SinceReset, "Desde el último cero"},
                                                                 {HistoryFilter::CutsOnly, "Solo cortes"},
                                                                 {HistoryFilter::All, "Todo"}};
        for (std::size_t i = 0; i < 3; ++i)
        {
            filterButtons_[i].setText(ws(filters[i].second));
            filterButtons_[i].setAccessibleName(ws(filters[i].second));
            filterButtons_[i].setToggleable(false);
            filterButtons_[i].setNoIcon(true);
            const auto f = filters[i].first;
            filterButtons_[i].onClick = [this, f]
            {
                if (onFilter)
                    onFilter(f);
            };
            help::set(filterButtons_[i], "cortes.filtro");
            addChildComponent(filterButtons_[i]);
        }
        help::set(sinceZone_, "cortes.desde");
        help::set(overloadZone_, "cortes.causa.overload");
        help::set(lateZone_, "cortes.causa.late");
        help::set(driverZone_, "cortes.causa.driver");
        help::set(lastZone_, "cortes.ultimo");
        help::set(startupZone_, "cortes.startup");
        help::set(interruptZone_, "cortes.interrupciones");
        help::set(adviceZone_, "cortes.consejo");
        help::set(historyZone_, "cortes.historial");
        help::set(reset_, "cortes.reset");
        help::set(device_, "cortes.irdispositivo");
        help::set(export_, "cortes.exportar");
        help::set(copy_, "cortes.copiar");
        for (auto* b : {&reset_, &device_, &export_, &copy_})
            addChildComponent(*b);
        addChildComponent(history_);
        reset_.onClick = [this]
        {
            if (onReset)
                onReset();
        };
        device_.onClick = [this]
        {
            if (onDevice)
                onDevice();
        };
        export_.onClick = [this]
        {
            if (onExport)
                onExport();
        };
        copy_.onClick = [this]
        {
            if (onCopy)
                onCopy();
        };
        history_.onRowTapped = [this](std::uint64_t seq)
        {
            if (onRow)
                onRow(seq);
        };
        setWantsKeyboardFocus(false);
    }

    void setModel(const CutsSummary& s, const CortesContext& c, const CutsLog& log, HistoryFilter filter,
                  std::uint64_t selected, std::int64_t now)
    {
        summary_ = s;
        ctx_ = c;
        log_ = log;
        filter_ = filter;
        history_.setSelected(selected);
        now_ = now;
    }

    /// WS-190 (b): detalle extra de un corte que aportan las extensiones (vacío = ninguna).
    std::function<std::string(const CutEntry&)> cutDetail;

    /// Rehace los bloques y los hijos con el ancho dado; devuelve el alto del contenido.
    int layoutFor(int width)
    {
        items_.clear();
        for (auto* c : std::initializer_list<juce::Component*>{
                 &sinceZone_, &overloadZone_, &lateZone_, &driverZone_, &lastZone_, &startupZone_, &interruptZone_,
                 &adviceZone_, &historyZone_, &reset_, &device_, &export_, &copy_, &history_})
            c->setVisible(false);
        for (auto& b : filterButtons_)
            b.setVisible(false);

        const auto& t = tokens();
        const auto& m = metrics();
        const int pad = m.margin;
        const int gap = m.gap;
        const int ctl = m.ctl;
        const int x0 = pad;
        const int W = std::max(120, width - 2 * pad);
        const bool mac = cuts::isMacBackend(ctx_.backend);
        const bool stopped = ctx_.engine == EngineState::Closed;
        int y = pad;

        const auto text = [&](int x, int ty, int w, const std::string& s, TypeRole role, std::uint32_t ink,
                              juce::Justification just = juce::Justification::topLeft) -> int
        {
            Item it;
            it.kind = Item::Text;
            it.text = ws(s);
            it.layout = makeLayout(it.text, font(role), colour(ink), static_cast<float>(w), just);
            const int h = layoutHeight(it.layout);
            it.rect = {x, ty, w, h};
            items_.push_back(std::move(it));
            return h;
        };
        // WS-180 (e): cabecera de sección en mayúsculas espaciadas (los títulos son texto fijo), color secundario.
        const auto header = [&](int x, int ty, int w, const std::string& s, std::uint32_t ink) -> int
        {
            Item it;
            it.kind = Item::Text;
            it.text =
                ws(s); // el texto de lectura (accesibilidad, pruebas) es el original; sólo el dibujo va en mayúsculas
            it.layout = makeLayout(console::headerText(it.text), consoleFont(ConsoleRole::TableHeader), colour(ink),
                                   static_cast<float>(w), juce::Justification::topLeft);
            const int h = layoutHeight(it.layout);
            it.rect = {x, ty, w, h};
            items_.push_back(std::move(it));
            return h;
        };
        const auto fill = [&](juce::Rectangle<int> r, std::uint32_t c, float radius)
        {
            Item it;
            it.kind = Item::Fill;
            it.rect = r;
            it.fill = c;
            it.radius = radius;
            items_.push_back(std::move(it));
        };
        const auto placeButton = [&](IconButton& b, int x, int by, int w)
        {
            b.setBounds(x, by, std::max(w, ctl), ctl);
            b.setVisible(true);
        };
        const auto zone = [&](juce::Component& z, juce::Rectangle<int> r)
        {
            z.setBounds(r);
            z.setVisible(true);
        };

        // 1. Resumen y «desde».
        const auto numText = std::to_string(std::min(summary_.total, cuts::kBarCap));
        const auto numFont = font(TypeRole::ValueLarge);
        const int numW = textWidth(numFont, ws(numText)) + 2;
        const int tx = x0 + numW + gap;
        const int tw = std::max(60, W - numW - gap);
        {
            Item it;
            it.kind = Item::Text;
            it.text = ws(numText);
            it.layout = makeLayout(it.text, numFont, colour(summary_.total > 0 ? t.dangerText : t.fg),
                                   static_cast<float>(numW + 8));
            it.rect = {x0, y, numW + 8, layoutHeight(it.layout)};
            const int numH = it.rect.getHeight();
            items_.push_back(std::move(it));
            int h1 = 0;
            int h2 = 0;
            if (summary_.known && summary_.total == 0)
            {
                h1 = text(tx, y, tw, cuts::emptyText(summary_.since), TypeRole::Body, t.fg);
            }
            else
            {
                h1 = text(tx, y, tw, summary_.total == 1 ? "corte de audio" : "cortes de audio", TypeRole::BodyStrong,
                          t.fg);
                if (summary_.since)
                    h2 = text(tx, y + h1, tw, cuts::sinceText(*summary_.since), TypeRole::Body, t.fg2);
            }
            const int rowH = std::max(numH, h1 + h2);
            zone(sinceZone_, {tx, y, tw, rowH});
            y += rowH + gap;
        }

        if (stopped)
        {
            y += text(x0, y, W, "El audio no está en marcha. Abre un dispositivo en Canales › Dispositivo.",
                      TypeRole::Body, t.fg2) +
                 gap;
            placeButton(device_, x0, y, device_.idealWidth());
            y += ctl + gap;
        }
        else
        {
            if (summary_.known || summary_.total > 0)
            {
                placeButton(reset_, x0, y, reset_.idealWidth());
                reset_.setEnabled(cuts::resetEnabled(summary_));
                if (summary_.known)
                {
                    const int cx = x0 + reset_.getWidth() + gap;
                    Item it;
                    it.kind = Item::Text;
                    it.text = ws("Se guardan en el historial.");
                    it.layout = makeLayout(it.text, font(TypeRole::Caption), colour(t.fg3),
                                           static_cast<float>(std::max(40, W - reset_.getWidth() - gap)));
                    const int h = layoutHeight(it.layout);
                    it.rect = {cx, y + std::max(0, (ctl - h) / 2), std::max(40, W - reset_.getWidth() - gap), h};
                    items_.push_back(std::move(it));
                }
                y += ctl + gap;
            }
            if (!summary_.known)
            {
                y +=
                    text(x0, y, W,
                         "Este motor no distingue la causa de los cortes. Actualiza BacklineDSP para ver el desglose y "
                         "el historial.",
                         TypeRole::Body, t.fg2) +
                    gap;
            }
            else
            {
                y += text(x0, y, W,
                          "Los cortes de los primeros 2 s y los parones del sistema no se suman aquí (ver abajo).",
                          TypeRole::Caption, t.fg3) +
                     gap * 2;

                // 2. Desglose por causa: siempre las tres filas.
                const auto dominant = cuts::dominantCause(summary_);
                const int numColW = textWidth(font(TypeRole::Value), "0000");
                const std::array<std::pair<cuts::Cause, juce::Component*>, 3> causes = {
                    std::make_pair(cuts::Cause::Overload, static_cast<juce::Component*>(&overloadZone_)),
                    std::make_pair(cuts::Cause::Late, static_cast<juce::Component*>(&lateZone_)),
                    std::make_pair(cuts::Cause::Driver, static_cast<juce::Component*>(&driverZone_))};
                for (const auto& [cause, zoneComp] : causes)
                {
                    const bool isDominant = dominant && *dominant == cause;
                    const int top = y;
                    const int innerX = x0 + 3 + gap;
                    const int textX = innerX + numColW + gap;
                    const int textW = std::max(60, x0 + W - textX);
                    int ry = top + gap;
                    const auto tag = ws("la más frecuente");
                    const int tagW = isDominant ? textWidth(font(TypeRole::Caption), tag) + 2 : 0;
                    const int nameW = std::max(60, textW - (tagW > 0 ? tagW + gap : 0));
                    const int nameH = text(textX, ry, nameW, cuts::causeName(cause, mac), TypeRole::BodyStrong, t.fg);
                    if (isDominant)
                        text(textX + textW - tagW, ry + (nameH - lineOf(TypeRole::Caption)) / 2, tagW,
                             "la más frecuente", TypeRole::Caption, t.fg3, juce::Justification::topRight);
                    ry += nameH;
                    ry += text(textX, ry, textW, cuts::causeSentence(cause, mac), TypeRole::Body, t.fg2);
                    ry += gap / 2;
                    // Barra proporcional, sólo decorativa: manda el número.
                    const auto count = cuts::causeCount(summary_, cause);
                    fill({textX, ry, textW, 4}, t.surface3, 2.0f);
                    if (summary_.total > 0 && count > 0)
                        fill({textX, ry,
                              std::max(4, static_cast<int>(
                                              std::lround(static_cast<double>(textW) * static_cast<double>(count) /
                                                          static_cast<double>(summary_.total)))),
                              4},
                             t.fg2, 2.0f);
                    ry += 4 + gap;
                    {
                        Item it;
                        it.kind = Item::Text;
                        it.text = ws(std::to_string(count));
                        it.layout = makeLayout(it.text, font(TypeRole::Value), colour(count > 0 ? t.fg : t.fg3),
                                               static_cast<float>(numColW), juce::Justification::topRight);
                        it.rect = {innerX, top + gap, numColW, layoutHeight(it.layout)};
                        items_.push_back(std::move(it));
                    }
                    if (isDominant)
                        fill({x0, top, 3, ry - top}, t.fg, 1.5f);
                    zone(*zoneComp, {x0, top, W, ry - top});
                    y = ry + gap / 2;
                }
                y += gap / 2;

                // 3. Último corte.
                {
                    const int top = y;
                    if (summary_.last)
                    {
                        y += text(x0, y, W, cuts::lastText(*summary_.last, now_, mac), TypeRole::BodyStrong, t.fg);
                        const auto detail = cuts::lastDetailText(*summary_.last, ctx_.sampleRate);
                        if (!detail.empty())
                            y += text(x0, y, W, detail, TypeRole::Caption, t.fg3);
                    }
                    else
                    {
                        y += text(x0, y, W, "Todavía no ha habido ningún corte", TypeRole::Body, t.fg2);
                    }
                    zone(lastZone_, {x0, top, W, y - top});
                    y += gap * 2;
                }

                // 4. Lo que no cuenta.
                if (summary_.startup == 0 && summary_.interruptions == 0)
                {
                    const int top = y;
                    y += text(x0, y, W, "Nada aparte: 0 al arrancar · 0 parones", TypeRole::Caption, t.fg3);
                    zone(startupZone_, {x0, top, W, y - top});
                    y += gap * 2;
                }
                else
                {
                    y += header(x0, y, W, "No cuentan en el total", t.fg2) + gap / 2;
                    const std::tuple<std::uint64_t, const char*, const char*, juce::Component*> rows[] = {
                        {summary_.startup, "Al arrancar el audio",
                         "Es normal algún corte en los 2 primeros segundos tras abrir el dispositivo; no se cuentan.",
                         &startupZone_},
                        {summary_.interruptions, "Parones del sistema",
                         "El equipo se paró más de 1 segundo (suspensión o bloqueo del sistema). No es un fallo de la "
                         "mesa.",
                         &interruptZone_}};
                    for (const auto& [count, name, sentence, zoneComp] : rows)
                    {
                        const int top = y;
                        const int textX = x0 + numColW + gap;
                        const int textW = std::max(60, W - numColW - gap);
                        int ry = top;
                        {
                            Item it;
                            it.kind = Item::Text;
                            it.text = ws(std::to_string(count));
                            it.layout = makeLayout(it.text, font(TypeRole::Value), colour(count > 0 ? t.fg2 : t.fg3),
                                                   static_cast<float>(numColW), juce::Justification::topRight);
                            it.rect = {x0, ry, numColW, layoutHeight(it.layout)};
                            items_.push_back(std::move(it));
                        }
                        ry += text(textX, ry, textW, name, TypeRole::BodyStrong, t.fg2);
                        ry += text(textX, ry, textW, sentence, TypeRole::Caption, t.fg3);
                        zone(*zoneComp, {x0, top, W, ry - top});
                        y = ry + gap;
                    }
                    y += gap;
                }

                // 5. Consejo.
                {
                    cuts::AdviceContext adv;
                    adv.showMode = ctx_.showMode;
                    adv.bufferSize = ctx_.bufferSize;
                    adv.bufferSizes = ctx_.bufferSizes;
                    adv.sampleRate = ctx_.sampleRate;
                    const auto advice = cuts::adviceFor(summary_, cuts::backendKindOf(ctx_.backend), adv);
                    const int boxTop = y;
                    adviceY_ = boxTop;
                    const int bx = x0 + gap;
                    const int bw = std::max(60, W - 2 * gap);
                    const std::size_t boxItem = items_.size();
                    fill({x0, boxTop, W, 10}, t.surface2, static_cast<float>(m.radiusCard)); // el alto se corrige abajo
                    int by = boxTop + gap;
                    by += header(bx, by, bw, "Qué probar primero", t.fg2) + gap / 2;
                    if (advice.mode != cuts::Advice::Mode::Causes)
                    {
                        by += text(bx, by, bw, advice.text, TypeRole::Body, t.fg2);
                    }
                    else
                    {
                        bool firstItem = true;
                        for (const auto& item : advice.items)
                        {
                            if (!firstItem)
                                by += gap;
                            firstItem = false;
                            if (advice.items.size() > 1)
                                by += text(bx, by, bw, cuts::causeName(item.cause, mac), TypeRole::Caption, t.fg3);
                            by += text(bx, by, bw, item.main, TypeRole::Body, t.fg) + gap / 2;
                            if (!item.then.empty())
                            {
                                by += text(bx, by, bw, "Después:", TypeRole::BodyStrong, t.fg2);
                                for (const auto& step : item.then)
                                    by += text(bx + gap, by, bw - gap, "• " + step, TypeRole::Body, t.fg2);
                            }
                        }
                    }
                    by += gap;
                    zone(adviceZone_, {x0, boxTop, W, by - boxTop});
                    if (advice.pointsToDevice)
                    {
                        placeButton(device_, bx, by, device_.idealWidth());
                        by += ctl + gap;
                    }
                    items_[boxItem].rect.setHeight(by - boxTop);
                    y = by + gap;
                }

                // 6. Historial.
                {
                    const int top = y;
                    y += header(x0, y, W, "Historial", t.fg2);
                    y += text(x0, y, W, "Los últimos 200 sucesos; se guardan aunque pongas a cero.", TypeRole::Caption,
                              t.fg3);
                    zone(historyZone_, {x0, top, W, y - top});
                    y += gap;
                    // Conmutadores del filtro: cada uno con su ancho; si no caben en una fila, pasan a la siguiente.
                    int fx = x0;
                    int fy = y;
                    for (std::size_t i = 0; i < 3; ++i)
                    {
                        const auto f = i == 0 ? HistoryFilter::SinceReset
                                              : (i == 1 ? HistoryFilter::CutsOnly : HistoryFilter::All);
                        const int fw = std::min(filterButtons_[i].idealWidth(), W);
                        if (fx > x0 && fx + fw > x0 + W)
                        {
                            fx = x0;
                            fy += ctl + gap;
                        }
                        filterButtons_[i].setBounds(fx, fy, fw, ctl);
                        filterButtons_[i].setToggled(f == filter_);
                        filterButtons_[i].setVisible(true);
                        fx += fw + gap;
                    }
                    y = fy + ctl + gap;
                    if (log_.dropped > 0)
                        y += text(x0, y, W,
                                  "Hay " + std::to_string(log_.dropped) + " sucesos anteriores que ya no se guardan.",
                                  TypeRole::Caption, t.fg3) +
                             gap / 2;
                    if (log_.droppedEvents > 0)
                        y += text(x0, y, W,
                                  std::to_string(log_.droppedEvents) + (log_.droppedEvents == 1
                                                                            ? " corte no llegó al historial."
                                                                            : " cortes no llegaron al historial."),
                                  TypeRole::Caption, t.fg3) +
                             gap / 2;
                    auto rows = cuts::historyRows(log_.entries, filter_, mac, ctx_.sampleRate);
                    if (cutDetail) // WS-190 (b): lo que añaden las extensiones al detalle de un corte
                        for (auto& row : rows)
                            for (const auto& entry : log_.entries)
                                if (entry.seq == row.seq && entry.type == CutEntryType::Cut)
                                {
                                    row.extension = cutDetail(entry);
                                    break;
                                }
                    if (!log_.ok)
                    {
                        y += text(x0, y, W, "No se pudo leer el historial. Se reintenta solo.", TypeRole::Body,
                                  t.dangerText) +
                             gap;
                    }
                    if (!log_.loaded && log_.ok)
                    {
                        y += text(x0, y, W, "Cargando…", TypeRole::Body, t.fg3) + gap;
                    }
                    else if (rows.empty() && log_.ok)
                    {
                        y += text(x0, y, W, "Aún no hay nada que mostrar.", TypeRole::Body, t.fg3) + gap;
                    }
                    history_.setRows(rows);
                    const int hh = history_.layoutFor(W);
                    history_.setBounds(x0, y, W, hh);
                    history_.setVisible(hh > 0);
                    y += hh + gap;
                }
            }
        }

        // 7. Pie: exportar y copiar (el informe sigue disponible aunque el motor sea antiguo o el audio esté parado).
        {
            const int ew = export_.idealWidth();
            const int cw = copy_.idealWidth();
            placeButton(export_, x0, y, ew);
            if (ew + gap + cw <= W)
                placeButton(copy_, x0 + ew + gap, y, cw);
            else
            {
                y += ctl + gap;
                placeButton(copy_, x0, y, cw);
            }
            y += ctl + pad;
        }
        return y;
    }

    [[nodiscard]] juce::String allText() const
    {
        juce::StringArray lines;
        for (const auto& it : items_)
            if (it.kind == Item::Text)
                lines.add(it.text);
        return lines.joinIntoString("\n");
    }

    void paint(juce::Graphics& g) override
    {
        for (const auto& it : items_)
        {
            if (it.kind == Item::Fill)
            {
                g.setColour(colour(it.fill));
                g.fillRoundedRectangle(it.rect.toFloat(), it.radius);
            }
        }
        for (const auto& it : items_)
            if (it.kind == Item::Text)
                it.layout.draw(g, it.rect.toFloat());
    }

    IconButton& reset() noexcept
    {
        return reset_;
    }
    IconButton& device() noexcept
    {
        return device_;
    }
    IconButton& exportButton() noexcept
    {
        return export_;
    }
    IconButton& copy() noexcept
    {
        return copy_;
    }
    IconButton& filterButton(HistoryFilter f) noexcept
    {
        return filterButtons_[f == HistoryFilter::SinceReset ? 0 : (f == HistoryFilter::CutsOnly ? 1 : 2)];
    }
    int adviceY() const noexcept
    {
        return adviceY_;
    }
    HistoryRowsView& history() noexcept
    {
        return history_;
    }

    std::function<void()> onReset, onDevice, onExport, onCopy;
    std::function<void(HistoryFilter)> onFilter;
    std::function<void(std::uint64_t)> onRow;

private:
    struct Item
    {
        enum Kind
        {
            Text,
            Fill
        };
        Kind kind = Text;
        juce::Rectangle<int> rect;
        juce::String text;
        juce::TextLayout layout;
        std::uint32_t fill = 0;
        float radius = 0.0f;
    };

    CutsSummary summary_;
    CortesContext ctx_;
    CutsLog log_;
    HistoryFilter filter_ = HistoryFilter::SinceReset;
    std::int64_t now_ = 0;
    std::vector<Item> items_;
    int adviceY_ = 0; ///< y del cuadro «Qué probar primero» en el cuerpo (para desplazar hasta él)
    HelpZone sinceZone_{"cortes.desde"}, overloadZone_{"cortes.causa.overload"}, lateZone_{"cortes.causa.late"},
        driverZone_{"cortes.causa.driver"}, lastZone_{"cortes.ultimo"}, startupZone_{"cortes.startup"},
        interruptZone_{"cortes.interrupciones"}, adviceZone_{"cortes.consejo"}, historyZone_{"cortes.historial"};
    IconButton reset_, device_, export_, copy_;
    std::array<IconButton, 3> filterButtons_;
    HistoryRowsView history_;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Pestañas aportadas por extensiones (WS-190 b, ADR-0015, I1): tarjeta de bloqueo y contenedor del cuerpo
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
/// Tarjeta `LockInfo` (título, motivo y botón de acción) de una pestaña aportada con la extensión en `Locked`.
class LockCard final : public DesignComponent
{
public:
    LockCard()
    {
        action_.setNoIcon(true);
        action_.onClick = [this]
        {
            if (onAction)
                onAction(info_.actionId);
        };
        addChildComponent(action_);
        setTitle("Función bloqueada");
        setWantsKeyboardFocus(false);
    }

    void setInfo(const ext::LockInfo& info)
    {
        info_ = info;
    }

    /// Rehace el texto y el botón con el ancho dado; devuelve el alto.
    int layoutFor(int width)
    {
        const auto& m = metrics();
        const auto& t = tokens();
        const int pad = m.margin;
        const int gap = m.gap;
        const int ctl = m.ctl;
        const int w = std::max(120, width - 2 * pad);
        const int inner = std::max(60, w - 2 * gap);
        int y = pad + gap;
        title_ = {};
        reason_ = {};
        if (!info_.title.empty())
        {
            title_ = makeLayout(ws(info_.title), font(TypeRole::BodyStrong), colour(t.fg), static_cast<float>(inner));
            y += layoutHeight(title_) + gap / 2;
        }
        const int titleBottom = y;
        if (!info_.reason.empty())
        {
            reason_ = makeLayout(ws(info_.reason), font(TypeRole::Body), colour(t.fg2), static_cast<float>(inner));
            y += layoutHeight(reason_) + gap;
        }
        const bool hasAction = !info_.actionLabel.empty();
        action_.setVisible(hasAction);
        if (hasAction)
        {
            action_.setText(ws(info_.actionLabel));
            action_.setAccessibleName(ws(info_.actionLabel));
            if (info_.actionHelpId.empty())
                help::clear(action_); // WS-269: sin ayuda propia, vale la de la pestaña
            else
                help::set(action_, info_.actionHelpId);
            action_.setBounds(pad + gap, y, std::min(inner, std::max(ctl, action_.idealWidth())), ctl);
            y += ctl + gap;
        }
        titleY_ = pad + gap;
        reasonY_ = titleBottom;
        box_ = {pad, pad, w, y - pad};
        return y + pad;
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        g.setColour(colour(t.surface2));
        g.fillRoundedRectangle(box_.toFloat(), static_cast<float>(metrics().radiusCard));
        g.setColour(colour(t.line));
        g.drawRoundedRectangle(box_.toFloat().reduced(0.5f), static_cast<float>(metrics().radiusCard), 1.0f);
        const int gap = metrics().gap;
        const int inner = std::max(60, box_.getWidth() - 2 * gap);
        title_.draw(g, juce::Rectangle<float>(static_cast<float>(box_.getX() + gap), static_cast<float>(titleY_),
                                              static_cast<float>(inner), static_cast<float>(layoutHeight(title_))));
        reason_.draw(g, juce::Rectangle<float>(static_cast<float>(box_.getX() + gap), static_cast<float>(reasonY_),
                                               static_cast<float>(inner), static_cast<float>(layoutHeight(reason_))));
    }

    [[nodiscard]] juce::String allText() const
    {
        juce::StringArray lines;
        lines.add(ws(info_.title));
        lines.add(ws(info_.reason));
        if (!info_.actionLabel.empty())
            lines.add(ws(info_.actionLabel));
        return lines.joinIntoString("\n");
    }
    IconButton& actionButton() noexcept
    {
        return action_;
    }

    std::function<void(const std::string&)> onAction; ///< recibe `LockInfo::actionId`

private:
    ext::LockInfo info_;
    IconButton action_;
    juce::TextLayout title_, reason_;
    juce::Rectangle<int> box_;
    int titleY_ = 0, reasonY_ = 0;
};

/// Cuerpo de una pestaña aportada: la vista de la extensión (se crea al verse por primera vez) y, con la extensión en
/// `Locked`, la tarjeta `LockInfo` en su lugar o encima de la vista en sólo lectura. Es el componente que el Viewport
/// del panel muestra; no pinta nada por sí mismo.
class ExtBody final : public DesignComponent
{
public:
    explicit ExtBody(CortesTabSpec spec) : spec_(std::move(spec))
    {
        if (spec_.availability == ext::Availability::Locked)
        {
            lock_.setInfo(spec_.lock);
            lock_.onAction = [this](const std::string& actionId)
            {
                if (spec_.runAction)
                    spec_.runAction(actionId);
            };
            addChildComponent(lock_);
        }
        setTitle(ws(spec_.title));
        setWantsKeyboardFocus(false);
    }

    [[nodiscard]] const CortesTabSpec& spec() const noexcept
    {
        return spec_;
    }
    [[nodiscard]] bool locked() const noexcept
    {
        return spec_.availability == ext::Availability::Locked;
    }
    [[nodiscard]] bool needsView() const noexcept
    {
        return !locked() || spec_.readOnlyWhenLocked;
    }
    [[nodiscard]] ext::ExtensionView* view() noexcept
    {
        return view_.get();
    }
    [[nodiscard]] LockCard* lockCard() noexcept
    {
        return locked() ? &lock_ : nullptr;
    }

    /// Lo que el panel le da a la vista al crearla (WS-261): volver a repartir el panel y el reloj del panel.
    std::function<void()> relayout;
    std::function<std::int64_t()> clock;

    /// Crea la vista la primera vez que hace falta (y sólo si la pestaña no está bloqueada del todo).
    ext::ExtensionView* ensureView()
    {
        if (view_ == nullptr && needsView() && spec_.create)
        {
            view_ = spec_.create();
            if (view_ != nullptr)
            {
                view_->requestLayout = relayout;
                view_->clock = clock;
                view_->setStyle(themeMode(), density(), textScale());
                if (locked()) // sólo lectura: se ve atenuada y no recibe toques
                {
                    view_->setAlpha(0.55f);
                    view_->setInterceptsMouseClicks(false, false);
                }
                addAndMakeVisible(*view_);
            }
        }
        return view_.get();
    }

    int layoutFor(int width)
    {
        lockH_ = 0;
        viewH_ = 0;
        if (locked())
        {
            lock_.setVisible(true);
            lockH_ = lock_.layoutFor(width);
        }
        if (auto* v = ensureView())
            viewH_ = v->layoutFor(width);
        placeChildren(width); // las posiciones dependen de estas alturas: no esperar a un cambio de tamaño
        return lockH_ + viewH_;
    }

    void resized() override
    {
        placeChildren(getWidth());
    }

protected:
    void styleChanged() override
    {
        if (view_ != nullptr)
            view_->setStyle(themeMode(), density(), textScale());
        lock_.setStyle(themeMode(), density(), textScale());
    }

private:
    void placeChildren(int width)
    {
        if (locked())
            lock_.setBounds(0, 0, width, lockH_);
        if (view_ != nullptr)
            view_->setBounds(0, lockH_, width, viewH_);
    }

    CortesTabSpec spec_;
    LockCard lock_;
    std::unique_ptr<ext::ExtensionView> view_;
    int lockH_ = 0, viewH_ = 0;
};
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Tarjeta: cabecera fija (título y «Cerrar»), pestañas (sólo si hay aportadas) y cuerpo con desplazamiento
// ---------------------------------------------------------------------------------------------------------------------
class CortesPanel::Card final : public DesignComponent
{
public:
    explicit Card(CortesPanel& owner) : owner_(owner)
    {
        help::set(*this, "cortes.panel");
        close_.setIcon(Icon::Close);
        close_.setText(ws("Cerrar"));
        close_.setAccessibleName(ws("Cerrar el panel de cortes"));
        help::set(close_, "cortes.cerrar");
        close_.onClick = [this] { owner_.close(); };
        addAndMakeVisible(close_);
        // «Cortes» es de core y va siempre la primera; la barra de pestañas sólo se ve si alguna extensión aporta otra.
        coreTab_.setTabStyle(true);
        coreTab_.setText(ws("Cortes"));
        coreTab_.setAccessibleName(ws("Pestaña Cortes de audio"));
        coreTab_.setNoIcon(true);
        coreTab_.onClick = [this] { owner_.setTab(std::string_view{}); };
        help::set(coreTab_, "cortes.pestana");
        addChildComponent(coreTab_);
        // WS-253 (a), ronda 4: la parte «Avisos» (primera pestaña, sólo si la ventana la activa)
        alertsTab_.setTabStyle(true);
        alertsTab_.setText(ws("Avisos"));
        alertsTab_.setAccessibleName(ws("Parte Avisos del panel"));
        alertsTab_.setNoIcon(true);
        alertsTab_.onClick = [this] { owner_.setTab(CortesPanel::kAlertsTabId); };
        help::set(alertsTab_, "cortes.avisos");
        addChildComponent(alertsTab_);
        alerts_.setEmbedded(true);
        alerts_.onAction = [this](const std::string& key)
        {
            if (owner_.onAlertAction)
                owner_.onAlertAction(key);
        };
        addChildComponent(alerts_);
        viewport_.setViewedComponent(&body_, false);
        viewport_.setScrollBarsShown(true, false);
        viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
        addAndMakeVisible(viewport_);
        extViewport_.setScrollBarsShown(true, false);
        extViewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
        addChildComponent(extViewport_);
        setTitle("Panel de cortes de audio");
        body_.onReset = [this]
        {
            if (owner_.onReset)
                owner_.onReset();
        };
        body_.onDevice = [this]
        {
            if (owner_.onGoToDevice)
                owner_.onGoToDevice();
        };
        body_.onExport = [this]
        {
            if (owner_.onExport)
                owner_.onExport();
        };
        body_.onCopy = [this]
        {
            if (owner_.onCopy)
                owner_.onCopy(cuts::summaryText(owner_.summary_, owner_.context_.backend, owner_.nowMs()));
        };
        body_.onFilter = [this](HistoryFilter f) { setFilter(f); };
        body_.onRow = [this](std::uint64_t seq) { selectRow(seq); };
    }

    ~Card() override
    {
        extViewport_.setViewedComponent(nullptr, false); // antes de que se destruyan los cuerpos
    }

    // ---- Pestañas aportadas
    void setTabs(std::vector<CortesTabSpec> specs)
    {
        extViewport_.setViewedComponent(nullptr, false);
        for (auto& t : ext_)
            removeChildComponent(t.button.get());
        ext_.clear();
        for (auto& spec : specs)
        {
            ExtTab tab;
            tab.button = std::make_unique<IconButton>();
            tab.button->setTabStyle(true);
            tab.button->setText(ws(spec.title));
            tab.button->setAccessibleName(ws(spec.accessibleName.empty() ? spec.title : spec.accessibleName));
            tab.button->setNoIcon(true);
            if (!spec.helpId.empty())
                help::set(*tab.button, spec.helpId);
            if (spec.availability == ext::Availability::Locked)
                tab.button->setAlpha(0.6f); // se ve atenuada: la tarjeta de bloqueo dice por qué
            const std::string id = spec.id;
            tab.button->onClick = [this, id] { owner_.setTab(std::string_view(id)); };
            tab.body = std::make_unique<ExtBody>(std::move(spec));
            tab.body->relayout = [this] { owner_.layoutCard(); };
            tab.body->clock = [this] { return owner_.nowMs(); };
            tab.button->setStyle(themeMode(), density(), textScale());
            tab.body->setStyle(themeMode(), density(), textScale());
            addAndMakeVisible(*tab.button);
            ext_.push_back(std::move(tab));
        }
        syncTabBar();
    }
    /// La barra de pestañas se ve si alguna extensión aporta una o si la ventana activó la parte «Avisos».
    void syncTabBar()
    {
        coreTab_.setText(owner_.alertsPart_ ? ws("Historial de cortes") : ws("Cortes"));
        coreTab_.setAccessibleName(owner_.alertsPart_ ? ws("Parte Historial de cortes del panel")
                                                      : ws("Pestaña Cortes de audio"));
        coreTab_.setVisible(hasTabBar());
        alertsTab_.setVisible(owner_.alertsPart_);
    }
    [[nodiscard]] bool hasTabBar() const noexcept
    {
        return !ext_.empty() || owner_.alertsPart_;
    }
    [[nodiscard]] bool hasTab(std::string_view id) const noexcept
    {
        return find(id) != nullptr;
    }
    [[nodiscard]] std::vector<std::string> tabIds() const
    {
        std::vector<std::string> ids;
        if (owner_.alertsPart_)
            ids.emplace_back(CortesPanel::kAlertsTabId);
        ids.emplace_back("cortes");
        for (const auto& t : ext_)
            ids.push_back(t.body->spec().id);
        return ids;
    }
    /// El cuerpo de la pestaña aportada `id` (nullptr si no hay).
    ExtBody* extBody(std::string_view id) noexcept
    {
        auto* t = find(id);
        return t != nullptr ? t->body.get() : nullptr;
    }
    IconButton* tabButtonFor(std::string_view id) noexcept
    {
        if (id.empty() || id == "cortes")
            return &coreTab_;
        if (id == CortesPanel::kAlertsTabId)
            return &alertsTab_;
        auto* t = find(id);
        return t != nullptr ? t->button.get() : nullptr;
    }
    /// Avisa a la vista de la pestaña actual de que pasa a verse o deja de verse.
    void notifyShown(bool shown)
    {
        if (auto* t = find(owner_.tabId_))
            if (auto* view = shown ? t->body->ensureView() : t->body->view())
                view->shownChanged(shown);
    }
    void tickView(std::int64_t nowMs)
    {
        if (auto* t = find(owner_.tabId_))
            if (auto* view = t->body->view())
                view->tick(nowMs);
    }
    void forwardChange(const RackChange& change)
    {
        for (auto& t : ext_)
            if (auto* view = t.body->view())
                view->handleChange(change);
    }
    void setFilter(HistoryFilter f)
    {
        filter_ = f;
        refresh();
    }
    void selectRow(std::uint64_t seq)
    {
        selected_ = selected_ == seq ? 0 : seq;
        refresh();
    }

    /// Reparte la cabecera y el cuerpo en `bounds`; el cuerpo mide lo que pida con el ancho que quede.
    void layoutIn(int maxHeight)
    {
        const auto& m = metrics();
        const int headH = m.ctl + 2 * m.gap;
        const int tabsH = hasTabBar() ? m.ctl + m.gap : 0; // «Avisos» | «Cortes» | aportadas, sólo si hay más de una
        const int topH = headH + tabsH;
        const int width = getWidth();
        const bool onAlerts = owner_.alertsPart_ && owner_.tabId_ == CortesPanel::kAlertsTabId;
        auto* tab = find(owner_.tabId_);
        const auto now = owner_.nowMs();
        if (onAlerts)
        {
            // La lista de avisos: sus filas llenan el cuerpo, con su propio desplazamiento si no caben.
            const int roomH = std::max(m.ctl * 2, maxHeight - topH);
            const int h = alerts_.embeddedHeightFor(width, roomH);
            viewport_.setVisible(false);
            extViewport_.setVisible(false);
            alerts_.setBounds(0, topH, width, h);
            alerts_.setVisible(true);
            setSize(width, topH + h);
            close_.setBounds(width - m.gap - close_.idealWidth(), m.gap, close_.idealWidth(), m.ctl);
            placeTabs(headH, nullptr, true);
            repaint();
            return;
        }
        alerts_.setVisible(false);
        if (tab != nullptr)
        {
            tab->body->ensureView();
        }
        else
        {
            body_.cutDetail = owner_.cutDetail_;
            body_.setModel(owner_.summary_, owner_.context_, owner_.log_, filter_, selected_, now);
        }
        const auto layoutBody = [&](int w) { return tab != nullptr ? tab->body->layoutFor(w) : body_.layoutFor(w); };
        auto& viewport = tab != nullptr ? extViewport_ : viewport_;
        juce::Component& bodyComponent =
            tab != nullptr ? static_cast<juce::Component&>(*tab->body) : static_cast<juce::Component&>(body_);
        if (tab != nullptr && extViewport_.getViewedComponent() != tab->body.get())
            extViewport_.setViewedComponent(tab->body.get(), false);
        // Alto del cuerpo con y sin barra de desplazamiento.
        int bodyW = width;
        int bodyH = layoutBody(bodyW);
        const int roomH = std::max(m.ctl * 2, maxHeight - topH);
        if (bodyH > roomH)
        {
            bodyW = width - viewport.getScrollBarThickness();
            bodyH = layoutBody(bodyW);
        }
        const int vpH = std::min(bodyH, roomH);
        bodyComponent.setSize(bodyW, bodyH);
        viewport_.setVisible(tab == nullptr);
        extViewport_.setVisible(tab != nullptr);
        viewport.setBounds(0, topH, width, vpH);
        setSize(width, topH + vpH);
        close_.setBounds(width - m.gap - close_.idealWidth(), m.gap, close_.idealWidth(), m.ctl);
        placeTabs(headH, tab, false);
        if (tab != nullptr)
            tab->bodyH = bodyH;
        else
            bodyH_ = bodyH;
        repaint();
    }

    void refresh()
    {
        owner_.layoutCard();
    }

protected:
    void styleChanged() override
    {
        // El Viewport no es un DesignComponent: el estilo no baja solo hasta el cuerpo.
        body_.setStyle(themeMode(), density(), textScale());
        for (auto& t : ext_)
            t.body->setStyle(themeMode(), density(), textScale());
    }

public:
    void paint(juce::Graphics& g) override
    {
        const auto& t = tokens();
        const float radius = static_cast<float>(metrics().radiusCard);
        const auto r = getLocalBounds().toFloat();
        g.setColour(colour(t.surface));
        g.fillRoundedRectangle(r, radius);
        g.setColour(colour(t.lineStrong));
        g.drawRoundedRectangle(r.reduced(0.5f), radius, 1.0f);
        const int gap = metrics().gap;
        const int headH = metrics().ctl + 2 * gap;
        g.setColour(colour(t.line));
        g.fillRect(0, headH - 1, getWidth(), 1);
        if (hasTabBar())
            g.fillRect(0, headH + metrics().ctl + gap - 1, getWidth(), 1);
        g.setColour(colour(t.fg));
        g.setFont(font(TypeRole::Heading));
        g.drawText(ws(owner_.alertsPart_ ? "Avisos y cortes de audio" : "Cortes de audio (xruns)"), gap + 4, 0,
                   close_.getX() - gap - 8, headH, juce::Justification::centredLeft, true);
    }

    Body& body() noexcept
    {
        return body_;
    }
    void resetScroll()
    {
        viewport_.setViewPosition(0, 0);
        extViewport_.setViewPosition(0, 0);
    }
    /// Alto del cuerpo de la pestaña aportada `id` (0 si no existe).
    int extensionBodyHeight(std::string_view id) noexcept
    {
        auto* t = find(id);
        return t != nullptr ? t->bodyH : 0;
    }
    IconButton& closeButton() noexcept
    {
        return close_;
    }
    NoticePanel& alertsList() noexcept
    {
        return alerts_;
    }
    IconButton& alertsTabButton() noexcept
    {
        return alertsTab_;
    }
    HistoryFilter filter() const noexcept
    {
        return filter_;
    }
    std::uint64_t selected() const noexcept
    {
        return selected_;
    }
    int bodyHeight() const noexcept
    {
        return bodyH_;
    }
    void scrollToAdvice()
    {
        viewport_.setViewPosition(0, std::max(0, body_.adviceY() - metrics().gap));
    }
    juce::Viewport& viewport() noexcept
    {
        return viewport_;
    }

private:
    struct ExtTab
    {
        std::unique_ptr<IconButton> button;
        std::unique_ptr<ExtBody> body;
        int bodyH = 0;
    };
    /// Coloca los botones de las pestañas y marca la que está a la vista.
    void placeTabs(int headH, ExtTab* tab, bool onAlerts)
    {
        if (!hasTabBar())
            return;
        const auto& m = metrics();
        // Los botones en el orden en que se ven. WS-263: el ancho de cada uno sale de `tabWidths`.
        std::vector<IconButton*> buttons;
        if (owner_.alertsPart_)
            buttons.push_back(&alertsTab_);
        buttons.push_back(&coreTab_);
        for (auto& t : ext_)
            buttons.push_back(t.button.get());
        const auto widths = tabWidths(buttons, getWidth() - m.gap * (static_cast<int>(buttons.size()) + 1));
        int tx = m.gap;
        for (std::size_t i = 0; i < buttons.size(); ++i)
        {
            buttons[i]->setBounds(tx, headH, widths[i], m.ctl);
            tx += widths[i] + m.gap;
        }
        alertsTab_.setToggled(owner_.alertsPart_ && onAlerts);
        coreTab_.setToggled(!onAlerts && tab == nullptr);
        for (auto& t : ext_)
            t.button->setToggled(&t == tab);
    }
    /// WS-263: reparte `room` px entre los botones de pestaña. Si todos caben con su ancho ideal se quedan como están
    /// (la Free, con dos pestañas, no cambia ni un píxel). Si no, cada uno recibe lo que mide su rótulo y el sobrante
    /// se reparte en proporción a lo que le sobraba a cada ideal; si ni los rótulos caben, todos se encogen por igual.
    /// El panel no sabe qué rótulos hay: sólo mide los que le llegan.
    [[nodiscard]] std::vector<int> tabWidths(const std::vector<IconButton*>& buttons, int room) const
    {
        const auto& m = metrics();
        std::vector<int> ideal, need;
        int idealSum = 0, needSum = 0;
        for (const auto* b : buttons)
        {
            const int i = b->idealWidth();
            // Lo mínimo para que el rótulo se lea entero: el texto en mayúsculas y el margen de `paintTab` (sin icono).
            const int n =
                b->text().isEmpty()
                    ? i
                    : std::min(i, m.gap + textWidth(consoleFont(ConsoleRole::ModeLabel), b->text().toUpperCase()));
            ideal.push_back(i);
            need.push_back(n);
            idealSum += i;
            needSum += n;
        }
        if (idealSum <= room || buttons.empty())
            return ideal;
        std::vector<int> out;
        if (needSum >= room)
        {
            // Ni siquiera los rótulos caben: todos se encogen en la misma proporción.
            for (const int n : need)
                out.push_back(std::max(1, n * std::max(room, 1) / std::max(needSum, 1)));
            return out;
        }
        const int spare = room - needSum;
        const int wish = idealSum - needSum; // lo que sobraba en total
        for (std::size_t i = 0; i < need.size(); ++i)
            out.push_back(need[i] + spare * (ideal[i] - need[i]) / std::max(wish, 1));
        return out;
    }
    ExtTab* find(std::string_view id) noexcept
    {
        if (id.empty())
            return nullptr;
        for (auto& t : ext_)
            if (t.body->spec().id == id)
                return &t;
        return nullptr;
    }
    const ExtTab* find(std::string_view id) const noexcept
    {
        if (id.empty())
            return nullptr;
        for (const auto& t : ext_)
            if (t.body->spec().id == id)
                return &t;
        return nullptr;
    }
    CortesPanel& owner_;
    IconButton close_;
    juce::Viewport viewport_;
    Body body_;
    IconButton coreTab_;
    IconButton alertsTab_;
    NoticePanel alerts_; // WS-253 (a), ronda 4: la lista de avisos embebida
    juce::Viewport extViewport_;
    std::vector<ExtTab> ext_;
    HistoryFilter filter_ = HistoryFilter::SinceReset;
    std::uint64_t selected_ = 0;
    int bodyH_ = 0;
};

// ---------------------------------------------------------------------------------------------------------------------
// CortesPanel
// ---------------------------------------------------------------------------------------------------------------------
CortesPanel::CortesPanel()
{
    clock_ = [] { return juce::Time::currentTimeMillis(); };
    card_ = std::make_unique<Card>(*this);
    addChildComponent(*card_);
    setWantsKeyboardFocus(true);
    setTitle("Cortes de audio");
    help::set(*this, "cortes.panel");
    setVisible(false);
}

CortesPanel::~CortesPanel()
{
    stopTimer();
}

std::int64_t CortesPanel::nowMs() const
{
    return clock_ ? clock_() : juce::Time::currentTimeMillis();
}

void CortesPanel::setClock(std::function<std::int64_t()> clock)
{
    clock_ = std::move(clock);
}

void CortesPanel::addPassThrough(juce::Component* component)
{
    passThrough_.emplace_back(component);
}

void CortesPanel::styleChanged()
{
    card_->setStyle(themeMode(), density(), textScale()); // antes de repartir: el tamaño depende de las métricas
    layoutCard();
}

void CortesPanel::setState(const CutsSummary& summary, const CortesContext& context)
{
    const bool same = summary == summary_ && context == context_;
    summary_ = summary;
    context_ = context;
    if (!open_ || same)
        return;
    layoutCard();
    requestLogIfStale(false);
}

void CortesPanel::setLog(const CutsLog& log)
{
    log_ = log;
    requested_ = false; // la respuesta llegó: la siguiente petición ya puede salir
    if (open_)
        layoutCard();
}

void CortesPanel::open(juce::Rectangle<int> anchor, std::string_view tabId)
{
    anchor_ = anchor;
    open_ = true;
    // El indicador de la barra abre «Cortes» (o «Avisos» si lo pide quien lo aloja); las pestañas aportadas se eligen a
    // mano. Una parte que no existe cae a «Cortes».
    tabId_.clear();
    if (tabId == kAlertsTabId && alertsPart_)
        tabId_ = std::string(kAlertsTabId);
    if (auto* parent = getParentComponent())
        setBounds(parent->getLocalBounds());
    setVisible(true);
    toFront(false);
    layoutCard();
    card_->setVisible(true);
    if (isShowing())
        grabKeyboardFocus();
    requestLogIfStale(true);
    startTimer(kTimerMs);
    repaint();
    if (onShown)
        onShown(tabId_.empty() ? std::string("cortes") : tabId_);
}

void CortesPanel::close()
{
    if (!open_)
        return;
    card_->notifyShown(false); // la vista de la pestaña a la vista deja de verse (WS-190 b)
    open_ = false;
    stopTimer();
    setVisible(false);
    card_->setVisible(false);
    card_->alertsList().setVisible(false); // la parte «Avisos» ya no está a la vista
    if (onClosed)
        onClosed();
}

void CortesPanel::reposition(juce::Rectangle<int> anchor)
{
    anchor_ = anchor;
    if (!open_)
        return;
    if (auto* parent = getParentComponent())
        setBounds(parent->getLocalBounds());
    layoutCard();
}

void CortesPanel::resized()
{
    if (open_)
        layoutCard();
}

void CortesPanel::layoutCard()
{
    if (!open_ && !card_->isVisible())
        return;
    const auto root = getLocalBounds();
    if (root.isEmpty())
        return;
    const auto& m = metrics();
    const int margin = m.margin;
    const int width = std::min(root.getWidth() * 9 / 10, kCardWidthNormal + (m.ctl - 44) * 8);
    const int x = std::clamp(anchor_.getRight() - width, margin, std::max(margin, root.getWidth() - width - margin));
    const int y = std::max(margin, anchor_.getBottom() + m.gap);
    const int maxH = std::max(m.ctl * 4, std::min(root.getHeight() * 8 / 10, root.getHeight() - y - margin));
    card_->setBounds(x, y, width, maxH);
    card_->layoutIn(maxH);
    repaint();
}

void CortesPanel::requestLogIfStale(bool force)
{
    if (!open_ || !summary_.known || !onRequestLog)
        return;
    if (!force && !log_.ok)
        return; // tras un fallo sólo reintenta el temporizador (cada 3 s), no cada cambio de estado
    const bool stale = cuts::logStale(summary_, log_);
    if (!force && (!stale || (requested_ && requestedSeq_ == summary_.lastSeq)))
        return;
    requested_ = true;
    requestedSeq_ = summary_.lastSeq;
    lastRequestMs_ = nowMs();
    ++logRequests_;
    onRequestLog(cuts::nextSinceSeq(log_));
}

void CortesPanel::timerCallback()
{
    tickOnce();
}

void CortesPanel::setAlertsPart(bool enabled)
{
    if (alertsPart_ == enabled)
        return;
    alertsPart_ = enabled;
    if (!enabled && tabId_ == kAlertsTabId)
        tabId_.clear();
    if (enabled)
        card_->alertsList().showEmbedded({});
    card_->syncTabBar();
    if (open_)
        layoutCard();
}

void CortesPanel::setAlertRows(std::vector<NoticePanelRow> rows)
{
    card_->alertsList().showEmbedded(std::move(rows));
    if (open_ && alertsPart_ && tabId_ == kAlertsTabId)
        layoutCard();
}

NoticePanel& CortesPanel::alertsList() noexcept
{
    return card_->alertsList();
}

IconButton& CortesPanel::alertsTabButton() noexcept
{
    return card_->alertsTabButton();
}

void CortesPanel::setTab(std::string_view id)
{
    if (id == "cortes")
        id = {};
    if (id == kAlertsTabId)
    {
        if (!alertsPart_)
            return;
    }
    else if (!id.empty() && !card_->hasTab(id))
        return; // una pestaña que ninguna extensión aporta (o está oculta): se queda donde estaba
    if (id == tabId_)
        return;
    if (open_)
        card_->notifyShown(false);
    tabId_ = std::string(id);
    card_->resetScroll();
    if (open_)
    {
        card_->notifyShown(true); // la vista que entra empieza a pedir lo suyo; la que sale, deja de pedir
        layoutCard();
        if (onShown)
            onShown(tabId_.empty() ? std::string("cortes") : tabId_);
    }
}

bool CortesPanel::hasTabBar() const noexcept
{
    return card_->hasTabBar();
}

std::vector<std::string> CortesPanel::tabIds() const
{
    return card_->tabIds();
}

void CortesPanel::setExtensionTabs(std::vector<CortesTabSpec> tabs)
{
    if (open_)
        card_->notifyShown(false);
    card_->setTabs(std::move(tabs));
    if (!tabId_.empty() && !card_->hasTab(tabId_))
        tabId_.clear(); // la pestaña a la vista ya no existe: de vuelta a «Cortes»
    card_->resetScroll();
    if (open_)
    {
        card_->notifyShown(true);
        layoutCard();
    }
}

void CortesPanel::setCutDetailProvider(std::function<std::string(const CutEntry&)> provider)
{
    cutDetail_ = std::move(provider);
    if (open_)
        layoutCard();
}

void CortesPanel::handleChange(const RackChange& change)
{
    card_->forwardChange(change);
}

IconButton* CortesPanel::tabButtonFor(std::string_view id) noexcept
{
    return card_->tabButtonFor(id);
}

ext::ExtensionView* CortesPanel::extensionView(std::string_view id) noexcept
{
    auto* body = card_->extBody(id);
    return body != nullptr ? body->view() : nullptr;
}

bool CortesPanel::lockCardShown(std::string_view id) const
{
    auto* body = card_->extBody(id);
    auto* lock = body != nullptr ? body->lockCard() : nullptr;
    return lock != nullptr && open_ && lock->isVisible() && body->isVisible() && body->getHeight() > 0;
}

juce::String CortesPanel::lockCardText(std::string_view id) const
{
    auto* body = card_->extBody(id);
    auto* lock = body != nullptr ? body->lockCard() : nullptr;
    return lock != nullptr ? lock->allText() : juce::String();
}

IconButton* CortesPanel::lockActionButton(std::string_view id) noexcept
{
    auto* body = card_->extBody(id);
    auto* lock = body != nullptr ? body->lockCard() : nullptr;
    return lock != nullptr ? &lock->actionButton() : nullptr;
}

void CortesPanel::tickOnce()
{
    if (!open_)
        return;
    layoutCard();             // los «hace N s» avanzan
    card_->tickView(nowMs()); // WS-190 (b): el reloj de 1 s de las vistas aportadas
    if (summary_.known && onRequestLog)
    {
        if (!log_.ok)
        {
            if (nowMs() - lastRequestMs_ >= kRetryMs)
                requestLogIfStale(true); // «se reintenta solo»
        }
        else
        {
            requestLogIfStale(false);
        }
    }
}

bool CortesPanel::hitTest(int x, int y)
{
    if (!open_)
        return false;
    for (const auto& c : passThrough_)
        if (c != nullptr && c->isVisible() && c->getParentComponent() != nullptr)
        {
            const auto r = getLocalArea(c->getParentComponent(), c->getBounds());
            if (r.contains(x, y))
                return false; // PÁNICO, el contador y «?» siguen recibiendo el toque
        }
    return true;
}

void CortesPanel::mouseDown(const juce::MouseEvent&)
{
    // Sólo llega aquí lo que cae fuera de la tarjeta: tocar fuera cierra y no actúa sobre lo que hubiera debajo.
    close();
}

bool CortesPanel::keyPressed(const juce::KeyPress& key)
{
    if (!open_)
        return false; // cerrado: no se come la tecla
    if (key == juce::KeyPress::escapeKey)
    {
        if (escapeBlocked && escapeBlocked())
            return false;
        close();
        return true;
    }
    return false;
}

void CortesPanel::paint(juce::Graphics& g)
{
    if (!open_)
        return;
    // Cortina suave sobre la ventana; los componentes que siguen activos (PÁNICO, contador, «?») quedan sin velar.
    juce::Graphics::ScopedSaveState state(g);
    for (const auto& c : passThrough_)
        if (c != nullptr && c->isVisible() && c->getParentComponent() != nullptr)
            g.excludeClipRegion(getLocalArea(c->getParentComponent(), c->getBounds()));
    g.setColour(colour(tokens().bg).withAlpha(0.55f));
    g.fillAll();
}

// ---- Pruebas y capturas ---------------------------------------------------------------------------------------------

juce::Rectangle<int> CortesPanel::cardBounds() const
{
    return card_->getBounds();
}
IconButton& CortesPanel::resetButton() noexcept
{
    return card_->body().reset();
}
IconButton& CortesPanel::exportButton() noexcept
{
    return card_->body().exportButton();
}
IconButton& CortesPanel::copyButton() noexcept
{
    return card_->body().copy();
}
IconButton& CortesPanel::closeButton() noexcept
{
    return card_->closeButton();
}
IconButton& CortesPanel::deviceButton() noexcept
{
    return card_->body().device();
}
int CortesPanel::extensionBodyHeight(std::string_view id) const
{
    return card_->extensionBodyHeight(id);
}
IconButton& CortesPanel::filterButton(cuts::HistoryFilter filter) noexcept
{
    return card_->body().filterButton(filter);
}
void CortesPanel::setFilter(cuts::HistoryFilter filter)
{
    card_->setFilter(filter);
}
cuts::HistoryFilter CortesPanel::filter() const noexcept
{
    return card_->filter();
}
juce::String CortesPanel::bodyText() const
{
    return card_->body().allText();
}
const std::vector<cuts::HistoryRow>& CortesPanel::historyRows() const noexcept
{
    return card_->body().history().rows();
}
void CortesPanel::selectHistoryRow(std::uint64_t seq)
{
    card_->selectRow(seq);
}
std::vector<juce::Rectangle<int>> CortesPanel::historyRowBounds() const
{
    return card_->body().history().rowRects();
}
std::uint64_t CortesPanel::selectedHistorySeq() const noexcept
{
    return card_->selected();
}
void CortesPanel::scrollToAdvice()
{
    card_->scrollToAdvice();
}
void CortesPanel::scrollToEnd()
{
    card_->viewport().setViewPosition(0, card_->bodyHeight());
}
int CortesPanel::bodyHeight() const
{
    return card_->bodyHeight();
}
} // namespace backlinedsp::ui
