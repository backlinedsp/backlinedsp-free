#pragma once

// WS-179 (b), F6/D4: PÁNICO con un menú emergente abierto.
//
// Con un `juce::PopupMenu` abierto (ventana modal de JUCE que no toma el foco del teclado), JUCE entrega las teclas al
// menú antes que a la ventana, y `PopupMenu::keyPressed` usa `isKeyCode(spaceKey)`, que ignora los modificadores:
// Ctrl+Espacio EJECUTARÍA el elemento resaltado del menú (p. ej. «Quitar plugin») en vez de activar el pánico. Con el
// toque, por el código de JUCE, se espera que no haya problema: un clic fuera del menú lo cierra y, como el menú sale
// del estado modal dentro del intento de entrada, JUCE entrega ese mismo clic al botón
// (`Component::internalMouseDown`), así que el primer toque en PÁNICO debería funcionar. Es sólo lectura del código de
// JUCE: PENDIENTE DE PROBAR en la app.
//
// Toda la UI abre sus menús con `showMenuPanicSafe` (nunca `PopupMenu::showMenuAsync` directo; una prueba estructural
// lo vigila). Un KeyListener en la ventana del menú ve el atajo antes que el menú: si es el de PÁNICO lo atiende,
// cierra el menú sin ejecutar nada y consume la tecla.
//
// WS-249 (b), ronda 3: la guarda se engancha en el NACIMIENTO de cada ventana de menú, no después. JUCE llama a
// `LookAndFeel::preparePopupMenuWindow` en el constructor de TODA ventana de menú (raíz, submenús, barra de menús,
// menús contextuales y ComboBox: `juce_PopupMenu.cpp:488`), así que `BacklineDSPLookAndFeel` y
// `PanicDefaultLookAndFeel` (el LookAndFeel por defecto mientras haya una ventana de la interfaz) la ponen en el mismo
// instante en que existe la ventana. No hay temporizador de sondeo ni hueco con la guarda sin poner.

#include "backlinedsp/ui/PanicKeyTarget.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace backlinedsp::ui
{
/// Como `menu.showMenuAsync(options, callback)`, con el atajo de PÁNICO atendido. La ventana que lo atiende es el
/// `PanicKeyTarget` ascendiente del componente destino del menú (`options.getTargetComponent()`); sin destino o sin
/// ventana con PÁNICO por encima, el menú es el de JUCE sin más.
void showMenuPanicSafe(juce::PopupMenu menu, const juce::PopupMenu::Options& options,
                       std::function<void(int)> callback = {});

/// El atajo de PÁNICO visto desde un menú abierto: busca el `PanicKeyTarget` por encima de `anchor`; si `key` es el
/// atajo lo atiende, cierra todos los menús (sin elegir nada) y devuelve true; si no, false y el menú sigue con su
/// tecla.
bool menuPanicKey(juce::Component* anchor, const juce::KeyPress& key);

/// LookAndFeel por defecto de JUCE (`LookAndFeel_V4`, sin cambios de aspecto) con la guarda de PÁNICO en cada ventana
/// de menú: cubre los menús que no llevan un LookAndFeel propio. Lo instala `PanicDefaultLookAndFeelHolder`.
class PanicDefaultLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    PanicDefaultLookAndFeel();
    ~PanicDefaultLookAndFeel() override;
    void preparePopupMenuWindow(juce::Component& newWindow) override;
};

/// Mantiene `PanicDefaultLookAndFeel` como LookAndFeel por defecto mientras viva algún titular (uno por ventana de la
/// interfaz; el último en irse lo quita).
class PanicDefaultLookAndFeelHolder
{
private:
    juce::SharedResourcePointer<PanicDefaultLookAndFeel> laf_;
};

namespace detail
{
/// Pone la guarda de PÁNICO a una ventana de menú recién nacida. La llaman `preparePopupMenuWindow` de los
/// LookAndFeel de la interfaz, en el constructor de la ventana. Idempotente. La guarda se borra con la ventana.
void guardNewMenuWindow(juce::Component& window);
/// Red de seguridad: engancha la guarda a las ventanas modales que no estaban en `modalBefore` y siguen sin ella (en
/// el repositorio ninguna: todas pasan por un LookAndFeel con la guarda). true si hay alguna ventana modal nueva.
bool installMenuGuard(juce::Component& anchor, std::vector<juce::Component*> modalBefore);
/// Guardas de ventana de menú vivas (una por ventana; se borran con ella). Para pruebas.
int liveMenuGuards() noexcept;
/// Cuántas guardas están registradas en `component` (0 o 1; se retiran al destruirse la ventana). Para pruebas.
int guardListenersOn(const juce::Component* component) noexcept;
/// A quién llamaría la guarda de `window` con el atajo de PÁNICO (nullptr si la ventana no tiene guarda). Para pruebas.
PanicKeyTarget* guardTargetFor(const juce::Component* window) noexcept;
} // namespace detail
} // namespace backlinedsp::ui
