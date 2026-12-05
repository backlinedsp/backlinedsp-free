#pragma once

// Barra de menús de la ventana (WS-249 b, revisión de diseño v2, M1): Archivo, Ver, Audio, Ayuda. El contenido y qué
// entradas se atenúan lo decide `buildMenus` (lógica pura); este modelo sólo lo traduce a `juce::PopupMenu` y devuelve
// la entrada elegida. En Windows la dibuja un `juce::MenuBarComponent` dentro de la ventana; en macOS el mismo modelo
// se pone como barra del sistema (`MenuBarModel::setMacMainMenu`). Nada depende de hover ni de clic derecho.

#include "backlinedsp/ui/rack/SessionLogic.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
class AppMenuModel final : public juce::MenuBarModel
{
public:
    /// Los menús de ahora (se pregunta cada vez que se abre uno: siempre al día).
    std::function<std::vector<MenuSpec>()> provider;
    /// La entrada elegida: orden y argumento (ruta de «Abrir reciente»).
    std::function<void(MenuCommand, const std::string& argument)> onCommand;
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex(int topLevelMenuIndex, const juce::String& menuName) override;
    void menuItemSelected(int menuItemID, int topLevelMenuIndex) override;

    /// WS-276: vuelve a preguntar por los menús y, si difieren de los últimos publicados, avisa con
    /// `menuItemsChanged()`. La barra del sistema de macOS es una foto de los menús que sólo se rehace con ese aviso;
    /// la shell lo llama en cada refresco. No publica si nada cambió (la barra de dentro de la ventana de Windows no se
    /// entera).
    void publishIfChanged();

    /// WS-276: con `true` (barra del sistema de macOS), cada entrada lleva su propia orden (`PopupMenu::Item::action`,
    /// con referencia débil al modelo) y ya no depende del identificador, que cambiaría si los menús se rehacen entre
    /// que se abre uno y se elige la entrada. Con `false` (Windows) no se pone acción.
    void setNative(bool native) noexcept
    {
        native_ = native;
    }

    /// Crea la acción de una entrada (orden + argumento); vacía = la entrada se elige por identificador.
    using ActionFactory = std::function<std::function<void()>(MenuCommand, const std::string& argument)>;

    /// El `PopupMenu` de una lista de entradas, anotando en `table` qué orden hay detrás de cada identificador (el
    /// identificador de la entrada es su posición + 1 en `table`). Pública para probar la traducción. Si `makeAction`
    /// no está vacía, cada entrada con orden lleva además la acción que ella devuelve.
    static juce::PopupMenu toPopup(const std::vector<MenuItem>& items,
                                   std::vector<std::pair<MenuCommand, std::string>>& table,
                                   const ActionFactory& makeAction = {});

private:
    /// Una tabla por menú de la barra (N4): la barra del sistema de macOS puede construir varios menús antes de que se
    /// elija una entrada, y cada elección llega con el índice de su menú. Una tabla compartida se pisaría entre ellos.
    std::array<std::vector<std::pair<MenuCommand, std::string>>, 4> tables_;
    std::vector<MenuSpec> published_; ///< los últimos menús publicados con `menuItemsChanged()` (WS-276)
    bool native_ = false;

    JUCE_DECLARE_WEAK_REFERENCEABLE(AppMenuModel)
};
} // namespace backlinedsp::ui
