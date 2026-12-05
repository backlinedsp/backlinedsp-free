#pragma once

// WS-073: lógica pura (sin JUCE) de las miniaturas del rack: cuándo pedir la imagen de un plugin, qué ancho pedir y la
// decodificación del base64 de `plugin.thumbnail`. La decodificación de la imagen (JPEG o RGBA del mock) es de la capa
// JUCE (ThumbnailCache.h).

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// Ancho (px físicos) que se pide al motor para una miniatura que se pinta con `thumbWidth` px lógicos: el doble para
/// pantallas densas, redondeado hacia arriba a múltiplos de 64 y entre 64 y 640 (la maestra del motor mide como mucho
/// 640). Estable: un cambio de densidad sólo vuelve a pedir si crece.
[[nodiscard]] int thumbnailRequestWidth(int thumbWidth) noexcept;

/// Base64 estándar (con o sin relleno `=`). nullopt si hay caracteres ajenos al alfabeto o la longitud es imposible.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> decodeBase64(std::string_view text);

/// Qué miniaturas ya se pidieron, para no repetir la petición en cada delta: se pide cuando cambia `revision` (la
/// imagen vieja se sigue enseñando mientras llega la nueva) o cuando hace falta más ancho que el de la última petición.
class ThumbnailRequests
{
public:
    /// true si hay que pedir `plugin`: hay miniatura publicada (`revision != 0`), `enabled` (preferencia «Miniaturas en
    /// el rack») y no se pidió ya esa revisión con `maxWidth` o más.
    [[nodiscard]] bool shouldRequest(PluginId plugin, const SlotThumbnail& published, int maxWidth,
                                     bool enabled) const noexcept;
    /// Anota que se envió la petición (sólo si la fuente devolvió Ok).
    void markRequested(PluginId plugin, std::uint64_t revision, int maxWidth);
    /// Olvida un plugin (se quitó de la cadena).
    void forget(PluginId plugin);
    /// Olvida todo (nueva conexión: el motor puede ser otro).
    void clear() noexcept
    {
        requested_.clear();
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return requested_.size();
    }

private:
    struct Entry
    {
        std::uint64_t revision = 0;
        int maxWidth = 0;
    };
    std::unordered_map<std::uint32_t, Entry> requested_;
};
} // namespace backlinedsp::ui
