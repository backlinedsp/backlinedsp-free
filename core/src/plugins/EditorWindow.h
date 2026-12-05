#pragma once

// Ventana de editor del proceso motor, común a todos los formatos (WS-012; generalizada en WS-014 b): ventana de nivel
// superior con barra de título nativa, la barra de host (anterior, siguiente, bypass, cerrar) y, debajo, el cuerpo que
// aporta cada formato (EditorBody): el AudioProcessorEditor en JUCE, el contenedor nativo de la vista del plugin en
// CLAP. Se construye y se configura fuera del escritorio y se añade oculta (ver EditorWindow en el .cpp). WS-086 (b):
// con EditorSurfaceOptions::frame = None, sin marco nativo ni barra de host. Incluye JUCE: sólo la incluyen los .cpp de
// core/src/plugins. No es API pública.

#include "plugins/HostedPluginInstance.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdlib>
#include <functional>
#include <memory>
#include <string>

namespace backlinedsp::plugins_detail
{
/// Anchura mínima de la ventana (la barra necesita sitio para sus botones), en píxeles lógicos.
inline constexpr int kEditorMinWindowWidth = 320;

/// WS-115: grosor de las barras de desplazamiento del editor recortado, en píxeles lógicos.
inline constexpr int kEditorScrollBarThickness = 8;

/// WS-126: tras cada ajuste automático y cada vez que se muestra, la ventana vigila durante kEditorFitWatchMs que el
/// editor no se salga del área: la ventana según el SO dentro de los bounds y, con escala de contenido aplicada,
/// ninguna ventana nativa del plugin mayor que el cuerpo. Mira cada kEditorFitWatchPollMs durante los primeros
/// kEditorFitWatchFastMs (cuando los plugins suelen deshacer el ajuste) y después cada kEditorFitWatchSlowPollMs. Dos
/// lecturas seguidas fuera cuentan como «el plugin deshizo el ajuste»: con escala, se rechaza (el host recrea sin ella
/// y recorta); sin escala, se vuelve a recortar dentro del área. Como mucho kEditorFitWatchMaxCorrections por ajuste.
inline constexpr int kEditorFitWatchMs = 2000;
inline constexpr int kEditorFitWatchPollMs = 25;
inline constexpr int kEditorFitWatchFastMs = 600;
inline constexpr int kEditorFitWatchSlowPollMs = 100;
inline constexpr int kEditorFitWatchMaxCorrections = 2;

/// WS-115: ¿la escala de contenido cambió de verdad el tamaño? Más de un 2 % en algún eje (un plugin que la ignora
/// puede moverse unos píxeles al incrustarse). @thread any @owner valor @blocking rt
inline bool scaleChangedSize(int beforeWidth, int beforeHeight, int afterWidth, int afterHeight) noexcept
{
    return std::abs(afterWidth - beforeWidth) * 50 > beforeWidth ||
           std::abs(afterHeight - beforeHeight) * 50 > beforeHeight;
}

/// Cuerpo de la ventana bajo la barra. Su tamaño es el del editor del plugin: cuando cambia, la ventana se ajusta.
/// @thread main @owner la ventana (a través de su contenido) @blocking ver métodos
class EditorBody : public juce::Component
{
public:
    /// La ventana ya está en el escritorio, oculta: incrustar la vista del plugin. false y `error` si falla (la
    /// superficie se destruye). @thread main @blocking sí (llama al plugin)
    virtual bool attach(juce::Component& window, std::string& error) = 0;

    /// La ventana acaba de mostrarse. @thread main @blocking sí (el plugin repinta)
    virtual void shown()
    {
    }

    /// La ventana se va a ocultar. @thread main @blocking no
    virtual void hiding()
    {
    }

    /// Redimensionado pedido por el host, en píxeles lógicos. @thread main @blocking sí
    virtual EditorResizeResult resizeContent(int width, int height) = 0;

    /// @thread main @owner valor @blocking no
    virtual EditorSurfaceInfo info() const = 0;

    /// WS-115: escala de contenido del editor (1 = natural). true si el tamaño del editor cambió; false si el formato
    /// no la ofrece o el plugin la ignora (entonces no cambia nada y contentScale() sigue igual).
    /// @thread main @blocking sí (el plugin se redimensiona)
    virtual bool setContentScale(double scale)
    {
        (void)scale;
        return false;
    }

    /// WS-115: escala de contenido aplicada. @thread main @owner valor @blocking no
    virtual double contentScale() const
    {
        return 1.0;
    }

    /// WS-115: tamaño natural (a escala 1) y límites del editor. @thread main @owner valor @blocking no
    virtual EditorSizeReport editorSize() const = 0;

    /// WS-115: el plugin aceptó la escala de contenido y después volvió a su tamaño natural (la deshizo al incrustarse
    /// o al mostrarse). Su vista interna puede quedar a medias: el host recrea la ventana sin escala.
    /// @thread main @owner valor @blocking no
    virtual bool scaleReverted() const
    {
        return false;
    }

    /// Ventana nativa donde está la vista del plugin; nullptr si no aplica. @thread main @blocking no
    virtual void* pluginParentHandle() const
    {
        return nullptr;
    }

    /// Lo asigna la superficie: el plugin pidió mostrar, ocultar o cerrar. El cuerpo lo llama en un mensaje posterior
    /// de main, nunca dentro de una llamada del plugin. @thread main
    std::function<void(EditorSurfaceRequest)> onRequest;
};

/// Crea la ventana con `body` debajo de la barra, la coloca en (options.x, options.y), la añade oculta al escritorio y
/// llama a body->attach(). nullptr y `error` si attach falla.
/// @thread main @owner el llamante recibe la superficie; `client` debe vivir más que ella @blocking sí
/// WS-126: activa o desactiva la vigilancia del ajuste (kEditorFitWatchMs) en todas las ventanas que se creen o se
/// ajusten después. Sólo para tests y experimentos (ver lo que hace un plugin sin la vigilancia); activa por defecto.
/// @thread main @owner sin transferencia @blocking no
void setEditorFitWatchEnabled(bool enabled) noexcept;

/// WS-126: ¿está activa la vigilancia del ajuste? @thread any @owner valor @blocking no
bool editorFitWatchEnabled() noexcept;

std::unique_ptr<EditorSurface> createWindowedEditorSurface(std::unique_ptr<EditorBody> body,
                                                           const EditorSurfaceOptions& options,
                                                           EditorSurfaceClient& client, std::string& error);
} // namespace backlinedsp::plugins_detail
