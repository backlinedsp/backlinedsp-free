#pragma once

// Paleta de comandos (WS-059). Panel propio y no modal (mismo patrón que el panel de cierre de
// AppShell): un velo que intercepta el ratón, un campo de búsqueda incremental y una lista de comandos de filas de
// altura de control (44 px en Normal, 56 px en Táctil). Se abre con Ctrl/Cmd+K o con el botón "⌘" de la barra inferior.
// No ejecuta nada por sí misma: devuelve el comando elegido por `onChoose` y quien la monta lo traduce a una acción.

#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
class CommandPalette final : public WsComponent
{
public:
    static constexpr int maxVisibleRows = 8;

    CommandPalette();
    ~CommandPalette() override;

    /// Muestra la paleta con esta lista (búsqueda vacía, primera fila elegida) y lleva el foco al campo de búsqueda.
    void open(std::vector<PaletteCommand> commands);
    /// Oculta la paleta y avisa por `onClosed`. Idempotente.
    void close();
    [[nodiscard]] bool isOpen() const noexcept
    {
        return isVisible();
    }

    /// Cambia el texto de búsqueda y filtra de inmediato (sin esperar al mensaje asíncrono del campo de texto).
    void setQuery(const juce::String& text);
    [[nodiscard]] juce::String query() const;
    [[nodiscard]] const std::vector<PaletteCommand>& results() const noexcept
    {
        return results_;
    }
    /// Fila elegida; -1 si no hay resultados.
    [[nodiscard]] int selectedIndex() const noexcept
    {
        return selected_;
    }
    void select(int index);
    void moveSelection(int delta);
    /// Ejecuta la fila `index`: cierra y llama a `onChoose`. false si no existe.
    bool activate(int index);
    bool runSelected();

    /// Teclas de la paleta: flechas y Re Pág/Av Pág eligen, Intro ejecuta, Esc y Ctrl/Cmd+K cierran. true = consumida.
    bool handleKey(const juce::KeyPress& key);

    juce::TextEditor& searchBox() noexcept;
    /// Caja de la paleta y rectángulo de la fila `index` (coordenadas de la paleta, con el desplazamiento aplicado).
    [[nodiscard]] juce::Rectangle<int> box() const noexcept
    {
        return box_;
    }
    [[nodiscard]] juce::Rectangle<int> rowBounds(int index) const;
    /// WS-269: nombre accesible de la fila `index` de los resultados: el título y, en una entrada atenuada, su rótulo
    /// («Procesos del equipo, Pro · sin licencia»). Vacío si no existe.
    [[nodiscard]] juce::String rowAccessibleName(int index) const;
    [[nodiscard]] juce::Rectangle<int> listBounds() const;
    [[nodiscard]] int rowHeight() const noexcept;

    std::function<void(const PaletteCommand&)> onChoose;
    std::function<void()> onClosed;

    /// WS-160 (H2): rectángulo (en coordenadas de la ventana) por el que el velo deja pasar el ratón y el dedo y que no
    /// oscurece: el botón PÁNICO, que funciona siempre.
    void setPassHole(juce::Rectangle<int> hole)
    {
        if (hole == hole_)
            return;
        hole_ = hole;
        repaint();
    }
    bool hitTest(int x, int y) override
    {
        return !hole_.contains(x, y) && juce::Component::hitTest(x, y);
    }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    class Rows;
    class SearchEditor;

    void refilter();
    void ensureSelectionVisible();
    void layoutRows();

    BacklineDSPLookAndFeel laf_;
    std::unique_ptr<SearchEditor> editor_;
    juce::Viewport list_;
    std::unique_ptr<Rows> rows_;
    std::vector<PaletteCommand> all_, results_;
    int selected_ = -1;
    juce::Rectangle<int> box_, footer_, hole_;
};
} // namespace backlinedsp::ui
