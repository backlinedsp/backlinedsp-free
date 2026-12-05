#pragma once

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <juce_graphics/juce_graphics.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace backlinedsp::ui
{
/// Caché de las miniaturas ya decodificadas (WS-073). Guarda la imagen de cada plugin con la revisión y el ancho con
/// que llegó, de modo que repintar una tarjeta no decodifica nada; sólo se decodifica cuando llega otra imagen. El tope
/// es de memoria (píxeles ARGB ya decodificados): al pasarlo caen primero las menos usadas, nunca la que se está
/// pidiendo.
/// @thread main
class ThumbnailCache
{
public:
    static constexpr std::size_t kDefaultMaxBytes = 4U * 1024U * 1024U;

    explicit ThumbnailCache(std::size_t maxBytes = kDefaultMaxBytes) : maxBytes_(maxBytes)
    {
    }

    /// La imagen de `plugin` para este `payload` (el último que entregó la fuente). Decodifica si es nuevo; nula si no
    /// hay payload, el motor dijo que no hay imagen o no se pudo decodificar (JPEG roto, RGBA incompleto).
    [[nodiscard]] juce::Image imageFor(PluginId plugin, const std::shared_ptr<const ThumbnailPayload>& payload);
    /// La última imagen decodificada de ese plugin, sin tocar la fuente (nula si no hay).
    [[nodiscard]] juce::Image cached(PluginId plugin) const;
    void forget(PluginId plugin);
    void clear();

    [[nodiscard]] std::size_t bytes() const noexcept
    {
        return bytes_;
    }
    [[nodiscard]] std::size_t count() const noexcept
    {
        return entries_.size();
    }
    /// Cuántas decodificaciones se hicieron (para probar que repintar no decodifica).
    [[nodiscard]] int decodeCount() const noexcept
    {
        return decodes_;
    }
    void setMaxBytes(std::size_t maxBytes);

    /// JPEG o RGBA crudo del mock; nula si el contenido no se puede leer.
    [[nodiscard]] static juce::Image decode(const ThumbnailPayload& payload);

private:
    struct Entry
    {
        std::uint64_t revision = 0;
        int width = 0;
        int height = 0;
        bool none = false;
        juce::Image image;
        std::uint64_t used = 0;
        std::size_t cost = 0;
    };
    void trim(std::uint32_t keep);

    std::unordered_map<std::uint32_t, Entry> entries_;
    std::size_t maxBytes_;
    std::size_t bytes_ = 0;
    std::uint64_t tick_ = 0;
    int decodes_ = 0;
};
} // namespace backlinedsp::ui
