#pragma once

// WS-075: textos y datos puros de la tira de canal y de la sección de salida del Rack v2. Sin JUCE.

#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
// ---- WS-196: canales físicos que el dispositivo actual no tiene -----------------------------------------------------
// Un patch que apunta a una entrada o salida que el dispositivo no tiene es un estado válido (sesión hecha con otra
// interfaz, ampliador o tarjeta Dante desconectados): el canal se ve y se edita, por ahí no pasa audio y se rotula
// «no disponible». Al volver un dispositivo con esos canales, funciona sin tocar nada.

/// Canales físicos de entrada (`input`) o de salida que ofrece el dispositivo publicado; -1 si no se sabe (el motor no
/// publica ningún nombre de entrada ni de salida: sin dispositivo abierto o sin conexión), y entonces no se marca nada.
[[nodiscard]] int devicePortCount(const RackState& state, bool input) noexcept;
/// Los canales físicos de `ports` (desde 1) por encima de `available`, ordenados y sin repetir (vacío si no se sabe).
[[nodiscard]] std::vector<int> missingPorts(const std::vector<int>& ports, int available);
/// «no disponible» si falta todo el patch del lado, «3 no disponible» / «3-4 no disponible» si falta una parte; vacío
/// si está todo, si no hay patch o si no se sabe (`available` < 0).
[[nodiscard]] std::string unavailableText(const std::vector<int>& ports, int available);

/// Origen de la entrada de un canal para la cabecera: "Ent 1", "Ent 1-2" (consecutivas), "Ent 1, 3"; "Envíos" si el
/// canal no tiene entrada física y recibe envíos (un bus); "Sin entrada" en otro caso. WS-196: con `inputsAvailable` >=
/// 0, una entrada que el dispositivo no tiene añade « · no disponible» («Ent 3 · no disponible»).
[[nodiscard]] std::string sourceCaption(const ChannelView& channel, int inputsAvailable = -1);

/// WS-180 (c): línea de la cabecera «Consola» bajo el nombre: la entrada y el tipo, «Ent 1 · mono», «Ent 3-4 ·
/// estéreo»; un bus, «BUS · Envíos» (o «BUS · Ent 5-6 · estéreo»). Con más de dos entradas o ninguna, sólo
/// `sourceCaption`. WS-196: una entrada que el dispositivo no tiene sustituye el tipo por «no disponible» («Ent 3 · no
/// disponible»); con la entrada presente y una salida ausente, «Ent 1 · Sal 3 no disponible».
[[nodiscard]] std::string stripOriginCaption(const ChannelView& channel, int inputsAvailable = -1,
                                             int outputsAvailable = -1);

/// WS-180 (c): línea bajo «Salida»: «Sal 1-2» (consecutivas), «Sal 1, 3» (salteadas); «Sal -» sin ninguna.
[[nodiscard]] std::string outputCaption(const std::vector<int>& physical);

/// Salidas físicas en uso (desde 1, ordenadas y sin repetir): las de los canales activos. Sin ninguna, las dos primeras
/// (L y R), que es lo que enseña la sección de salida de una sesión sin patch. WS-196: con el dispositivo conocido,
/// sólo las que existen (una salida que no tiene no lleva medidor; el canal la rotula «no disponible» en Canales).
[[nodiscard]] std::vector<int> usedOutputs(const RackState& state);

/// Cuántos medidores se dibujan en la sección de salida (como mucho 8) y cuántas salidas quedan fuera ("+N salidas").
struct OutputSplit
{
    int shown = 0;
    int hidden = 0;
};
[[nodiscard]] OutputSplit splitOutputs(int outputs) noexcept;

/// Texto de la línea de envíos de una tira: "Envíos: 2" (vacío si no hay).
[[nodiscard]] std::string sendsCaption(const ChannelView& channel);

// ---- WS-205: el pie de la tira del Rack dice por dónde sale el canal y a qué buses manda
// --------------------------------

/// Pie de la tira. `out`: «→ Sal 1-2», «→ Sal 1, 3», «→ Sal 3 · no disponible» (WS-196) o «Sin salida». `sends`: los
/// envíos a buses con su nivel, «↗ Reverb −12 · Delay −∞»; vacío sin envíos a buses (las keys, `toSidechain`, se ven en
/// el compresor). Un envío con mute sale «Reverb mute».
struct StripRoute
{
    std::string out;
    std::string sends;
    bool outMissing = false; ///< alguna salida del canal no existe en el dispositivo (WS-196)
    int sendCount = 0;       ///< envíos a buses del canal (los que caben y los que no)
    int sendsHidden = 0;     ///< los que `sends` resume en «+N»
    std::string
        outShort; ///< `out` con «n/d» en vez de «no disponible» («→ Sal 3 · n/d»); igual a `out` si no falta nada
};

/// Los envíos del canal que van a un bus.
[[nodiscard]] int busSendCount(const ChannelView& channel);

/// Ruta del pie de la tira: la salida física y los envíos a buses con como mucho `maxChars` caracteres cada línea.
/// Lo que no cabe se resume: los envíos con «+N» (siempre queda el primero, con el nombre acortado con «…» si hace
/// falta) y la salida cortada en una palabra entera con «…». `outputsAvailable` < 0: no se sabe (no se marca nada).
/// Pura. El canal se toma de `rack` por su id; uno que no existe da una ruta vacía.
[[nodiscard]] StripRoute stripRoute(const RackState& rack, ChannelId channel, int maxChars, int outputsAvailable = -1);
/// Lo mismo con la vista del canal que ya se tiene (`rack` sólo da los nombres de los buses).
[[nodiscard]] StripRoute stripRoute(const RackState& rack, const ChannelView& channel, int maxChars,
                                    int outputsAvailable = -1);

/// WS-205 (cambio de diseño): el pie es UNA fila con dos zonas, la ruta a la izquierda y los envíos a la derecha.
/// Reparte `totalWidth` px: sin envíos la ruta ocupa toda la fila; con envíos la ruta se queda con lo que pide
/// (`routeWanted`, como mínimo `minZone`) y los envíos con el resto (también como mínimo `minZone`), con `gap` entre
/// ambas.
struct FooterSplit
{
    int routeW = 0;
    int sendsW = 0;
};
[[nodiscard]] FooterSplit splitFooterWidth(int totalWidth, int gap, int routeWanted, int minZone,
                                           bool hasSends) noexcept;

/// Textos y anchuras del pie de un canal para una fila de `totalWidth` px. `textWidth` mide un texto UTF-8 en px (la
/// vista usa la fuente real) y `pad` es el relleno de cada celda a cada lado. La ruta se mantiene entera si puede; si
/// no, con «n/d» y, en último caso, cortada en una palabra entera con «…». Los envíos se resumen con «+N» y, si ni así
/// caben, sólo «↗ N». Nunca se parte una palabra por la mitad ni se solapan las zonas.
struct FooterLayout
{
    std::string out;
    std::string sends; ///< vacío sin envíos a buses
    bool outMissing = false;
    int routeW = 0;
    int sendsW = 0;
    std::string outFull; ///< la ruta entera, para la ayuda y el lector de pantalla
    std::string sendsFull;
};
[[nodiscard]] FooterLayout footerLayout(const RackState& rack, const ChannelView& channel, int outputsAvailable,
                                        int totalWidth, int minZone, int gap, int pad,
                                        const std::function<int(const std::string&)>& textWidth);

// ---- WS-219 (c, 6A): franja «ESCUCHANDO ENTRADA» de la tira
// ----------------------------------------------------------
/// El canal está en «Escuchar entrada» según el estado publicado (lo mantenga este cliente u otro); un motor sin la
/// clave
/// (`listenInputKnown` falso) no escucha.
[[nodiscard]] inline bool stripListening(const ChannelView& channel) noexcept
{
    return channel.listenInputKnown && channel.listenInput;
}
/// Texto de la franja en `availableWidth` px: «ESCUCHANDO ENTRADA», si no cabe «ESCUCHANDO» y, si tampoco, vacío (sólo
/// la franja).
[[nodiscard]] std::string stripListenText(int availableWidth, const std::function<int(const std::string&)>& textWidth);
/// Nombre accesible de la tira («Canal 3: Voz») y, escuchando la entrada, «Canal 3: Voz, escuchando la entrada».
/// `position` es el número de la tira (empieza en 1).
[[nodiscard]] std::string stripAccessibleName(const ChannelView& channel, int position);
/// Sólo el final «, escuchando la entrada» (vacío sin escucha). Lo usa un test de WS-219; la tira usa
/// `stripAccessibleName`.
[[nodiscard]] std::string stripListenSuffix(const ChannelView& channel);

// ---- WS-209 (a): botones de la cabecera de la tira ------------------------------------------------------------------

/// Qué botones lleva la cabecera de la tira y cuánto título queda. Prioridad: «⋯» siempre; el icono de grafo sólo si el
/// título conserva al menos `ctl` px de ancho. WS-225 (a2): el botón aparte de acceso rápido a la pantalla de plugin
/// desapareció: el NOMBRE del canal es ese botón (en un canal activo), así que el título recupera su ancho. Entre
/// botones y título hay 4 px.
struct StripHeaderButtons
{
    bool graph = false;
    int titleWidth = 0; ///< ancho que queda al nombre, entre `titleLeft` y el primer botón
};
/// `active` se conserva en la firma, pero ya no cambia nada: el botón aparte desapareció y un canal inactivo tiene el
/// mismo título.
[[nodiscard]] StripHeaderButtons stripHeaderButtons(int stripWidth, int pad, int ctl, int titleLeft, bool active,
                                                    bool nonLinear) noexcept;

// ---- WS-225 (a2): el nombre del canal reduce la letra antes de cortarse
// ----------------------------------------------

/// Tamaño de letra mínimo del nombre del canal en la cabecera (px) antes de recurrir a la elipsis.
inline constexpr float kStripNameMinSize = 13.0f;
/// Paso con el que se reduce la letra (px).
inline constexpr float kStripNameStep = 0.5f;

struct NameFit
{
    float size = 0.0f;      ///< tamaño de letra elegido (px)
    bool truncated = false; ///< ni al mínimo cabe: el texto se corta con «…»
};
/// Tamaño del nombre: `maxSize` si cabe en `available` px; si no, baja de `kStripNameStep` en `kStripNameStep` hasta el
/// primero que cabe, sin pasar de `minSize` (o de `maxSize`, si éste fuera menor). Si ni al mínimo cabe, devuelve el
/// mínimo con `truncated` (entonces la tira corta con «…»). `widthAt(size)` mide el texto a ese tamaño. Función pura.
[[nodiscard]] NameFit stripNameFit(int available, float maxSize, float minSize,
                                   const std::function<int(float)>& widthAt) noexcept;

/// Una opción de «Va a» (la lista que abre la ruta de la tira): un patch de salida.
struct RouteEntry
{
    std::string id;         ///< «route:none», «route:1», «route:1,2»
    std::string text;       ///< lo que se lee: «Sal 1-2 · Salida 1/2», «en uso: …», «no disponible»
    std::vector<int> ports; ///< canales físicos (desde 1); vacío = «Sin salida»
    bool current = false;   ///< es exactamente el patch actual del canal
    bool dimmed = false;    ///< con SHOW: se ve atenuada y tocarla explica por qué no se puede
    std::string reason;     ///< el motivo cuando `dimmed`
    // --- WS-166 (a): los grupos de «Va a» (al final del struct) ---
    /// Qué es la opción: una salida física (`routeEntries`), un grupo («→ 6 Batería») o «+ Nuevo grupo…».
    enum class Kind : std::uint8_t
    {
        Physical,
        Group,
        NewGroup
    };
    Kind kind = Kind::Physical;
    ChannelId group;              ///< el bus de un `Kind::Group`
    bool separatorBefore = false; ///< la primera de los grupos: las vistas ponen una línea encima
    // --- fin WS-166 ---

    friend bool operator==(const RouteEntry&, const RouteEntry&) = default;
};
/// Motivo de que «Va a» esté bloqueado con SHOW (el mismo texto que el de la key).
[[nodiscard]] std::string routeShowReason();
/// Las opciones de «Va a» del canal: las de `patchOptions(rack, canal, false)` (Sin salida, mono, pares estéreo, «en
/// uso: …»). Vacío si no hay dispositivo, el canal no existe o está inactivo (fuera del límite de la edición). Con
/// `showMode` todas atenuadas con `routeShowReason`.
[[nodiscard]] std::vector<RouteEntry> routeEntries(const RackState& rack, ChannelId channel, bool showMode);
/// WS-166 (a): «6 Batería» (posición en el Rack y nombre) del canal `id`; «?» si ya no existe.
[[nodiscard]] std::string rackChannelLabel(const RackState& rack, ChannelId id);
/// WS-166 (a): hacia dónde sale el canal contando el grupo: «6 Batería» (sólo grupo) o «Sal 1-2 + 6 Batería»; vacío si
/// el canal no sale a ningún grupo (entonces vale `outputCaption`).
[[nodiscard]] std::string groupRouteCaption(const RackState& rack, const ChannelView& channel);
/// WS-166 (a): quién sale por el grupo `bus`, en el orden del Rack («3 Bombo», «4 Caja»).
[[nodiscard]] std::vector<ChannelId> channelsOutTo(const RackState& rack, ChannelId bus);
/// Aplica una opción: UNA orden `channel.set {out}` (`setChannelPatch`). La opción vigente no manda nada (`NoChange`).
[[nodiscard]] CommandResult applyRoute(IRackSource& source, ChannelId channel, const std::vector<int>& ports);
} // namespace backlinedsp::ui
