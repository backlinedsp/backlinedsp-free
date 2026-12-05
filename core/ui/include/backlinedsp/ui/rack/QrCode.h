#pragma once

// Codificador de códigos QR mínimo (WS-037 b): modo byte, corrección de errores M (~15 %), versiones 1 a 10 (hasta 213
// bytes), máscara elegida por penalización. Lo usa el panel de emparejamiento de tablets para dibujar
// `http://<ip>:<puerto>/?token=<token>` sin añadir dependencias. Datos puros, sin JUCE. La prueba lo
// comprueba con un decodificador de referencia escrito aparte (core/ui/tests/QrCodeTests.cpp).

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Matriz de módulos de un QR. `dark(x, y)` es true para un módulo oscuro; la zona de silencio (4 módulos) la añade
/// quien dibuja.
struct QrMatrix
{
    int version = 0;                   ///< 1 a 10
    int size = 0;                      ///< lado en módulos: 17 + 4 * version
    int mask = 0;                      ///< patrón de máscara aplicado (0 a 7)
    std::vector<std::uint8_t> modules; ///< size * size, fila a fila; 1 = oscuro

    [[nodiscard]] bool dark(int x, int y) const noexcept
    {
        return x >= 0 && y >= 0 && x < size && y < size && modules[static_cast<std::size_t>(y * size + x)] != 0;
    }
};

/// Capacidad en bytes (modo byte, nivel M) de una versión 1 a 10; 0 fuera de rango.
[[nodiscard]] int qrByteCapacity(int version) noexcept;

/// Codifica `bytes` con la versión más pequeña que quepa (entre `minVersion` y 10). nullopt si no cabe en la versión 10
/// (213 bytes). Pura y determinista. @thread any @blocking no
[[nodiscard]] std::optional<QrMatrix> encodeQr(std::string_view bytes, int minVersion = 1);
} // namespace backlinedsp::ui
