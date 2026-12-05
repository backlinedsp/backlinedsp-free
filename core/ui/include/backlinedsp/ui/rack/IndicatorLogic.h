#pragma once

// WS-253 (a), ronda 4, N7 = Q: el indicador único de la barra superior, «N cortes · M avisos». Lógica pura (sin JUCE):
// qué texto lleva en cada nivel de acortado, qué parte lleva cada cosa y su nombre accesible. El componente
// (`CutsCounter`) sólo pinta lo que sale de aquí y el reparto de la barra (`planTopBar`) elige el nivel.
//
// Niveles (`IndicatorLevel`, de más a menos ancho):
//  - Full:  «7 cortes · 3 avisos»  (sin avisos sin ver, sólo «7 cortes»: el contador de siempre);
//  - Short: «7 · 3» con un icono por parte (cortes y avisos);
//  - Badge: un icono con una insignia (el número de avisos, o el de cortes si no hay avisos).
// El estado nunca va sólo en el color: icono, palabra o número y nombre accesible (que siempre dice la frase entera).
// @thread main

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"

#include <cstdint>
#include <string>

namespace backlinedsp::ui::indicator
{
/// Tope visible de la cuenta de avisos («99+»).
inline constexpr int kAlertsCap = 99;

/// De qué es el número de la insignia del nivel `Badge` (N12): el icono que la acompaña lo dice por su forma.
enum class BadgeOf : std::uint8_t
{
    None,  ///< sin insignia
    Cuts,  ///< el número de CORTES (icono de cortes: triángulo de aviso o comprobación)
    Alerts ///< el número de AVISOS (campana), sólo cuando no hay cortes que contar
};

struct Label
{
    std::string cuts;   ///< parte de cortes («7 cortes», «7»); vacía = el audio no da medida y no hay parte de cortes
    std::string alerts; ///< parte de avisos («3 avisos», «3», «Avisos»); vacía = sin parte de avisos
    /// Sólo en `Badge` (N12): la insignia. Enseña el número de CORTES («7», «99+»); con 0 cortes (o sin medida de
    /// audio) y avisos sin ver enseña el de AVISOS con la campana. Vacía = sin insignia.
    std::string badge;
    BadgeOf badgeOf = BadgeOf::None;
    /// Sólo en `Badge` (N12): hay avisos sin ver y la insignia es la de cortes, así que se marca con una marca de forma
    /// (un punto sin número) además del color ámbar o del relleno rojo.
    bool alertsMark = false;
    /// Hay algo que decir de los cortes / de los avisos (con `Badge` las partes van vacías pero esto se sabe igual).
    bool hasCuts = false;
    bool hasAlerts = false;
};

/// Forma del icono de una parte del indicador (N11, N12): cada parte lleva el suyo y se distinguen por la FORMA, no
/// sólo por el color. `Bell` (campana) es el de los avisos y no se parece a ninguno de los de cortes.
enum class Glyph : std::uint8_t
{
    Check,   ///< cortes: ninguno que preocupe (comprobación)
    Warning, ///< cortes: los hay (triángulo de aviso)
    Bell     ///< avisos
};

/// El icono de la parte de CORTES (el de siempre): comprobación sin cortes, triángulo con ellos. Pura.
[[nodiscard]] Glyph cutsGlyph(bool cutsWorry) noexcept;
/// El icono de la parte de AVISOS (siempre la campana, en ámbar y en rojo). Pura.
[[nodiscard]] Glyph alertsGlyph() noexcept;
/// WS-258 (D1): el icono del indicador cuando no hay nada que contar (audio cerrado y sin avisos): la campana, en gris.
/// Pura.
[[nodiscard]] Glyph idleGlyph() noexcept;
/// El icono de la insignia del nivel `Badge` según de qué es su número (N12): cortes -> el de cortes; avisos -> la
/// campana. Pura.
[[nodiscard]] Glyph badgeGlyph(BadgeOf of, bool cutsWorry) noexcept;

/// Tope visible de la cuenta de cortes en los rótulos cortos y la insignia («999+»).
inline constexpr std::uint64_t kCutsCap = 999;
/// La cuenta de cortes como texto en los rótulos cortos («7», «999+»).
[[nodiscard]] std::string cutsNumber(std::uint64_t total);

/// La cuenta de avisos como texto («3», «99+»).
[[nodiscard]] std::string alertsNumber(int count);

/// Lo que se escribe en cada nivel. `cutsVisible` = el audio da medida (abierto o con cortes). Con el audio cerrado,
/// sin cortes y sin avisos, el nivel `Full` dice «Avisos» (el indicador sigue siendo la entrada a la lista).
[[nodiscard]] Label labelFor(bool cutsVisible, std::uint64_t cutsTotal, const AlertsState& alerts,
                             IndicatorLevel level);

/// Texto de reserva de la parte de avisos en `Full`: el más ancho que puede salir con avisos («99+ avisos»). El ancho
/// no baila al cambiar la cuenta de 1 a 99.
[[nodiscard]] std::string alertsReserve(IndicatorLevel level);

/// Nombre accesible: sin avisos es el del contador de cortes de siempre; con avisos suma «3 avisos sin ver» y, si hay
/// un fallo que afecta al sonido, lo dice.
[[nodiscard]] std::string accessibleName(bool cutsVisible, const CutsSummary& summary, const AlertsState& alerts,
                                         bool open);
} // namespace backlinedsp::ui::indicator
