#pragma once

// WS-144: desplegable genérico del sistema de diseño de la capa antigua: un botón «valor ▾» que abre un menú con una
// lista de opciones {id, texto, marcada, deshabilitada, color}. No depende de hover ni de clic derecho. El menú se
// construye aquí pero lo muestra `menuRunner` (inyectable: las pruebas y las capturas eligen sin abrir ninguna
// ventana); por defecto es un `PopupMenu` asíncrono anclado al botón. Todo en línea (sin archivo .cpp) para no tocar
// las listas de fuentes de CMake.

#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/WsButton.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
struct SelectOption
{
    int id = 0;                   ///< lo que devuelve el menú (> 0)
    std::string text;             ///< texto de la opción (ya con su detalle)
    bool ticked = false;          ///< la opción vigente
    bool disabled = false;        ///< visible pero no elegible
    bool separatorBefore = false; ///< línea separadora encima
    std::uint32_t colourArgb = 0; ///< marca de color a la izquierda (0 = ninguna)

    friend bool operator==(const SelectOption&, const SelectOption&) = default;
};

class SelectButton : public WsButton
{
public:
    SelectButton()
    {
        onClick = [this] { open(); };
    }

    void setOptions(std::vector<SelectOption> options)
    {
        options_ = std::move(options);
    }
    [[nodiscard]] const std::vector<SelectOption>& options() const noexcept
    {
        return options_;
    }

    /// Ancho que necesita el botón para un texto de valor (más flecha y márgenes).
    [[nodiscard]] int selectWidthFor(const juce::String& text) const
    {
        const auto m = metricsFor(density());
        const auto font = theme().uiFont(density(), false);
        return juce::GlyphArrangement::getStringWidthInt(font, text) + 3 * m.gap + arrowSize();
    }
    [[nodiscard]] int idealSelectWidth() const
    {
        return selectWidthFor(text());
    }

    /// Construye el menú y lo muestra (por `menuRunner` o con un `PopupMenu` asíncrono). No hace nada sin opciones.
    void open()
    {
        if (options_.empty())
            return;
        juce::PopupMenu menu;
        menu.setLookAndFeel(&getLookAndFeel());
        for (const auto& o : options_)
        {
            if (o.separatorBefore)
                menu.addSeparator();
            juce::PopupMenu::Item item(juce::String::fromUTF8(o.text.c_str()));
            item.setID(o.id).setEnabled(!o.disabled).setTicked(o.ticked);
            if (o.colourArgb != 0)
            {
                auto swatch = std::make_unique<juce::DrawableRectangle>();
                swatch->setRectangle(juce::Parallelogram<float>(juce::Rectangle<float>(0.0f, 0.0f, 12.0f, 12.0f)));
                swatch->setFill(juce::Colour(static_cast<juce::uint32>(o.colourArgb)));
                item.setImage(std::move(swatch));
            }
            menu.addItem(std::move(item));
        }
        juce::Component::SafePointer<SelectButton> self(this);
        auto done = [self](int id)
        {
            if (self != nullptr && id > 0)
                self->choose(id);
        };
        if (menuRunner)
        {
            menuRunner(std::move(menu), std::move(done));
            return;
        }
        showMenuPanicSafe(std::move(menu),
                          juce::PopupMenu::Options().withTargetComponent(this).withMinimumWidth(getWidth()),
                          std::move(done));
    }

    /// Lo que hace elegir la opción `id`. false si no existe o está deshabilitada.
    bool choose(int id)
    {
        for (const auto& o : options_)
            if (o.id == id)
            {
                if (o.disabled)
                    return false;
                if (onChoose)
                    onChoose(id);
                return true;
            }
        return false;
    }

    std::function<void(int)> onChoose;
    /// Quién muestra el menú; las pruebas inyectan uno que llama a `done` con el id elegido (0 = cancelado).
    std::function<void(juce::PopupMenu, std::function<void(int)>)> menuRunner;

    void paint(juce::Graphics& g) override
    {
        WsButton::paint(g);
        // Flecha hacia abajo («esto abre una lista») sin depender de un glifo de la fuente.
        const float size = static_cast<float>(arrowSize());
        const float cx = static_cast<float>(getWidth() - metricsFor(density()).gap) - size * 0.5f;
        const float cy = static_cast<float>(getHeight()) * 0.5f;
        juce::Path arrow;
        arrow.addTriangle(cx - size * 0.5f, cy - size * 0.3f, cx + size * 0.5f, cy - size * 0.3f, cx, cy + size * 0.4f);
        g.setColour(theme().textSecondary());
        g.fillPath(arrow);
    }

private:
    [[nodiscard]] int arrowSize() const
    {
        return metricsFor(density()).fontHeight / 2;
    }

    std::vector<SelectOption> options_;
};
} // namespace backlinedsp::ui
