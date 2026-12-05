#pragma once

// WS-124: inventario de las capas que pueden dibujarse mientras hay un editor nativo abierto (el del hueco del panel o
// una ventana flotante). El editor es una ventana del motor por encima de la app: cualquier capa de la app que caiga
// bajo él queda tapada, así que cada fila dice qué se espera, en qué estado está hoy y qué prueba la cubre. Lógica
// pura, sin JUCE. La matriz «Capas sobre el editor nativo» de la documentación de la interfaz repite estos mismos
// identificadores y `Ws124LogicTests` comprueba que todos aparecen en el documento.

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Qué hace la app con el editor cuando la capa se dibuja.
enum class LayerResponse : std::uint8_t
{
    HideRestore,  ///< `editor.hide` al abrir la capa y `editor.show` con el hueco recalculado al cerrarla
    HideOnLeave,  ///< el panel deja de estar a la vista: `editor.hide` (nunca `editor.close`)
    Follow,       ///< no se oculta: se recoloca en el hueco nuevo (`editor.show` con bounds)
    OwnerHandles, ///< la ventana es owned de la app: lo resuelve el sistema operativo
    AvoidEditor,  ///< WS-128: el aviso se dibuja fuera del hueco del editor acoplado
    Persists,     ///< una ventana flotante persiste; la capa puede quedar debajo (hallazgo)
    Unreachable,  ///< la capa no puede abrirse con el panel abierto
    NotApplicable ///< la capa no toca el hueco
};

enum class LayerStatus : std::uint8_t
{
    Ok,      ///< hace lo esperado y tiene prueba
    Finding, ///< hallazgo abierto: la capa puede quedar debajo del editor; la fila lo explica
    Engine   ///< defecto del motor ya registrado en otra tarea (WS-126)
};

struct EditorLayerRow
{
    std::string id;   ///< estable; aparece en la matriz de la documentación y en la lista de la v1
    std::string name; ///< «Ajustes»
    LayerResponse response = LayerResponse::HideRestore;
    LayerStatus status = LayerStatus::Ok;
    std::string test; ///< etiqueta Catch2 (widget) o nombre del caso real que la cubre
    std::string note; ///< una frase: el estado actual
};

[[nodiscard]] const std::vector<EditorLayerRow>& editorLayerRows();
[[nodiscard]] const EditorLayerRow* findEditorLayer(const std::string& id);
[[nodiscard]] std::string layerResponseText(LayerResponse response);
[[nodiscard]] std::string layerStatusText(LayerStatus status);
} // namespace backlinedsp::ui
