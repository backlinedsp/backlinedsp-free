#pragma once

// Modelo de vista de la pantalla "plugin a pantalla completa" (WS-032 a). Datos puros, sin JUCE: la
// pantalla lee un PluginScreenState y manda sus órdenes por IRackSource (param.set, param.gesture, editor.*,
// plugin.replace). Lo que la fuente sabe de un plugin (parámetros y estado del editor) viaja en PluginDetail; la
// proyección buildPluginScreenState() lo une con el RackState (canal, posición, bypass, vecinos) y filtra, agrupa y
// ordena los parámetros para la UI genérica.

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/rack/PluginDetail.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Un parámetro ya preparado para pintarlo: nombre sin grupo y su grupo.
struct ParamRow
{
    ParamView param;
    std::string displayName; ///< sin el prefijo de grupo
    std::string group;       ///< vacío = sin grupo
    bool key = false;        ///< WS-074: es un parámetro clave del plugin (pin "Clave" encendido)

    friend bool operator==(const ParamRow&, const ParamRow&) = default;
};

/// Un tramo contiguo de `PluginScreenState::params` que comparte grupo.
struct ParamGroup
{
    std::string name; ///< vacío = parámetros sin grupo (van primero)
    int first = 0;
    int count = 0;
    bool key = false; ///< WS-074: es la sección "Clave" (parámetros clave, por delante del resto)

    friend bool operator==(const ParamGroup&, const ParamGroup&) = default;
};

/// Slot vecino al que saltan ◀ ▶.
struct PluginNeighbour
{
    PluginId plugin;
    ChannelId channel;
    int channelNumber = 0; ///< 1-based
    int slotIndex = 0;     ///< 0-based dentro de su canal
    bool otherChannel = false;

    friend bool operator==(const PluginNeighbour&, const PluginNeighbour&) = default;
};

struct PluginScreenState
{
    bool valid = false; ///< false si el plugin ya no existe (se quitó): la pantalla vuelve al Rack
    PluginId plugin;
    ChannelId channel;
    int channelNumber = 0; ///< 1-based
    int slotIndex = 0;     ///< 0-based
    int slotCount = 0;     ///< slots del canal
    std::string channelName;
    std::string label;
    std::string format;
    std::string uid;         ///< WS-074: con `format` identifica el tipo de plugin (perfil de parámetros clave)
    std::string vendor;      ///< WS-079: fabricante para la cabecera de identidad; vacío = no se sabe
    SlotThumbnail thumbnail; ///< WS-079: metadatos de la miniatura del editor (la imagen se pide aparte)
    bool bypass = false;
    bool listenBypassKnown =
        false;                 ///< WS-220 (b): el motor publica `listenBypass` (si no, «Escuchar» usa `plugin.bypass`)
    bool listenBypass = false; ///< WS-220 (b): algún cliente mantiene «Escuchar sin plugin» (no es el bypass guardado)
    bool missing = false;
    bool active = true;
    bool hasEditor = false;
    bool showMode = false;
    float latencyMs = 0.0f;
    EditorStatus editor = EditorStatus::Closed;
    EditorWindowInfo editorWindow;  ///< dónde está la ventana del motor (sólo con `editor` != Closed) (WS-032 b)
    std::int64_t editorHandle = 0;  ///< WS-092: HWND de la ventana del editor (`result.window`); 0 = no se conoce
    EditorSizeInfo editorSize;      ///< WS-115: tamaño natural del editor (`known` = el motor lo publica)
    std::string editorError;        ///< rechazo del motor a la última orden de editor ("" = ninguno) (WS-032 b)
    std::string editorErrorCode;    ///< WS-347: código del rechazo (`PluginDetail::editorErrorCode`)
    std::vector<ParamRow> params;   ///< visibles, agrupados (los sin grupo primero) y en el orden del plugin
    std::vector<ParamGroup> groups; ///< tramos de `params`; vacío si no hay ningún parámetro visible
    int hiddenParams = 0;
    /// WS-074: ids de los parámetros clave resueltos (perfil o heurística), en orden de aparición. Los pone
    /// `applyKeyParams()`; con ellos la sección "Clave" va primero en `params`. WS-073/075 los leen sin recalcular.
    std::vector<ParamId> keyParams;
    std::optional<PluginNeighbour> prev; ///< vacío en el primer slot del primer canal con slots
    std::optional<PluginNeighbour> next; ///< vacío en el último slot del último canal con slots
    /// WS-226: la pantalla muestra un canal SIN plugins (`valid` = true, `plugin` inválido, `slotCount` = 0). Al final
    /// del struct: no cambia ningún campo anterior.
    bool emptyChannel = false;

    friend bool operator==(const PluginScreenState&, const PluginScreenState&) = default;
};

/// Proyección pura: RackState + PluginDetail -> lo que pinta la pantalla. `valid = false` si el plugin no está en
/// ningún canal.
[[nodiscard]] PluginScreenState buildPluginScreenState(const RackState& rack, PluginId plugin,
                                                       const PluginDetail& detail);

/// WS-226: el estado de la pantalla para un canal sin plugins («Sin plugins»): `valid` = true y `emptyChannel` = true
/// si el canal existe y no tiene ninguno; `valid` = false si no existe o ya tiene plugins (entonces se entra en uno).
[[nodiscard]] PluginScreenState buildEmptyChannelState(const RackState& rack, ChannelId channel);

/// Texto para el usuario cuando el editor nativo no está disponible (WS-032 b). `hasEditor` = lo que dice el catálogo;
/// `engineMessage` = el rechazo del motor ("" = ninguno). Sin editor propio (también un CLAP sin GUI) explica que
/// queda la interfaz genérica; con editor pero rechazado por el motor, lo cuenta con el texto del motor.
[[nodiscard]] std::string editorUnavailableText(bool hasEditor, const std::string& engineMessage,
                                                std::string_view engineCode = {});

/// Parte "Grupo|Nombre" en grupo y nombre. Sin barra, el grupo es vacío. Quita espacios sobrantes.
struct SplitName
{
    std::string group;
    std::string name;
};
[[nodiscard]] SplitName splitParamName(std::string_view name);

/// Valor ajustado a la rejilla del parámetro (0..1; con `steps` > 0, al múltiplo de 1/steps más cercano).
[[nodiscard]] float snapParamValue(const ParamView& param, float value) noexcept;

/// Texto del valor: el del plugin si lo hay; si no, el porcentaje ("62 %").
[[nodiscard]] std::string paramValueText(const ParamView& param);

/// Interpreta lo que el usuario escribe en el campo de valor: un porcentaje del recorrido ("55", "55 %", "55,5%").
/// nullopt si no es un número; el resultado se recorta a 0..1 y se ajusta a la rejilla.
[[nodiscard]] std::optional<float> parseParamInput(const ParamView& param, std::string_view text);

/// Texto con el que se rellena el campo de valor al editarlo: el porcentaje con un decimal como máximo ("62,5").
[[nodiscard]] std::string paramInputText(const ParamView& param);

/// Valor tras mover el control un paso con el teclado (+1/-1): 1/steps en discretos, 1 % en continuos (10 % con
/// `coarse`).
[[nodiscard]] float stepParamValue(const ParamView& param, int direction, bool coarse) noexcept;
} // namespace backlinedsp::ui
