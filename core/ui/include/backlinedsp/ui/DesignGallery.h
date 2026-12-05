#pragma once

#include "backlinedsp/ui/DesignComponent.h"

#include <memory>
#include <vector>

namespace backlinedsp::ui
{
enum class DesignPage
{
    Colors,
    Typography,
    Icons,
    Metrics,
    PluginCard,
    MiniPanel,
    MoreCard,
    Controls,
    Output,
    Strips, ///< WS-073: tiras con datos del motor simulado (tarjeta, mini-panel y «+N» sobre `RackState`)
    Themes  ///< WS-116 b: una fila de componentes por cada uno de los cinco temas, para compararlos
};

inline constexpr int kDesignPageCount = 11;

/// Galería v2 del sistema de diseño (WS-072): una página por familia de componentes con todos sus estados, en las 3
/// densidades, los 2 temas y las 3 escalas de texto (`setStyle`). Se muestra dentro de `--ui-gallery` y la usa la
/// herramienta de capturas sin ventana. Las páginas fluyen en filas y no hacen scroll por sí solas: `contentHeight()`
/// da el alto que necesitan con el ancho actual (la galería de `--ui-gallery` la mete en un Viewport).
/// @thread main
class DesignGallery : public DesignComponent
{
public:
    DesignGallery();
    ~DesignGallery() override;

    void setPage(DesignPage page);
    [[nodiscard]] DesignPage page() const noexcept
    {
        return page_;
    }
    [[nodiscard]] static const char* pageName(DesignPage page) noexcept;
    [[nodiscard]] static const char* pageSlug(DesignPage page) noexcept;

    /// Alto que ocupa el contenido de la página actual con el ancho actual.
    [[nodiscard]] int contentHeight() const noexcept
    {
        return contentHeight_;
    }

    /// Componentes interactivos y de contenido propio de la página (para la auditoría de solapes y objetivos táctiles).
    [[nodiscard]] std::vector<DesignComponent*> auditedComponents() const;

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;
    /// En la página «Temas» cada fila lleva su tema: la galería no se lo pisa con el suyo.
    [[nodiscard]] bool cascadesStyle() const override
    {
        return page_ != DesignPage::Themes;
    }

private:
    struct Item;
    struct Title
    {
        juce::Rectangle<int> bounds;
        juce::String text;
        bool note = false;
    };
    void rebuild();
    void layoutItems();

    DesignPage page_ = DesignPage::PluginCard;
    std::vector<std::unique_ptr<juce::Component>> owned_;
    std::vector<std::shared_ptr<void>> keepAlive_; ///< motores simulados de la página «Tiras con datos»
    std::vector<std::shared_ptr<Item>> items_;
    std::vector<Title> titles_;
    int contentHeight_ = 0;
};
} // namespace backlinedsp::ui
