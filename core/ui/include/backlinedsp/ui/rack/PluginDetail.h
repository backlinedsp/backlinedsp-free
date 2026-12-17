#pragma once

// Lo que una fuente sabe de un plugin además de lo que ya está en RackState (WS-032 a): sus parámetros y el estado de
// su editor nativo. Datos puros, sin JUCE. Lo consume IRackSource::pluginDetail() y la proyección de la pantalla del
// plugin (PluginScreenState.h).

#include "backlinedsp/Ids.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Estado de la ventana del editor nativo en el motor (`state.full.editors[nodeId].visibility`).
enum class EditorStatus : std::uint8_t
{
    Closed, ///< sin ventana (no figura en `editors`): memoria liberada
    Hidden, ///< creada y oculta
    Visible
};

/// Dónde está la ventana del editor según el motor (`state.full.editors[nodeId]`): píxeles lógicos de JUCE del
/// escritorio, índice de pantalla y la preferencia `fullscreen` que se le pasó (WS-032 b).
struct EditorWindowInfo
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int display = 0;
    bool fullscreen = false;
    std::string frame; ///< WS-092: "native" o "none" (`editors[id].frame`); vacío = el motor no lo publica
    /// WS-115 (nombres acordados con el motor): `editors[id].scale` (1,0 = a tamaño natural o redimensionado) y
    /// `editors[id].clipped` (no cabe ni escalado: el motor lo recorta con desplazamiento).
    double scale = 1.0;
    bool clipped = false;
    /// WS-123: `editors[id].owner`, el HWND de la ventana dueña aplicada (leído del SO por el motor); 0 = ninguna o el
    /// motor no lo publica (anterior a WS-123).
    std::uint64_t owner = 0;
    /// WS-134: `editors[id].window`, el HWND ACTUAL de la ventana del editor (cambia si el motor la recrea, WS-126); 0
    /// = sin ventana o el motor no lo publica. Quien necesite la ventana (capturas, pruebas) lo relee de aquí, no de
    /// `result.window`.
    std::uint64_t window = 0;

    friend bool operator==(const EditorWindowInfo&, const EditorWindowInfo&) = default;
};

/// WS-115: tamaño natural del editor y sus límites en píxeles lógicos, publicado antes de abrirlo
/// (`plugins[id].editorSize`). `known` = el motor lo publica.
struct EditorSizeInfo
{
    bool known = false;
    int width = 0;
    int height = 0;
    bool resizable = false;
    int minWidth = 0;
    int minHeight = 0;
    int maxWidth = 0;
    int maxHeight = 0;
    bool scalable = false;

    friend bool operator==(const EditorSizeInfo&, const EditorSizeInfo&) = default;
};

/// Un parámetro tal como lo publica `state.full.plugins[nodeId].params[paramId]`.
struct ParamView
{
    ParamId id;
    std::string name; ///< tal cual el motor; con prefijo "Grupo|Nombre" si el plugin los agrupa
    std::string unit;
    float value = 0.0f; ///< normalizado 0..1
    std::string text;   ///< texto del plugin ("-18.0 dB"); vacío = la UI muestra el porcentaje
    float defaultValue = 0.0f;
    int steps =
        0; ///< 0 = continuo; n > 0 = n valores (el `getNumSteps()` del plugin: 2 = interruptor), repartidos en 0..1
    bool discrete = false; ///< flag `discrete` del protocolo
    bool boolean = false;  ///< flag `boolean` del protocolo
    bool automatable = true;
    bool bypass = false; ///< bypass propio del plugin
    bool readOnly = false;
    bool hidden = false;
    std::string gestureSource; ///< "", "plugin" o "client": alguien está arrastrando el control

    friend bool operator==(const ParamView&, const ParamView&) = default;
};

/// Interruptor: flag `boolean`, o dos valores (`steps == 2`) sin el flag `discrete` que los marque como una lista.
[[nodiscard]] inline bool paramIsBoolean(const ParamView& p) noexcept
{
    return p.boolean || (p.steps == 2 && !p.discrete);
}

/// Discreto: flag `discrete`/`boolean` o un número de valores finito.
[[nodiscard]] inline bool paramIsDiscrete(const ParamView& p) noexcept
{
    return p.discrete || p.boolean || p.steps > 0;
}

/// Intervalos entre valores contiguos (valores - 1; un interruptor tiene 1). 0 = continuo.
[[nodiscard]] inline int paramIntervals(const ParamView& p) noexcept
{
    if (p.steps >= 2)
        return p.steps - 1;
    return p.boolean ? 1 : 0;
}

/// Lo que la fuente sabe de un plugin además de lo que ya está en RackState: parámetros y editor. Los parámetros van en
/// el orden del plugin (`paramOrder`) y sin filtrar.
struct PluginDetail
{
    bool known = false; ///< la fuente conoce el plugin
    bool hasEditor = false;
    EditorStatus editor = EditorStatus::Closed;
    /// Dónde está la ventana del editor según el motor (`editors[nodeId]`: bounds, display, fullscreen); sólo tiene
    /// sentido si `editor` != Closed (WS-032 b).
    EditorWindowInfo placement;
    /// WS-092: handle nativo (HWND) de la ventana del editor, tal como lo devolvió el último
    /// `editor.open`/`editor.show`
    /// (`result.window`, sólo UI local en Windows); 0 = no se conoce. Sirve para el orden Z, nunca para reparentar.
    std::int64_t editorWindow = 0;
    /// Texto con el que el motor rechazó la última orden `editor.*` de este plugin (p. ej. `plugin.noEditor`); vacío si
    /// la última salió bien o no hubo ninguna (WS-032 b).
    std::string editorError;
    /// WS-347: código estable de ese rechazo (`error.code` + «.» + `args.form`, p. ej. `plugin.noEditor.createFailed`);
    /// vacío si no se conoce. La pantalla decide por él si el texto del motor ya es una frase completa, sin mirar el
    /// idioma del texto.
    std::string editorErrorCode;
    EditorSizeInfo editorSize; ///< WS-115: tamaño natural del editor (`known = false` si el motor aún no lo publica)
    std::vector<ParamView> params;

    friend bool operator==(const PluginDetail&, const PluginDetail&) = default;
};
} // namespace backlinedsp::ui
