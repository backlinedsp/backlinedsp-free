#pragma once

// WS-252 (c): lógica pura del bus de escucha en la interfaz (sin JUCE). Textos, opciones de «Sale por», disponibilidad
// tal como la ve el técnico y el indicador de solo de la barra superior («ESCUCHA · Voz» en ámbar, «SOLO EN LA PA ·
// Voz» en rojo). Todo sale de `RackState::listen` y de los canales; nada toca el motor.
// Revisión de diseño aprobada: WS-181 v1 (maquetas 1, 2 y 4).

#include "backlinedsp/ui/rack/RackState.h"

#include <string>
#include <vector>

namespace backlinedsp::ui::listen
{
/// Cómo está la escucha para quien mira la pantalla.
enum class Availability : std::uint8_t
{
    Unknown,       ///< el motor no la publica (anterior a WS-252): la interfaz no enseña el bloque
    NotDesignated, ///< no hay salidas de escucha: los solos suenan en la PA
    Available,     ///< los solos suenan por la escucha
    Opening,       ///< las salidas existen en el dispositivo pero aún no están abiertas (reabrir, 1,5-5 s): transitorio
    MissingOutputs, ///< el dispositivo no tiene alguna de las salidas elegidas
    Overlap,        ///< algún canal sale por las salidas de la escucha
    NoDevice,       ///< no hay dispositivo de audio abierto
    Invalid         ///< la designación guardada no es válida
};

/// La disponibilidad con el número de salidas que tiene el dispositivo abierto (`io.outputNames.size()`): distingue
/// «le faltan» (más salidas de las que hay) de «se están abriendo» (`missingChannels` que cabe en el dispositivo).
[[nodiscard]] Availability availabilityOf(const ListenInfo& info, int deviceOutputs) noexcept;

/// «Sal 3-4» (un par de salidas consecutivas), «Sal 3» (una) o «Sal 3 y 5» (no consecutivas). Vacío sin salidas.
[[nodiscard]] std::string outputsLabel(const std::vector<int>& outputs);

/// Una elección del desplegable «Sale por».
struct OutputOption
{
    std::vector<int> outputs; ///< vacío = «Sin escucha» (quita la designación)
    std::string text;
    bool current = false;
};

/// Opciones de «Sale por»: «Sin escucha» primero, luego cada par de salidas libres consecutivas que empieza en una
/// salida impar (Sal 1-2, Sal 3-4…) y cada salida libre suelta (mono, E4). Las propias salidas de la escucha cuentan
/// como libres (`freeOutputs` ya las incluye). Si no hay ninguna salida libre sólo queda «Sin escucha» (el bloque dice
/// entonces `noFreeOutputsText()`).
[[nodiscard]] std::vector<OutputOption> outputOptions(const ListenInfo& info);

/// Rótulo del valor del desplegable: «Sal 3-4» o «Sin escucha».
[[nodiscard]] std::string selectedText(const ListenInfo& info);

/// ¿Alguna salida del dispositivo se puede ofrecer?
[[nodiscard]] bool hasFreeOutputs(const ListenInfo& info) noexcept;

// ---- Textos del bloque «Escucha (auriculares)» de Canales › Dispositivo (maqueta 1)
// -----------------------------------
[[nodiscard]] std::string headingText();              ///< «Escucha (auriculares)»
[[nodiscard]] std::string outputCaption();            ///< «Sale por»
[[nodiscard]] std::string pointCaption();             ///< «Punto»
[[nodiscard]] std::string levelCaption();             ///< «Nivel»
[[nodiscard]] std::string noFreeOutputsText();        ///< «Sin salidas libres: todas las usa algún canal»
[[nodiscard]] std::string outputLockedText();         ///< explicación de «Sale por» bloqueado con SHOW
[[nodiscard]] std::string pointText(bool afl);        ///< «PFL» / «AFL»
[[nodiscard]] std::string pointExplanation(bool afl); ///< qué significa cada punto, una frase
/// «−10,0 dB» en es, «−10.0 dB» en en (WS-327: separador del idioma activo; sólo desde el hilo de la interfaz).
[[nodiscard]] std::string levelText(float levelDb);
/// Etiqueta que lleva en la lista de salidas una salida de la escucha: «Escucha».
[[nodiscard]] std::string outputRowTag();
/// Una frase con el estado de la escucha para el bloque, y si es un aviso (true) o informativa (false).
struct StatusLine
{
    std::string text;
    bool warning = false;
};
[[nodiscard]] StatusLine statusLine(const RackState& state);

// ---- Indicador de la barra superior (maqueta 2) ---------------------------------------------------------------------
struct SoloChip
{
    bool visible = false;
    bool onListen = false; ///< true: «ESCUCHA» (ámbar); false: «SOLO EN LA PA» (rojo)
    int count = 0;
    std::string channel;             ///< nombre del canal (sólo si count == 1)
    std::string text;                ///< el rótulo tal como se pinta: «ESCUCHA · Voz» o «SOLO EN LA PA · 3 canales»
    std::string accessibleName;      ///< frase completa para el lector de pantalla
    std::vector<ChannelId> channels; ///< los canales en solo (lo que quita el toque)
};
/// Canales más largos que esto se acortan con «…» en el rótulo (el nombre entero va en el nombre accesible).
inline constexpr int kChipChannelChars = 14;
/// El rótulo del indicador de una forma concreta: `count == 1` lleva el nombre del canal (se acorta con «…» a
/// `kChipChannelChars`); con más, el recuento («99+» a partir de 100). Lo usa `soloChipOf` y la sonda de medida de la
/// barra superior (`RackTopBar::requiredWindowWidth`), así miden el texto real.
[[nodiscard]] std::string chipText(bool onListen, int count, const std::string& channel);
[[nodiscard]] SoloChip soloChipOf(const RackState& state);

// ---- Avisos ---------------------------------------------------------------------------------------------------------
/// Aviso persistente cuando el motor quita los solos al cambiar la salida de escucha (`solo.cleared`, maqueta 4).
[[nodiscard]] std::string soloClearedText();
/// WS-257 (b): el texto según la causa que manda el motor (`notice.reason`): «listenOutputsChanged» (la salida de
/// escucha cambió o se quitó) y «deviceChanged» (el dispositivo cambió o dejó de estar disponible); vacío,
/// «listenChanged» (legado) u otro valor dan el genérico de `soloClearedText()`.
[[nodiscard]] std::string soloClearedText(const std::string& reason);
inline constexpr const char* kSoloClearedKey = "solo.cleared";
/// Texto español de la acción del aviso. Ya no lo muestra ninguna pantalla (usan `actionOpenDeviceText()`, del
/// catálogo); queda porque un test de WS-252 lo fija y los tests existentes no se editan (WS-305, X2).
inline constexpr const char* kActionOpenDevice = "Canales \xE2\x80\xBA Dispositivo";
/// «Canales › Dispositivo»: el botón del aviso «solo.cleared» (en el idioma de la interfaz).
[[nodiscard]] std::string actionOpenDeviceText();

/// Códigos de aviso del motor que la interfaz reenvía (`Notice::code`).
[[nodiscard]] bool isListenNoticeCode(const std::string& code) noexcept;
} // namespace backlinedsp::ui::listen
