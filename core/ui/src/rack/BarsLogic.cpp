#include "backlinedsp/ui/rack/BarsLogic.h"

#include "backlinedsp/ui/DesignTokens.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace backlinedsp::ui
{
namespace
{
struct TopBarNeeds
{
    int left = 0;
    int centre = 0;
    int right = 0;
    int text = 0;
    int block = 0;
    [[nodiscard]] int total(int gap) const noexcept
    {
        return left + gap + centre + gap + right;
    }
};

/// Hueco entre SHOW, el estado (o el contador de cortes) y el indicador de solo: dos huecos y, en el último recurso
/// (`TightGaps`), uno; con `TighterGaps`, medio.
int seamGap(const TopBarMeasure& m, int level) noexcept
{
    if (level >= static_cast<int>(TopBarLevel::TighterGaps))
        return std::max(2, m.gap / 2);
    return level >= static_cast<int>(TopBarLevel::TightGaps) ? m.gap : 2 * m.gap;
}

/// WS-253 (a), ronda 4: ancho del indicador de cortes y avisos en un nivel de acortado (0 = no hay indicador).
int indicatorWidth(const TopBarMeasure& m, IndicatorLevel ind) noexcept
{
    int w = m.counterW;
    if (ind >= IndicatorLevel::Short && m.counterShortW > 0)
        w = m.counterShortW;
    if (ind >= IndicatorLevel::Badge && m.counterBadgeW > 0)
        w = m.counterBadgeW;
    return w;
}

/// El estado (kHz, búfer y CPU, con el indicador a su derecha) con el indicador a su ancho en `ind`: `statusW` lo
/// cuenta a su ancho `Full`.
int statusWidth(const TopBarMeasure& m, IndicatorLevel ind) noexcept
{
    if (m.statusW <= 0 || m.counterW <= 0 || m.statusW < m.counterW)
        return m.statusW;
    return m.statusW - m.counterW + indicatorWidth(m, ind);
}

TopBarNeeds needsAt(const TopBarMeasure& m, int level, IndicatorLevel ind, int soloW) noexcept
{
    const bool hasName = level < static_cast<int>(TopBarLevel::NoShowName);
    const bool hasStatus = level < static_cast<int>(TopBarLevel::NoStatus);
    const bool hasNext = level < static_cast<int>(TopBarLevel::NoNext);
    const bool numberOnly = level >= static_cast<int>(TopBarLevel::NumberOnly);
    TopBarNeeds n;
    n.text = numberOnly ? m.snapNumW : std::max(m.snapNameW, hasNext ? m.nextW : 0);
    n.block = m.swatchW + m.swatchGap + n.text + (hasNext && m.chipW > 0 ? m.gap + m.chipW : 0);
    n.centre = m.ctl + m.gap + n.block + m.gap + m.ctl;
    // WS-153 (c): con cortes, el contador es lo último que se va del bloque de estado (antes kHz, búfer y CPU).
    const int statusPart = hasStatus && m.statusW > 0 ? statusWidth(m, ind) : indicatorWidth(m, ind);
    const int seam = seamGap(m, level);
    n.right = m.panicW + m.gap + m.showW + (statusPart > 0 ? seam + statusPart : 0) +
              (soloW > 0 ? seam + soloW : 0); // WS-252 (c): el indicador de solo cede sólo hacia su mínimo (ronda 7b)
    n.left = m.brandW + (m.showMode ? m.gap + (hasName ? m.badgeMedium : m.badgeShort) : 0) +
             (hasName ? m.gap + m.minNameW : 0);
    return n;
}

/// Escalera de acortado de la barra superior: primero cede el nombre del show, luego el estado, luego el rótulo del
/// indicador (de «7 cortes · 3 avisos» a «7 · 3» y a un icono con insignia, N15), luego «sig.» y el nombre del cue
/// (queda su número), después el indicador de solo recorta el nombre del canal y, al final, se aprieta el espacio entre
/// piezas. Nada se recorta ni se solapa.
struct Step
{
    int level;
    IndicatorLevel indicator;
    bool soloShrunk =
        false; ///< el indicador de solo cede hacia su ancho mínimo (después de acortar el rótulo y el cue)
};
constexpr Step kLadder[] = {
    {static_cast<int>(TopBarLevel::Full), IndicatorLevel::Full},
    {static_cast<int>(TopBarLevel::NoShowName), IndicatorLevel::Full},
    {static_cast<int>(TopBarLevel::NoStatus), IndicatorLevel::Full},
    {static_cast<int>(TopBarLevel::NoStatus), IndicatorLevel::Short},
    // WS-253 (ronda 8, N15): el rótulo llega hasta la insignia (C) ANTES de que el cue pierda su nombre y de que el
    // indicador de solo recorte el nombre del canal (N14 sigue valiendo: el rótulo se acorta antes que el cue).
    {static_cast<int>(TopBarLevel::NoStatus), IndicatorLevel::Badge},
    {static_cast<int>(TopBarLevel::NoNext), IndicatorLevel::Badge},
    {static_cast<int>(TopBarLevel::NumberOnly), IndicatorLevel::Badge},
    {static_cast<int>(TopBarLevel::NumberOnly), IndicatorLevel::Badge, true},
    {static_cast<int>(TopBarLevel::TightGaps), IndicatorLevel::Badge, true},
    {static_cast<int>(TopBarLevel::TighterGaps), IndicatorLevel::Badge, true},
};
} // namespace

TopBarPlan planTopBar(const TopBarMeasure& m) noexcept
{
    TopBarPlan plan;
    const int width = std::max(0, m.width);
    // Sin ancho para un nivel de rótulo (los callers antiguos de la barra no lo dan) ese nivel no existe: se queda el
    // anterior.
    const auto available = [&m](IndicatorLevel i)
    {
        if (i == IndicatorLevel::Badge && m.counterBadgeW <= 0)
            i = IndicatorLevel::Short;
        if (i == IndicatorLevel::Short && m.counterShortW <= 0)
            i = IndicatorLevel::Full;
        return i;
    };
    Step chosen = kLadder[std::size(kLadder) - 1];
    bool fits = false;
    const auto soloFor = [&m](const Step& s)
    { return s.soloShrunk && m.soloMinW > 0 ? std::min(m.soloMinW, m.soloW) : m.soloW; };
    for (const auto& step : kLadder)
        if (needsAt(m, step.level, available(step.indicator), soloFor(step)).total(m.gap) <= width)
        {
            chosen = step;
            fits = true;
            break;
        }
    const int level = chosen.level;
    const auto ind = available(chosen.indicator);
    // El indicador de solo cede sólo lo que falta: del preferido hacia el mínimo (nunca por debajo).
    int soloW = soloFor(chosen);
    plan.soloShrunk = chosen.soloShrunk && m.soloMinW > 0 && m.soloMinW < m.soloW;
    if (plan.soloShrunk)
    {
        const int deficit = needsAt(m, level, ind, m.soloW).total(m.gap) - width;
        soloW = std::clamp(m.soloW - std::max(0, deficit), soloW, m.soloW);
        plan.soloShrunk = soloW < m.soloW; // sólo si de verdad cede algo
    }
    const auto n = needsAt(m, level, ind, soloW);
    plan.level = static_cast<TopBarLevel>(level);
    plan.indicator = ind;
    plan.fits = fits;
    plan.showName = level < static_cast<int>(TopBarLevel::NoShowName);
    plan.showStatus = level < static_cast<int>(TopBarLevel::NoStatus) && m.statusW > 0;
    plan.showNext = level < static_cast<int>(TopBarLevel::NoNext) && m.nextW > 0;
    plan.numberOnly = level >= static_cast<int>(TopBarLevel::NumberOnly);
    plan.counterOnly = !plan.showStatus && m.counterW > 0;
    const int seam = seamGap(m, level);

    // Derecha, pegada al borde: estado, SHOW, PÁNICO.
    int x = width;
    plan.panic = {std::max(0, x - m.panicW), std::min(m.panicW, width)};
    x = plan.panic.x - m.gap;
    plan.show = {std::max(0, x - m.showW), std::min(m.showW, std::max(0, x))};
    x = plan.show.x;
    if (plan.showStatus || plan.counterOnly)
    {
        const int wanted = plan.showStatus ? statusWidth(m, ind) : indicatorWidth(m, ind);
        const int w = std::min(wanted, std::max(0, x - seam));
        plan.status = {std::max(0, x - seam - w), w};
    }

    // WS-252 (c): el indicador de solo, a la izquierda del estado (o de SHOW si no hay estado).
    int rightEdge = plan.showStatus || plan.counterOnly ? plan.status.x : plan.show.x;
    if (soloW > 0)
    {
        const int w = std::min(soloW, std::max(0, rightEdge - seam));
        plan.solo = {std::max(0, rightEdge - seam - w), w};
        rightEdge = plan.solo.x;
    }

    // Centro: lo más cerca posible del centro de la barra sin pisar el título ni la zona derecha.
    const int minX = n.left + m.gap;
    const int maxX = rightEdge - m.gap - n.centre;
    int cx = (width - n.centre) / 2;
    cx = std::min(cx, maxX);
    cx = std::max(cx, minX);
    plan.prev = {cx, m.ctl};
    const int bx = cx + m.ctl + m.gap;
    plan.block = {bx, n.block};
    plan.swatch = {bx, m.swatchW};
    const int tx = bx + m.swatchW + m.swatchGap;
    plan.snapText = {tx, n.text};
    if (plan.showNext && m.chipW > 0)
        plan.chip = {tx + n.text + m.gap, m.chipW};
    plan.next = {bx + n.block + m.gap, m.ctl};
    plan.title = {0, std::max(0, cx - m.gap)};
    return plan;
}

int minTopBarWidth(const TopBarMeasure& m) noexcept
{
    constexpr int kCeiling = 32768;
    auto probe = m;
    const auto fitsAt = [&probe](int width)
    {
        probe.width = width;
        return planTopBar(probe).fits;
    };
    if (!fitsAt(kCeiling))
        return kCeiling; // medidas absurdas: ninguna ventana real las alcanza
    int lo = 0;
    int hi = kCeiling;
    while (lo < hi)
    {
        const int mid = lo + (hi - lo) / 2;
        if (fitsAt(mid))
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

ModeBarPlan planModeBar(const ModeBarMeasure& m) noexcept
{
    ModeBarPlan plan;
    const int width = std::max(0, m.width);
    const auto modesWidth = [&](bool labels)
    {
        int w = 0;
        for (int i = 0; i < kModeBarCount; ++i)
            w += (labels ? m.modeLabelled[static_cast<std::size_t>(i)] : m.ctl) + (i > 0 ? m.gap : 0);
        return w;
    };
    // Derecha, de izquierda a derecha: contador, latencia, biblioteca, paleta y Ajustes (al final).
    const auto rightWidth = [&](bool counter, bool latency)
    {
        int w = m.paletteW + m.gap + m.settingsW + (m.libraryW > 0 ? m.libraryW + m.gap : 0) +
                (m.helpW > 0 ? m.helpW + m.gap : 0);
        if (latency && m.latencyW > 0)
            w += m.latencyW + 2 * m.gap;
        if (counter && m.counterW > 0)
            w += m.counterW + 2 * m.gap;
        return w;
    };
    const auto total = [&](bool labels, bool counter, bool latency)
    { return modesWidth(labels) + 2 * m.gap + rightWidth(counter, latency); };

    plan.labels = !m.compact;
    plan.showCounter = m.counterW > 0;
    plan.showLatency = m.latencyW > 0;
    if (plan.labels && total(true, plan.showCounter, plan.showLatency) > width)
        plan.labels = false;
    if (total(plan.labels, plan.showCounter, plan.showLatency) > width)
        plan.showCounter = false;
    if (total(plan.labels, plan.showCounter, plan.showLatency) > width)
        plan.showLatency = false;
    plan.fits = total(plan.labels, plan.showCounter, plan.showLatency) <= width;

    int x = 0;
    for (int i = 0; i < kModeBarCount; ++i)
    {
        const int w = plan.labels ? m.modeLabelled[static_cast<std::size_t>(i)] : m.ctl;
        plan.mode[static_cast<std::size_t>(i)] = {x, w};
        x += w + m.gap;
    }

    // La derecha se coloca desde el borde: Ajustes al final, la paleta antes, luego la latencia y el contador.
    int right = width;
    if (m.helpW > 0) // WS-154: «?» en el borde derecho, Ajustes a su izquierda
    {
        plan.help = {std::max(0, right - m.helpW), std::min(m.helpW, width)};
        right = plan.help.x - m.gap;
    }
    plan.settings = {std::max(0, right - m.settingsW), std::min(m.settingsW, std::max(0, right))};
    right = plan.settings.x - m.gap;
    plan.palette = {std::max(0, right - m.paletteW), std::min(m.paletteW, std::max(0, right))};
    right = plan.palette.x - m.gap;
    if (m.libraryW > 0)
    {
        plan.library = {std::max(0, right - m.libraryW), std::min(m.libraryW, std::max(0, right))};
        right = plan.library.x - m.gap;
    }
    right -= m.gap; // dos huecos hasta el texto de la izquierda (latencia, contador, línea de motivo)
    if (plan.showLatency && m.latencyW > 0)
    {
        plan.latency = {std::max(0, right - m.latencyW), std::min(m.latencyW, std::max(0, right))};
        right = plan.latency.x - 2 * m.gap;
    }
    if (plan.showCounter && m.counterW > 0)
        plan.counter = {std::max(0, right - m.counterW), std::min(m.counterW, std::max(0, right))};
    // WS-253 (a): el hueco de la línea de motivo: del último modo (más un hueco doble) al primer icono de la derecha.
    {
        const int from = x + m.gap; // `x` ya pasó el hueco que sigue al último modo
        const int firstRight = m.libraryW > 0 ? plan.library.x : plan.palette.x;
        const int to = firstRight - 2 * m.gap;
        if (to > from)
            plan.reason = {from, to - from};
    }
    return plan;
}

namespace
{
/// Anchos de las piezas de la fila única en un nivel (0 = no está o está en el menú).
struct PanelWidths
{
    int back = 0, params = 0, floatBtn = 0, listen = 0, closeAll = 0, retry = 0, ab = 0, more = 0;
    bool inMenuClose = false, inMenuRetry = false, inMenuAb = false;
    int rightCount = 0;
    int right = 0; ///< ancho de todo el grupo derecho (sin la separación con las pestañas)
};

PanelWidths panelWidthsAt(const PanelBarMeasure& m, int level) noexcept
{
    PanelWidths w;
    const bool labelsOff = level >= static_cast<int>(PanelBarLevel::IconsOnly);
    const bool menu = level >= static_cast<int>(PanelBarLevel::OverflowMenu);
    w.back = labelsOff ? m.ctl : std::max(m.ctl, m.backLabelled);
    if (m.hasParams)
        w.params = labelsOff ? m.ctl : std::max(m.ctl, m.paramsLabelled);
    if (m.hasFloat)
        w.floatBtn = labelsOff ? m.ctl : std::max(m.ctl, m.floatLabelled);
    if (m.hasListen)
    {
        w.listen = level >= static_cast<int>(PanelBarLevel::ListenIcon) ? m.ctl : std::max(m.ctl, m.listenLabelled);
    }
    if (m.hasCloseAll)
    {
        if (menu)
            w.inMenuClose = true;
        else
            w.closeAll = m.ctl;
    }
    if (m.hasRetry)
    {
        if (menu)
            w.inMenuRetry = true;
        else
            w.retry = m.ctl;
    }
    if (m.hasAb)
    {
        if (level >= static_cast<int>(PanelBarLevel::AbInMenu))
            w.inMenuAb = true;
        else
            w.ab = m.ctl;
    }
    if (w.inMenuClose || w.inMenuRetry || w.inMenuAb)
        w.more = m.ctl;
    // reintentar, cerrar todas, escuchar, parámetros, flotante, A, B, bypass, ‹, ›, …
    const int parts[] = {w.retry, w.closeAll, w.listen, w.params, w.floatBtn, w.ab, w.ab, m.ctl, m.ctl, m.ctl, w.more};
    for (const int p : parts)
        if (p > 0)
        {
            w.right += p + (w.rightCount > 0 ? m.gap : 0);
            ++w.rightCount;
        }
    return w;
}

int channelsWidth(const PanelBarMeasure& m, int n) noexcept
{
    return n > 0 ? n * m.ctl + (n - 1) * m.gap : 0;
}

/// Lo que pide el área de pestañas (selector, separador, pestañas y «+») con `channels` botones y `tabsW` de pestañas.
int tabsAreaNeed(const PanelBarMeasure& m, int channels, int tabsW) noexcept
{
    const int sep = channels > 0 ? 2 * m.gap : 0;
    return channelsWidth(m, channels) + sep + tabsW + (m.titleW > 0 ? 0 : m.gap + m.ctl);
}
} // namespace

PanelBarPlan planPanelBar(const PanelBarMeasure& m) noexcept
{
    PanelBarPlan plan;
    const int maxLevel = static_cast<int>(PanelBarLevel::AbInMenu);
    const auto availAt = [&](int level)
    {
        const auto w = panelWidthsAt(m, level);
        return m.width - w.back - m.gap - (w.rightCount > 0 ? w.right + m.gap : 0);
    };
    // Comodidad por nivel: hasta 4/4/4/3/2 canales y pestañas a su ancho ideal (con tope) o, desde L3, dos pestañas
    // mínimas. El nombre del canal activo (L0–L1) cuesta `nameExtra` px más que su número.
    const int nameExtra = std::max(m.ctl, 160 * m.ctl / 44) - m.ctl;
    const auto comfort = [&](int level)
    {
        const bool names = level <= 1 && m.nChannels > 0;
        const int channels = std::min(m.nChannels, level <= 1 ? 6 : (level == 2 ? 4 : (level == 3 ? 3 : 2)));
        int tabsW = 0;
        if (m.nPlugins > 0)
            tabsW = level <= 2 ? std::min(m.tabsIdealWidth, 10 * m.ctl) : std::min(m.tabsIdealWidth, 4 * m.ctl + m.gap);
        else if (m.titleW > 0)
            tabsW = level <= 2 ? std::min(m.titleW, 8 * m.ctl) : std::min(m.titleW, 3 * m.ctl);
        return tabsAreaNeed(m, channels, tabsW) + (names ? nameExtra : 0);
    };
    int level = maxLevel;
    for (int l = 0; l < maxLevel; ++l)
        if (availAt(l) >= comfort(l))
        {
            level = l;
            break;
        }
    plan.level = static_cast<PanelBarLevel>(level);
    plan.channelNames = level <= static_cast<int>(PanelBarLevel::ListenIcon);
    const auto w = panelWidthsAt(m, level);
    const int avail = std::max(0, availAt(level));
    const int floorNeed =
        tabsAreaNeed(m, std::min(m.nChannels, 1), m.nPlugins > 0 ? 2 * m.ctl : (m.titleW > 0 ? 2 * m.ctl : 0));
    plan.fits = availAt(level) >= floorNeed;

    plan.back = {0, std::min(w.back, m.width)};
    plan.tabs = {w.back + m.gap, avail};
    // Todos los canales si queda sitio para «+» y una pestaña mínima; si no, como mucho la mitad del área de pestañas.
    const int extra = plan.channelNames && m.nChannels > 0 ? nameExtra : 0;
    if (m.nChannels > 0)
    {
        const int all = channelsWidth(m, m.nChannels) + extra;
        const bool fitsAll = avail - all - 2 * m.gap - (m.titleW > 0 ? 0 : m.gap + m.ctl) - 2 * m.ctl >= 0;
        plan.channelsShown =
            fitsAll ? m.nChannels
                    : std::clamp((std::max(0, avail / 2 - extra) + m.gap) / (m.ctl + m.gap), 1, m.nChannels);
    }
    if (m.nPlugins > 0)
        plan.scrolls = tabsAreaNeed(m, plan.channelsShown, m.tabsIdealWidth) > avail;

    // Grupo derecho, colocado desde el borde: …, ›, ‹, bypass, B, A, Flotante, Parámetros, Escuchar, Cerrar, Editor.
    int right = m.width;
    const auto place = [&](Span& span, int width)
    {
        if (width <= 0)
            return;
        span = {std::max(0, right - width), std::min(width, std::max(0, right))};
        right = span.x - m.gap;
    };
    place(plan.more, w.more);
    place(plan.next, m.ctl);
    place(plan.prev, m.ctl);
    place(plan.bypass, m.ctl);
    place(plan.abB, w.ab);
    place(plan.abA, w.ab);
    place(plan.floatBtn, w.floatBtn);
    place(plan.params, w.params);
    place(plan.listen, w.listen);
    place(plan.closeAll, w.closeAll);
    place(plan.retry, w.retry);

    if (w.inMenuClose)
        plan.overflow.push_back(PanelBarItem::CloseAll);
    if (w.inMenuRetry)
        plan.overflow.push_back(PanelBarItem::Retry);
    if (w.inMenuAb)
    {
        plan.overflow.push_back(PanelBarItem::AbA);
        plan.overflow.push_back(PanelBarItem::AbB);
    }
    return plan;
}
} // namespace backlinedsp::ui
