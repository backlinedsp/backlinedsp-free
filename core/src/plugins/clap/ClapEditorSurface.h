#pragma once

// GUI de CLAP (WS-014 b) sobre la extensión clap.gui: negociación de la API de ventana y superficie de editor para el
// host común (JucePluginEditorHost). Sin cabeceras de clap ni de JUCE aquí. No es API pública.
//
// Incrustada (lo normal): create(api, false) -> set_scale (sólo win32, píxeles físicos) -> can_resize ->
// get_resize_hints -> get_size -> la ventana del motor se añade oculta al escritorio -> set_parent con una ventana
// hija propia bajo la barra de host (HWNDComponent en Windows, el patrón del host VST3 de JUCE; NSViewComponent en
// macOS, sin probar) -> show/hide al mostrar u ocultar -> destroy al cerrar, antes de destruir la ventana.
// Flotante (sólo si el plugin no admite incrustada): create(api, true) -> set_transient con la ventana del motor (que
// lleva sólo la barra) -> suggest_title -> show/hide -> destroy.
// Peticiones del plugin (clap_host_gui): request_resize en main se acepta si el editor más la barra cabe en el área
// útil de la pantalla de la ventana; desde otro hilo se reconoce y main la aplica o la deshace con set_size.
// request_show, request_hide y closed se atienden en un mensaje posterior de main. Linux (X11, timer-support,
// posix-fd-support): fuera de alcance, sin editor.

#include "plugins/HostedPluginInstance.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

struct clap_plugin;
struct clap_plugin_gui;

namespace backlinedsp::plugins_detail
{
class ClapPluginInstance;

/// API de ventana nativa de este SO para clap.gui (CLAP_WINDOW_API_WIN32 o CLAP_WINDOW_API_COCOA); nullptr donde el
/// host no ofrece editor CLAP (Linux/X11). @thread any @owner puntero a una constante estática @blocking rt
const char* clapPlatformWindowApi() noexcept;

/// Cómo se creará la GUI de un plugin. @thread main @owner valor @blocking no
struct ClapGuiChoice
{
    bool supported = false;    ///< el plugin admite la API nativa, incrustada o flotante
    const char* api = nullptr; ///< clapPlatformWindowApi() si supported
    bool floating = false;     ///< true sólo si el plugin no admite incrustada
    std::string preferredApi;  ///< get_preferred_api ("" si no la da); sólo diagnóstico
    bool preferredFloating = false;
};

/// Elige cómo crear la GUI: incrustada con la API nativa si el plugin la admite y, si no, flotante. No crea nada.
/// @thread main @owner devuelve una copia @blocking sí (llama al plugin)
ClapGuiChoice negotiateClapGui(const clap_plugin* plugin, const clap_plugin_gui* gui);

/// Píxeles de la API de ventana -> píxeles lógicos de JUCE: win32 usa píxeles físicos (lógico = físico / escala),
/// cocoa ya usa lógicos. Nunca menos de 1. @thread any @owner valor @blocking rt
int clapToLogical(std::uint32_t pixels, double scale, bool physicalPixels) noexcept;

/// Inversa de clapToLogical(). @thread any @owner valor @blocking rt
std::uint32_t clapFromLogical(int pixels, double scale, bool physicalPixels) noexcept;

/// WS-115: mide la GUI en frío, sin ventana: create (incrustada) -> set_scale(1) -> get_size, can_resize y adjust_size
/// -> prueba de set_scale(0,5) -> destroy. nullopt con `stats.error` si ya hay una GUI abierta, es flotante o falla.
/// @thread main @owner valor @blocking sí (llama al plugin)
std::optional<EditorSize> measureClapEditor(ClapPluginInstance& instance, EditorMeasureStats& stats);

/// Superficie de editor con la GUI de `instance`. nullptr y `error` si el plugin no tiene GUI con la API nativa o falla
/// alguno de create/get_size/set_parent. @thread main @owner el llamante recibe la superficie; `instance` y `client`
/// deben vivir más que ella @blocking sí (llama al plugin)
std::unique_ptr<EditorSurface> createClapEditorSurface(ClapPluginInstance& instance,
                                                       const EditorSurfaceOptions& options, EditorSurfaceClient& client,
                                                       std::string& error);
} // namespace backlinedsp::plugins_detail
