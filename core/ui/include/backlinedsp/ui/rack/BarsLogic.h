#pragma once

// WS-091 (ADR-0010): reparto de las barras superior e inferior
// de la v2 y cola de avisos flotantes. Puro y sin JUCE: los componentes miden sus textos con las fuentes de Plex y
// estas funciones deciden qué cabe, de modo que ningún tramo visible se solape con otro.
//
// Barra superior, de izquierda a derecha: zona de título (marca, nombre del show, insignia SHOW), bloque de snapshot
// entre dos chevrons y, a la derecha, estado, SHOW y PÁNICO. SHOW y PÁNICO nunca ceden sitio. Con la ventana estrecha
// se recorta, por este orden: el nombre del show, el estado, «sig.: …» (con el chip de cambios) y el nombre del
// snapshot (queda su número).

#include "backlinedsp/ui/rack/TopBarLayout.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Cuánto se ha recortado la barra superior. Cada nivel incluye los recortes del anterior.
enum class TopBarLevel : int
{
    Full = 0,       ///< todo visible
    NoShowName = 1, ///< sin el nombre del show
    NoStatus = 2,   ///< y sin el estado («48 kHz · 64 · CPU 23 %»)
    NoNext = 3,     ///< y sin «sig.: …» ni chip de cambios
    NumberOnly = 4, ///< y el snapshot sólo con su número
    /// WS-253 (a), arregla el desborde de WS-252 (c): y los indicadores de solo y de cortes se juntan al estado y a
    /// SHOW con UN hueco en vez de dos. No se recorta ninguna pieza: sólo se aprieta el espacio entre ellas.
    TightGaps = 5,
    /// WS-253 (a), ronda 4: ÚLTIMO recurso, sólo con el indicador ya en icono con insignia y la letra XL en la ventana
    /// mínima de Táctil (le faltaban 2 px): el hueco entre SHOW, el estado y el indicador de solo pasa a la mitad. Nada
    /// se recorta ni se solapa.
    TighterGaps = 6
};

/// WS-253 (a), ronda 4 (N7 = Q): cuánto se ha acortado el rótulo del indicador único «N cortes · M avisos» de la barra
/// superior. El rótulo se acorta ANTES de recortar el bloque de snapshot (que es de directo) y después de ceder el
/// nombre del show y el estado.
enum class IndicatorLevel : int
{
    Full = 0,  ///< «7 cortes · 3 avisos»
    Short = 1, ///< «7 · 3», un icono por parte
    Badge = 2  ///< un icono con una insignia numérica
};

struct TopBarMeasure
{
    int width = 0; ///< ancho interior (sin márgenes laterales)
    int gap = 8;
    int ctl = 44;
    bool showMode = false;
    int brandW = 0;    ///< «BacklineDSP»
    int nameW = 0;     ///< nombre del show completo
    int minNameW = 0;  ///< por debajo de esto el nombre no se dibuja
    int badgeFull = 0; ///< insignia con icono: textos largo, medio y corto
    int badgeMedium = 0;
    int badgeShort = 0;
    int swatchW = 6;   ///< muestra de color del snapshot
    int swatchGap = 8; ///< entre la muestra y el texto
    int snapNameW = 0; ///< «12 · Canción 3»
    int snapNumW = 0;  ///< «12»
    int nextW = 0;     ///< «sig.: Canción 4»; 0 = no hay siguiente
    int chipW = 0;     ///< chip de cambios (WS-081); 0 = sin chip
    int statusW = 0;   ///< estado completo (con el hueco de «cortes»); 0 = sin estado
    int counterW = 0;  ///< WS-153 (c): el indicador (cortes y avisos) a su ancho `Full`, que sobrevive al recorte del
                       ///< estado; 0 = no debe sobrevivir (los tests antiguos de la barra)
    /// WS-253 (a), ronda 4: el indicador acortado (`Short`, `Badge`). 0 = sin ese nivel (se queda el anterior). El
    /// estado
    /// (`statusW`) cuenta el indicador a su ancho `Full`: al acortarlo, la barra gana la diferencia.
    int counterShortW = 0;
    int counterBadgeW = 0;
    int showW = 0;  ///< interruptor SHOW
    int panicW = 0; ///< PÁNICO
    /// WS-252 (c): indicador de solo («ESCUCHA · Voz» / «SOLO EN LA PA · Voz»); 0 = no hay solos. Va a la izquierda del
    /// estado y NUNCA se recorta: cede antes el nombre del show, luego el estado y lo demás de la barra.
    int soloW = 0;
    /// WS-253 (ronda 7b): ancho MÍNIMO del indicador de solo (el nombre del canal recortado con «…» a un suelo corto;
    /// «N canales» y el prefijo con su icono nunca se recortan). `soloW` es el preferido. 0 o >= `soloW` = no cede (el
    /// de antes).
    int soloMinW = 0;
};

struct TopBarPlan
{
    TopBarLevel level = TopBarLevel::Full;
    bool fits = true; ///< false si ni con el máximo recorte caben las piezas fijas
    Span title;       ///< zona de título (x relativo al borde izquierdo interior)
    Span prev, block, swatch, snapText, chip, next;
    Span status, show, panic;
    Span solo; ///< WS-252 (c): indicador de solo (vacío si no hay solos)
    bool showName = true, showStatus = true, showNext = true, numberOnly = false;
    /// WS-253 (ronda 7b): el indicador de solo se ha encogido hacia su mínimo (`solo` mide entre `soloMinW` y `soloW`).
    bool soloShrunk = false;
    bool counterOnly = false; ///< WS-153 (c): sin estado, pero con el contador de cortes (ocupa `status`)
    /// WS-253 (a), ronda 4: nivel de acortado del indicador de cortes y avisos (su ancho es el de ese nivel).
    IndicatorLevel indicator = IndicatorLevel::Full;
};

/// Elige el menor recorte con el que todo cabe y reparte los tramos. Pura. Ningún tramo no vacío se solapa con otro ni
/// sale de [0, width] mientras `fits`.
[[nodiscard]] TopBarPlan planTopBar(const TopBarMeasure& m) noexcept;

/// WS-253 (ronda 6, N10): el ancho interior MÍNIMO con el que `planTopBar` hace caber `m` (con todos los niveles de
/// acortado: último escalón de la escalera). Se busca con el propio `planTopBar` (búsqueda binaria sobre `fits`, que es
/// monótono en el ancho): no hay ninguna constante. Ignora `m.width`. Pura.
[[nodiscard]] int minTopBarWidth(const TopBarMeasure& m) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// Franja de modos (WS-114 b, ADR-0012 decisión 2): sustituye a la barra inferior de WS-091. Cinco modos a la izquierda
// y, a la derecha, contador de Free, latencia, paleta y el icono de Ajustes. Heredera de `planBottomBar`.
// ---------------------------------------------------------------------------------------------------------------------
inline constexpr int kModeBarCount = 5; // WS-227: Rack, Cadena, Cues, Canales y Mapping (se retiró Directo)

struct ModeBarMeasure
{
    int width = 0; ///< ancho interior
    int gap = 8;
    int ctl = 44;
    std::array<int, kModeBarCount> modeLabelled{}; ///< ancho de cada botón de modo con icono y rótulo
    int paletteW = 44;
    int libraryW = 0;     ///< icono de la biblioteca de plugins (CA-b6; siempre sólo icono); 0 = no existe
    int settingsW = 44;   ///< icono de Ajustes (siempre sólo icono)
    int helpW = 0;        ///< botón «?» de ayuda (WS-154; siempre sólo icono); 0 = no existe
    int counterW = 0;     ///< «4/4 canales · 5/5 plugins»; 0 = Pro, sin contador
    int latencyW = 0;     ///< «Latencia 4,2 ms»; 0 = sin dato
    bool compact = false; ///< preferencia «Barra de modos compacta»: fuerza sólo iconos (mismo alto)
};

struct ModeBarPlan
{
    bool labels = true; ///< con rótulo; false = todos sólo icono (nunca mezclados)
    bool showCounter = true;
    bool showLatency = true;
    bool fits = true; ///< false si ni con sólo iconos, sin contador y sin latencia caben los modos
    std::array<Span, kModeBarCount> mode;
    Span counter, latency, library, palette, settings, help;
    /// WS-253 (a): la línea de motivo ocupa lo que queda libre entre el último modo y la biblioteca (o la paleta): el
    /// sitio del contador y la latencia, que se callan mientras haya un motivo. Vacío si no queda hueco.
    Span reason;
};

/// Primero todos los modos con rótulo; si no caben, todos sólo icono; después cae el contador y por último la latencia.
/// Los modos nunca se recortan ni se mezclan rótulos con iconos. Con `compact` empieza por los iconos. Pura.
[[nodiscard]] ModeBarPlan planModeBar(const ModeBarMeasure& m) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// Fila única del panel de edición (WS-139): Volver, selector de canal, pestañas de la cadena y «+» y,
// a la derecha, acciones. Sustituye a la barra del panel y a la franja de pestañas (ahorra 52 px N / 64 px T).
// ---------------------------------------------------------------------------------------------------------------------
/// Cuánto se ha recortado la fila. Cada nivel incluye los recortes del anterior.
enum class PanelBarLevel : int
{
    Full = 0,       ///< rótulos en Volver, Parámetros, Flotante y «Escuchar sin plugin»; nombre del canal activo
    ListenIcon = 1, ///< «Escuchar» sólo icono
    IconsOnly = 2,  ///< Volver, Parámetros y Flotante sólo icono (todos a la vez); canal activo sólo número
    OverflowMenu =
        3,       ///< «Cerrar todas» y «Editor» pasan al menú «…» («Escuchar» exige mantener pulsado: no es del menú)
    AbInMenu = 4 ///< y A/B también
};

/// Piezas que pueden ir al menú «…».
enum class PanelBarItem : std::uint8_t
{
    CloseAll,
    Retry,
    AbA,
    AbB
};

struct PanelBarMeasure
{
    int width = 0; ///< ancho interior (sin márgenes laterales)
    int gap = 8;
    int ctl = 44;
    int nChannels = 0;
    int nPlugins = 0;
    int tabsIdealWidth = 0; ///< ancho de todas las pestañas a su tamaño ideal, con separaciones (0 = ninguna)
    int backLabelled = 0;   ///< anchos con rótulo; con icono miden `ctl`
    int paramsLabelled = 0;
    int floatLabelled = 0;
    int listenLabelled = 0;
    bool hasParams = true, hasFloat = true, hasAb = true, hasListen = true, hasCloseAll = false, hasRetry = false;
    /// WS-209 (c): ancho del título del plugin activo cuando la fila no lleva pestañas de plugin (`nPlugins` = 0): el
    /// tramo no reserva «+» y el título se acorta antes que el selector de canal. 0 = el reparto de siempre.
    int titleW = 0;
};

struct PanelBarPlan
{
    PanelBarLevel level = PanelBarLevel::Full;
    bool fits = true;         ///< false si ni con el máximo recorte caben las piezas mínimas
    bool channelNames = true; ///< el canal activo lleva su nombre (L0–L1)
    bool scrolls = false;     ///< las pestañas de plugin se desplazan
    int channelsShown = 0;    ///< botones del selector de canal visibles
    Span back, tabs;          ///< `tabs` = selector + pestañas + «+» (lo coloca `ChainTabsBar`)
    Span retry, closeAll, listen, params, floatBtn, abA, abB, bypass, prev, next, more;
    std::vector<PanelBarItem> overflow; ///< lo que contiene el menú «…» (vacío = sin botón «…»)
};

/// Elige el menor recorte con el que el área de pestañas queda cómoda (selector con hasta 6 canales y las pestañas a su
/// ancho ideal, con tope) y reparte los tramos. Pura. Ningún tramo no vacío se solapa ni sale de [0, width] mientras
/// `fits`. Bypass, ‹ ›, Parámetros y Flotante nunca salen.
[[nodiscard]] PanelBarPlan planPanelBar(const PanelBarMeasure& m) noexcept;

// ---------------------------------------------------------------------------------------------------------------------
// Clase de aviso (WS-091; WS-253 a: ya no hay avisos flotantes, la clase decide el canal: línea de motivo o nada)
// ---------------------------------------------------------------------------------------------------------------------
enum class FloatNoticeKind : std::uint8_t
{
    Info,   ///< confirmación de lo que se acaba de hacer (WS-253 a: no se muestra)
    Error,  ///< el rechazo de una orden: va a la línea de motivo
    Warning ///< aviso de lo que se acaba de intentar: va a la línea de motivo
};
} // namespace backlinedsp::ui
