#pragma once

// WS-324: una petición de salida del sistema (⌘Q o «Salir» del Dock en macOS, cierre de sesión o apagado en Windows)
// pasa por el mismo flujo de cierre que Archivo › Salir, para que el aviso de cambios sin guardar no se salte.
// Lógica común de todas las ediciones (core/ui no incluye código de ninguna edición): en los Main no queda nada que
// cablear. Hilo: main de la interfaz.

#include <functional>
#include <utility>

namespace backlinedsp::ui
{
/// Cableado de la salida de la aplicación. `quitNow` es la SALIDA FINAL (`JUCEApplication::quit()`).
///  - `AppRoot` recibe `finalQuit()` (la salida final, nunca `systemRequestedQuit()`): lo que el flujo de cierre decide
///    no vuelve a entrar por la petición del sistema, así que no hay bucle.
///  - `systemRequestedQuit()` llama a `requested(root)`: con interfaz pasa por `root->requestClose()` (sin cambios ni
///    SHOW cierra por su camino normal; si no, muestra el panel y la aplicación sigue abierta hasta resolverlo); sin
///    interfaz (`root` nulo: roles de motor, escáner, demos, o la interfaz ya destruida en el apagado) cierra directo.
class SystemQuit
{
public:
    explicit SystemQuit(std::function<void()> quitNow) : quitNow_(std::move(quitNow))
    {
    }

    /// Lo que se pasa a `AppRoot` como `requestQuit`.
    [[nodiscard]] std::function<void()> finalQuit() const
    {
        return quitNow_;
    }

    /// `root` es `AppRoot*` (o cualquier tipo con `requestClose()`); puede ser nulo.
    template <typename Root> void requested(Root* root) const
    {
        if (root != nullptr)
            root->requestClose();
        else if (quitNow_)
            quitNow_();
    }

private:
    std::function<void()> quitNow_;
};
} // namespace backlinedsp::ui
