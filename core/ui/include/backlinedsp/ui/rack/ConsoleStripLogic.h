#pragma once

// WS-180 (c): lógica pura (sin JUCE) de la tira de canal «Consola»: escala en dB del fader alineada al recorrido real,
// segmentos de los medidores y reparto vertical de la tira. Sólo cambia dónde y cómo se pintan las marcas y los
// segmentos: la ley del fader (`MeterScale.h`: lineal en dB, −60…+6) y los umbrales del medidor (`kAmberFromDb`,
// `kRedFromDb`) son los de siempre.

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace backlinedsp::ui
{
// ---- Escala del fader --------------------------------------------------------------------------------------------

inline constexpr int kFaderMarkCount = 7;
/// Marcas de la escala de arriba abajo: +6, 0, −6, −12, −24, −48 y −∞ (el fondo del recorrido, −60 dB).
inline constexpr std::array<float, kFaderMarkCount> kFaderMarksDb{6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -48.0f, kMinDb};

/// Posición vertical (en px, coordenadas del componente) de un valor en dB para un recorrido que empieza en
/// `trackTop` y mide `trackHeight`. Es LA fórmula: el tirador, las marcas y el clic usan ésta.
[[nodiscard]] constexpr float faderYForDb(float trackTop, float trackHeight, float db) noexcept
{
    return trackTop + (1.0f - dbToFraction(db)) * trackHeight;
}

/// Inversa de `faderYForDb` (con la ley de siempre: lineal en dB, acotada a −60…+6).
[[nodiscard]] constexpr float faderDbForY(float trackTop, float trackHeight, float y) noexcept
{
    return fractionToDb(1.0f - (y - trackTop) / trackHeight);
}

struct FaderMark
{
    float db = 0.0f;
    int y = 0;          ///< fila de píxel de la marca (redondeada de `faderYForDb`)
    bool label = false; ///< lleva rótulo (sólo si no pisa el de otra marca más importante)
};

/// Marcas con su fila y si llevan rótulo. Orden de prioridad de los rótulos: 0, −∞, −12, −24, +6, −6, −48 (el 0 y el −∞
/// siempre se identifican); un rótulo no se pinta si queda a menos de `minLabelGapPx` de otro ya aceptado. La marca (la
/// raya) se pinta siempre.
[[nodiscard]] inline std::array<FaderMark, kFaderMarkCount> faderScale(float trackTop, float trackHeight,
                                                                       int minLabelGapPx) noexcept
{
    std::array<FaderMark, kFaderMarkCount> marks{};
    for (std::size_t i = 0; i < marks.size(); ++i)
    {
        marks[i].db = kFaderMarksDb[i];
        marks[i].y = static_cast<int>(std::floor(faderYForDb(trackTop, trackHeight, marks[i].db) + 0.5f));
    }
    constexpr std::array<std::size_t, kFaderMarkCount> priority{1, 6, 3, 4, 0, 2, 5};
    for (const auto idx : priority)
    {
        bool free = true;
        for (const auto& other : marks)
            if (other.label && std::abs(other.y - marks[idx].y) < minLabelGapPx)
                free = false;
        marks[idx].label = free;
    }
    return marks;
}

// ---- Cabecera ------------------------------------------------------------------------------------------------------

/// Ancho del bloque inverso del número. Normal: `ctl` (o lo que pida el número). Táctil: sólo lo que deja legible una
/// cifra de dos dígitos (`twoDigitsWidth` + 8), para que el nombre no tenga menos sitio que antes del rediseño.
[[nodiscard]] inline int headerNumberWidth(const LayoutMetrics& m, bool touch, int numberTextWidth,
                                           int twoDigitsWidth) noexcept
{
    return touch ? std::max(twoDigitsWidth, numberTextWidth) + 8 : std::max(m.ctl, numberTextWidth + 12);
}

/// Borde izquierdo del nombre dado el ancho del bloque (hueco de 4 px en Táctil, `gap` en Normal).
[[nodiscard]] inline int headerTitleLeft(const LayoutMetrics& m, bool touch, int numberWidth) noexcept
{
    return numberWidth + (touch ? 4 : m.gap);
}

/// Borde izquierdo del nombre antes del rediseño (insignia de `ctl/2` tras el margen, y el hueco): la línea base.
[[nodiscard]] inline int legacyTitleLeft(const LayoutMetrics& m) noexcept
{
    return m.stripPad + static_cast<int>(std::floor(0.5 * m.ctl + 0.5)) + m.gap;
}

/// Rótulo de una marca (UTF-8): «+6», «0», «−6», «−12», «−24», «−48», «−∞».
[[nodiscard]] inline std::string faderMarkText(float db)
{
    if (db <= kMinDb)
        return "\xe2\x88\x92\xe2\x88\x9e";
    if (db == 0.0f)
        return "0";
    const int v = static_cast<int>(std::lround(std::abs(db)));
    return (db > 0.0f ? "+" : "\xe2\x88\x92") + std::to_string(v);
}

// ---- Medidor por segmentos ----------------------------------------------------------------------------------------

/// Geometría de los segmentos de un medidor, precalculada al cambiar de tamaño (no en cada pintado). Los segmentos se
/// numeran desde abajo (0 = el más bajo); el segmento `i` ocupa, desde el borde inferior de la barra, los px
/// `[i·pitch, i·pitch + segPx)`. Una zona se decide por el centro del segmento contra los umbrales de siempre (por
/// encima del umbral).
struct MeterSegments
{
    int height = 0;  ///< alto útil de la barra (px)
    int segPx = 0;   ///< alto de un segmento
    int gapPx = 0;   ///< hueco entre segmentos
    int pitch = 0;   ///< segPx + gapPx
    int count = 0;   ///< segmentos que caben
    int amberPx = 0; ///< a partir de aquí (px desde abajo) la zona es ámbar (−12 dB)
    int redPx = 0;   ///< a partir de aquí la zona es roja (0 dBFS)

    [[nodiscard]] bool valid() const noexcept
    {
        return pitch > 0 && count > 0;
    }
    /// Borde inferior del segmento `i`, en px desde abajo.
    [[nodiscard]] int bottomPx(int i) const noexcept
    {
        return i * pitch;
    }
    [[nodiscard]] MeterZone zone(int i) const noexcept
    {
        const int centre2 = 2 * i * pitch + segPx; // 2 x centro, en px desde abajo
        // Estricto: un nivel justo en −12 dB (0 dBFS) no enciende ámbar (rojo), como la barra continua de antes.
        return centre2 > 2 * redPx ? MeterZone::Red : (centre2 > 2 * amberPx ? MeterZone::Amber : MeterZone::Green);
    }
    /// Segmentos encendidos para un nivel: los que tienen el centro por debajo (o a la altura) del nivel.
    [[nodiscard]] int lit(float db) const noexcept
    {
        if (!valid())
            return 0;
        const int px = dbToPixels(db, height);
        if (2 * px < segPx)
            return 0;
        return std::min(count, (2 * px - segPx) / (2 * pitch) + 1);
    }
    /// Cuántos segmentos hay de cada zona (suman `count`).
    [[nodiscard]] int countIn(MeterZone z) const noexcept
    {
        int n = 0;
        for (int i = 0; i < count; ++i)
            n += zone(i) == z ? 1 : 0;
        return n;
    }
};

[[nodiscard]] inline MeterSegments makeMeterSegments(int heightPx, int segPx, int gapPx) noexcept
{
    MeterSegments s;
    s.height = std::max(heightPx, 0);
    s.segPx = std::max(segPx, 1);
    s.gapPx = std::max(gapPx, 0);
    s.pitch = s.segPx + s.gapPx;
    s.count = s.height >= s.segPx ? (s.height + s.gapPx) / s.pitch : 0;
    s.amberPx = dbToPixels(kAmberFromDb, s.height);
    s.redPx = dbToPixels(kRedFromDb, s.height);
    return s;
}

// ---- Reparto vertical de la tira ----------------------------------------------------------------------------------

/// Alturas de los bloques de una tira del Rack (px) para un alto de cliente dado. Suman `rowHeight`
/// (= `clientHeight − windowChrome`). `zone` es el presupuesto `Z` de la zona de plugins (lo que no usan sus tarjetas
/// pasa al fader, WS-143); el cabecera NO cambia con el rediseño: el bloque inverso del número ocupa los mismos
/// `channelBar + ctl + stripPad` px que antes ocupaban la barra de color y la fila de título.
struct StripBlocks
{
    int header = 0;  ///< cabecera: bloque inverso del número, nombre, entrada y «⋯»
    int pad = 0;     ///< hueco entre la cabecera/zona y lo siguiente (`stripPad`)
    int zone = 0;    ///< presupuesto de la zona de plugins `Z`
    int readout = 0; ///< lectura en dB sobre el fader (`valueLine`)
    int fader = 0;   ///< recorrido y cabeza del fader `F`
    int buttons = 0; ///< hueco + fila M / S / B + hueco inferior
    int rowHeight = 0;

    [[nodiscard]] int sum() const noexcept
    {
        return header + pad + zone + readout + fader + buttons;
    }
};

[[nodiscard]] inline StripBlocks stripBlocks(const LayoutMetrics& m, int clientHeight) noexcept
{
    StripBlocks b;
    b.header = m.channelBar + m.ctl + m.stripPad;
    b.pad = m.stripPad;
    b.zone = cardZoneHeight(m, clientHeight);
    b.readout = m.valueLine;
    b.fader = faderHeight(m, clientHeight);
    b.buttons = m.gap + m.ctl + m.stripPad;
    b.rowHeight = clientHeight - windowChrome(m);
    return b;
}
} // namespace backlinedsp::ui
