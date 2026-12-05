#pragma once

// WS-179 (b): la interfaz mínima que comparten los campos de texto (TextField) y los menús emergentes (PanicMenu) con
// la ventana que atiende el atajo de PÁNICO. Va aparte para que ninguno de los dos tenga que incluir al otro.

#include <juce_gui_basics/juce_gui_basics.h>

namespace backlinedsp::ui
{
/// Un componente que atiende el atajo de PÁNICO aunque la tecla llegue a un campo de texto o a un menú (lo implementa
/// AppShell).
class PanicKeyTarget
{
public:
    PanicKeyTarget();
    virtual ~PanicKeyTarget();
    PanicKeyTarget(const PanicKeyTarget&) = delete;
    PanicKeyTarget& operator=(const PanicKeyTarget&) = delete;

    /// WS-249 (b), ronda 3: el destino que atiende el pánico para una ventana de menú que no sabe quién la abrió
    /// (las de la barra de menús y las de los submenús, que JUCE crea por dentro): el último vivo que está a la vista
    /// o, si ninguno lo está (pruebas), el último vivo. nullptr si no hay ninguno. Sólo el hilo principal.
    [[nodiscard]] static PanicKeyTarget* primary() noexcept;

    /// true si `key` es el atajo de PÁNICO y se ha atendido (activar, armar o apagar, o avisar de que no hay enlace).
    virtual bool tryPanicShortcut(const juce::KeyPress& key) = 0;
};
} // namespace backlinedsp::ui
