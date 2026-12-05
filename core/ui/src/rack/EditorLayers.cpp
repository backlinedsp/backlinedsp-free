#include "backlinedsp/ui/rack/EditorLayers.h"

namespace backlinedsp::ui
{
namespace
{
using R = LayerResponse;
using S = LayerStatus;

std::vector<EditorLayerRow> build()
{
    return {
        {"settings", "Ajustes", R::HideRestore, S::Ok, "ws124 layers: each covering layer hides",
         "Se oculta el editor al abrir y vuelve en el hueco nuevo al cerrar."},
        {"palette", "Paleta de comandos", R::HideRestore, S::Ok, "ws124 layers: each covering layer hides",
         "Igual que Ajustes."},
        {"pairing", "Emparejar una tablet (QR)", R::HideRestore, S::Ok, "ws124 layers: each covering layer hides",
         "Igual que Ajustes."},
        {"close-dialog", "Diálogo de cierre (guardar y salir)", R::HideRestore, S::Ok,
         "ws124 layers: each covering layer hides", "Igual que Ajustes; es el diálogo modal propio de la ventana."},
        {"layer-stack", "Dos capas a la vez", R::HideRestore, S::Ok, "ws124 layers: two layers at once",
         "El editor no vuelve hasta que se cierra la última."},
        {"appearance", "Cambio de densidad, tamaño de texto o tema", R::HideRestore, S::Ok,
         "ws124 layers: density, text size and theme",
         "Se cambia desde Ajustes: el editor vuelve en el hueco calculado con la apariencia nueva."},
        {"appearance-follow", "Cambio de apariencia sin capa abierta", R::Follow, S::Ok,
         "ws124 layers: a density change without a layer", "El editor se recoloca en el hueco nuevo."},
        {"mode-change", "Cambio de modo (franja o teclas 1 a 5)", R::HideOnLeave, S::Ok, "ws124 layers: changing mode",
         "editor.hide, nunca editor.close."},
        {"library-drawer", "Cajón de la biblioteca", R::HideOnLeave, S::Ok, "ws124 layers: the library drawer",
         "El panel se cierra con editor.hide y el cajón ocupa su sitio."},
        {"params-sheet", "Hoja «Parámetros» del panel", R::HideRestore, S::Ok, "ws124 layers: the Parameters sheet",
         "editor.hide al abrirla y editor.show al cerrarla; con Ajustes encima no vuelve antes."},
        {"slot-tabs", "Pestañas y slot anterior o siguiente", R::HideOnLeave, S::Ok, "ws124 layers: switching slot",
         "Se oculta el editor anterior (nunca close)."},
        {"channel-menu", "Menú del canal, «Copiar cadena a…», «Aplicar plantilla…»", R::Unreachable, S::Ok,
         "ws124 layers: with the panel open the strips", "Nacen en las tiras del Rack, que no están a la vista."},
        {"drop-panel", "Panel de soltar un plugin (mover, copiar, sustituir)", R::Unreachable, S::Ok,
         "ws124 layers: with the panel open the strips", "Nace al soltar sobre las tiras del Rack."},
        {"minimize", "Minimizar y restaurar la app", R::OwnerHandles, S::Ok, "ws124 layers: minimising the app",
         "Con ventana owned lo hace el SO (WS-123); sin dueña, editor.hide y editor.show en el hueco."},
        {"window-follow", "Pantalla completa, mover la ventana o pasar a otra pantalla", R::Follow, S::Ok,
         "ws124 layers: full screen and another display",
         "El editor se recoloca en el hueco nuevo sin ocultarse. La ventana real puede medir más que lo publicado: es "
         "el DPI "
         "al 150 %, no un defecto. El defecto de pintado de TDR Nova se corrigió en WS-126 con recorte."},
        {"engine-banner", "Franja de aviso del motor (reconectando)", R::Follow, S::Ok,
         "ws124 layers: the engine banner", "La franja empuja el Rack y el editor sigue al hueco; al irse, vuelve."},
        {"engine-panel", "Panel de motor perdido o arrancando", R::NotApplicable, S::Ok,
         "ws124 layers: the engine banner", "Sin motor no hay editor: la ventana del editor es del propio motor."},
        {"native-dialog", "Diálogo nativo del sistema (guardar el informe de diagnóstico)", R::NotApplicable, S::Ok,
         "ws124 layers: a native save dialog", "El sistema lo dibuja por encima de todo; la app no dibuja nada."},
        {"notices", "Línea de motivo de la franja de modos", R::AvoidEditor, S::Ok,
         "ws124 layers: the reason line and the alerts indicator stay out",
         "WS-253 (a): ya no hay avisos flotantes. La línea vive en la franja de modos y el indicador único «N cortes · "
         "M avisos» (N7 = Q) en la barra superior: los dos quedan siempre fuera del hueco del editor."},
        {"toast", "Lista de avisos (parte «Avisos» del panel que abre el indicador)", R::HideRestore, S::Ok,
         "ws124 layers: each covering layer hides",
         "WS-253 (a): sólo se abre al tocar el indicador. Es una capa: el editor se oculta con editor.hide al abrirla "
         "y "
         "vuelve con editor.show al cerrarla."},
        {"floating-palette", "Paleta o Ajustes sobre una ventana flotante", R::HideRestore, S::Ok,
         "ws124 layers: a layer over a floating window hides it",
         "Las flotantes cuya ventana solapa la capa se ocultan con editor.hide y vuelven al cerrarla; las que no "
         "solapan no cambian (WS-128)."},
    };
}
} // namespace

const std::vector<EditorLayerRow>& editorLayerRows()
{
    static const std::vector<EditorLayerRow> rows = build();
    return rows;
}

const EditorLayerRow* findEditorLayer(const std::string& id)
{
    for (const auto& r : editorLayerRows())
        if (r.id == id)
            return &r;
    return nullptr;
}

std::string layerResponseText(LayerResponse response)
{
    switch (response)
    {
    case LayerResponse::HideRestore:
        return "Oculta el editor y lo restaura";
    case LayerResponse::HideOnLeave:
        return "Oculta el editor al salir del panel";
    case LayerResponse::Follow:
        return "Recoloca el editor";
    case LayerResponse::OwnerHandles:
        return "Lo resuelve el sistema (ventana owned)";
    case LayerResponse::AvoidEditor:
        return "El aviso se aparta del hueco";
    case LayerResponse::Persists:
        return "La ventana flotante persiste";
    case LayerResponse::Unreachable:
        return "No se puede abrir con el panel";
    case LayerResponse::NotApplicable:
        return "No toca el hueco";
    }
    return {};
}

std::string layerStatusText(LayerStatus status)
{
    switch (status)
    {
    case LayerStatus::Ok:
        return "Correcto";
    case LayerStatus::Finding:
        return "Hallazgo abierto";
    case LayerStatus::Engine:
        return "Defecto del motor, WS-126";
    }
    return {};
}
} // namespace backlinedsp::ui
