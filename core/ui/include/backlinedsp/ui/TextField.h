#pragma once

// WS-179 (b), F2: PÁNICO funciona siempre, también con un campo de texto con el foco.
//
// El problema: JUCE entrega una tecla (ComponentPeer::handleKeyPress) al componente con el foco y, si no la usa, a sus
// padres; los KeyListener del componente se consultan antes que su keyPressed. `juce::TextEditor::keyPressed` usa
// Ctrl+Espacio (el carácter es un espacio) y lo inserta, así que el atajo de PÁNICO nunca llegaba a la ventana.
//
// La solución es general y no campo a campo: todo campo de texto de BacklineDSP es un `TextField` (nunca un
// `juce::TextEditor` crudo; una prueba estructural lo vigila). `TextField::keyPressed` pregunta primero al ascendiente
// que implemente `PanicKeyTarget` (la ventana principal, AppShell) si la pulsación es el atajo de PÁNICO; si lo es, la
// atiende y el campo no escribe nada. Cualquier otra tecla (el Espacio sin modificador, las flechas, Ctrl+C...) sigue
// siendo del campo. Sin estado global: un campo fuera de una ventana con `PanicKeyTarget` se comporta como un
// TextEditor.
//
// Por qué no un KeyListener por campo: hay que acordarse de añadirlo en cada campo nuevo. Por qué no un hook global de
// teclado ni `RegisterHotKey`: están descartados por diseño (falsean el foco de otras aplicaciones). Por qué no el
// nivel del peer: JUCE no ofrece un gancho antes del foco sin reemplazar el peer nativo.

// El menú contextual del campo (cortar, copiar, pegar...) lo abre `juce::TextEditor::mouseDown` con `showMenuAsync` a
// secas, sin la guarda de PÁNICO: con él abierto Ctrl+Espacio ejecutaría el elemento resaltado. `TextField::mouseDown`
// lo intercepta y abre el mismo menú (mismos textos y estados: `addPopupMenuItems`/`performPopupMenuAction` de JUCE)
// con `showMenuPanicSafe`.

#include "backlinedsp/ui/PanicKeyTarget.h"
#include "backlinedsp/ui/PanicMenu.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace backlinedsp::ui
{
/// Único campo de texto permitido en la interfaz (sustituye a `juce::TextEditor`).
class TextField : public juce::TextEditor
{
public:
    using juce::TextEditor::TextEditor;

    /// Cómo se muestra el menú contextual (por defecto `showMenuPanicSafe`; las pruebas lo sustituyen para no abrir
    /// ninguna ventana).
    std::function<void(juce::PopupMenu, const juce::PopupMenu::Options&, std::function<void(int)>)> menuRunner;

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (isPopupMenuEnabled() && e.mods.isPopupMenu())
        {
            openContextMenu(e);
            return;
        }
        juce::TextEditor::mouseDown(e);
    }

    /// El menú contextual del campo, con la guarda de PÁNICO en lugar del `showMenuAsync` directo de JUCE.
    void openContextMenu(const juce::MouseEvent& e)
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel(&getLookAndFeel());
        addPopupMenuItems(menu, &e);
        const auto options = juce::PopupMenu::Options().withTargetComponent(this).withMousePosition();
        juce::Component::SafePointer<TextField> self(this);
        auto done = [self](int result)
        {
            if (self != nullptr && result != 0)
                self->performPopupMenuAction(result);
        };
        if (menuRunner)
            menuRunner(std::move(menu), options, std::move(done));
        else
            showMenuPanicSafe(std::move(menu), options, std::move(done));
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (auto* target = panicTarget())
            if (target->tryPanicShortcut(key))
                return true;
        return juce::TextEditor::keyPressed(key);
    }

    /// La ventana que atiende PÁNICO por encima de este campo, o nullptr si no cuelga de ninguna.
    [[nodiscard]] PanicKeyTarget* panicTarget() const
    {
        for (auto* p = getParentComponent(); p != nullptr; p = p->getParentComponent())
            if (auto* target = dynamic_cast<PanicKeyTarget*>(p))
                return target;
        return nullptr;
    }
};
} // namespace backlinedsp::ui
