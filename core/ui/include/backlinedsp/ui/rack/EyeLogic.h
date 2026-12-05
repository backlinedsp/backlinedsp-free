#pragma once

// WS-155: lógica pura del icono de ojo («abrir el editor de este plugin en una ventana flotante») del Rack y de la
// Cadena. Decide qué estado tiene el ojo de cada plugin, qué orden sale al tocarlo y cuándo cabe en una tarjeta. Sin
// JUCE: se prueba con Catch2. El estado «abierto» no se guarda aquí: sale de `FloatingSet` (la fuente de verdad que
// lleva `FloatingEditors`).

#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
enum class EyeStatus : std::uint8_t
{
    Hidden,      ///< no se enseña (sin plugin)
    Closed,      ///< normal: un toque abre el editor flotante
    Open,        ///< ámbar: la ventana flotante está abierta; un toque la cierra
    NoEditor,    ///< atenuado: el plugin no tiene editor propio
    Unavailable, ///< atenuado: el plugin falta, no ha cargado o está inactivo (no hay editor que abrir)
    PanicOver, ///< rojo (WS-179 b, ronda 4): la ventana está a la vista SOBRE PÁNICO, SHOW o los cues; un toque intenta
               ///< apartarla
    PanicHidden ///< rojo (WS-179 b): la ventana flotante se ocultó por tapar PÁNICO, SHOW o los cues; un toque la
                ///< recoloca
};

/// Lo que se sabe de un plugin para decidir su ojo.
struct EyeInput
{
    bool present = true;      ///< el plugin existe en el rack
    bool open = false;        ///< `FloatingSet` contiene el plugin
    bool panicOver = false;   ///< WS-179 (b): la ventana abierta solapa los controles de directo (hecho derivado)
    bool panicHidden = false; ///< WS-179 (b): `FloatingSet` la marca como oculta por tapar PÁNICO
    bool missing = false;     ///< sin binario en esta máquina
    bool unavailable = false; ///< fallido, cargando o inactivo por el límite de la edición
    bool editorKnown = false; ///< ya se sabe si tiene editor propio (el detalle del plugin llegó)
    bool hasEditor = true;    ///< sólo vale con `editorKnown`
};

/// Estado del ojo. Con la ventana abierta siempre es `Open` (hay que poder cerrarla aunque el plugin falle después).
[[nodiscard]] EyeStatus eyeStatusFor(const EyeInput& input) noexcept;

/// ¿Responde al toque? (`Closed`, `Open`, `PanicOver` y `PanicHidden`.)
[[nodiscard]] bool eyeEnabled(EyeStatus status) noexcept;

/// Orden que sale al tocar el ojo en ese estado.
enum class EyeOrder : std::uint8_t
{
    None,   ///< atenuado u oculto: no sale nada (el motivo se explica con la ayuda)
    Open,   ///< `FloatingEditors::open`
    Close,  ///< `FloatingEditors::close`
    Recover ///< WS-179 (b): recolocar la ventana oculta por tapar PÁNICO y mostrarla (`FloatingEditors::toggle`)
};
[[nodiscard]] EyeOrder eyeOrderFor(EyeStatus status) noexcept;

/// Ojo de un slot del rack.
struct EyeSlot
{
    PluginId plugin;
    EyeStatus status = EyeStatus::Hidden;
};

/// Un ojo por cada slot con plugin del canal, en el orden de la tira. `hasEditor` devuelve nullopt-equivalente con
/// `known=false` cuando aún no se sabe.
struct EditorKnowledge
{
    bool known = false;
    bool hasEditor = true;
    bool unavailable = false; ///< fallido, cargando o inactivo (lo saca la Cadena del slot del Rack; `cardStateOf`)
};
template <typename Lookup>
[[nodiscard]] std::vector<EyeSlot> eyeSlotsOf(std::span<const SlotView> slots, const FloatingSet* floating,
                                              Lookup&& lookup)
{
    std::vector<EyeSlot> out;
    out.reserve(slots.size());
    for (const auto& slot : slots)
    {
        EyeInput in;
        in.present = slot.id.isValid();
        in.open = floating != nullptr && floating->contains(slot.id);
        in.panicHidden = floating != nullptr && floating->panicHidden(slot.id);
        in.panicOver = floating != nullptr && floating->panicOver(slot.id);
        in.missing = slot.missing;
        const auto state = cardStateOf(slot, false);
        in.unavailable = state == CardState::Failed || state == CardState::Loading || state == CardState::Inactive;
        const EditorKnowledge k = lookup(slot);
        in.editorKnown = k.known;
        in.hasEditor = k.hasEditor;
        out.push_back({slot.id, eyeStatusFor(in)});
    }
    return out;
}

/// Id de la ayuda (HelpTexts.cpp) que explica el ojo en ese estado.
[[nodiscard]] const char* eyeHelpId(EyeStatus status) noexcept;

/// Texto accesible del ojo («Mostrar el editor de X en una ventana», «Cerrar la ventana de X», ...). UTF-8.
[[nodiscard]] std::string eyeAccessibleName(EyeStatus status, const std::string& pluginName);

/// Ancho mínimo de texto con el que una tarjeta acepta el ojo: 5/8 de `textMin` (el nombre se acorta con «…», la meta
/// sigue debajo). «⋯» exige el `textMin` entero.
[[nodiscard]] int eyeTextMin(int textMin) noexcept;
/// ¿Cabe el ojo en la tarjeta sin quitar sitio a lo prioritario? Prioridad: nombre, bypass, ojo, «⋯». `textRoom` es el
/// ancho que quedaría para el texto con el ojo puesto.
[[nodiscard]] bool eyeFitsCard(int textRoom, int textMin) noexcept;
} // namespace backlinedsp::ui
