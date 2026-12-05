#pragma once

// WS-225 (b): vista general de medidores («Todos», último botón de la barra de bancos). Lógica pura, sin JUCE: las
// fichas (una por canal: arriba las entradas en su orden; debajo, tras un salto, buses y grupos), la retención de picos
// por canal (la luz se queda encendida hasta «Borrar picos»), los textos (cabecera y nombre accesible), a qué banco
// salta una ficha y la geometría de la rejilla (cuántas caben por fila, desplazamiento vertical). Diseño aprobado:
// WS-225 v3 con las recomendadas A a D.

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
enum class TileKind : std::uint8_t
{
    Input,
    Bus,  ///< bus de efecto
    Group ///< grupo (borde distinto)
};

struct OverviewTile
{
    ChannelId id;
    int number = 0; ///< posición en la lista de canales, desde 1 (la misma que enseña la tira)
    std::string name;
    TileKind kind = TileKind::Input;
    bool breakBefore = false; ///< primera ficha tras las entradas: empieza fila nueva con un salto
};

/// Una ficha por canal: primero las entradas en su orden; después, buses y grupos en su orden. La primera ficha de la
/// segunda parte lleva `breakBefore`.
[[nodiscard]] std::vector<OverviewTile> computeOverviewTiles(const std::vector<ChannelView>& channels);

/// Pico a partir del cual la luz se enciende: 0 dBFS, en la entrada o en la salida del canal.
[[nodiscard]] bool tileSaturated(const ChannelMeters& meters) noexcept;

/// Canales que han saturado desde el último «Borrar picos» (por canal, mientras la app esté abierta; no va a la
/// sesión).
class PeakHolds
{
public:
    /// Anota la saturación de `id`. true si el canal no estaba retenido y ahora sí.
    bool update(ChannelId id, const ChannelMeters& meters);
    [[nodiscard]] bool held(ChannelId id) const;
    /// Cuántos de `channels` están retenidos (los canales que ya no existen no cuentan).
    [[nodiscard]] int count(const std::vector<ChannelView>& channels) const;
    /// «Borrar picos». true si había algo.
    bool clear();
    /// Olvida los canales que ya no existen.
    void prune(const std::vector<ChannelView>& channels);
    [[nodiscard]] bool empty() const noexcept
    {
        return held_.empty();
    }

private:
    std::set<std::uint32_t> held_;
};

/// «22 canales · 1 saturó», «22 canales · 3 saturaron», «22 canales · ninguno saturó», «1 canal · ninguno saturó».
[[nodiscard]] std::string overviewHeading(int channels, int saturated);
/// Nombre accesible de una ficha: «Canal 7, Guitarra L, saturó», «Bus 19, Reverb», «Grupo 21, Batería, en mute».
[[nodiscard]] std::string tileAccessibleName(const OverviewTile& tile, bool saturated, bool mute, bool solo);
/// Nombre accesible del botón «Todos» con la vista general: «Todos los canales, vista general, 2 saturaron».
[[nodiscard]] std::string overviewButtonName(int saturated, bool selected);
/// Marca de la ficha: «S» (solo, manda sobre el mute), «M» o vacío.
[[nodiscard]] std::string tileMark(bool mute, bool solo);

/// Banco al que salta el toque en una ficha: el numerado de un canal de entrada; el banco propio de un grupo con
/// canales; «Buses» para un bus de efecto o un grupo sin banco. Vacío si el canal no tiene banco.
[[nodiscard]] std::string bankIdForJump(const std::vector<Bank>& banks, ChannelId channel);

/// Tamaño MÍNIMO de la ficha: 46 x 118 px en Normal (la maqueta) y 58 x 140 px en Táctil (objetivo táctil de 56 px).
/// Las fichas crecen desde aquí hasta llenar el espacio (v6, opción A), nunca por debajo.
[[nodiscard]] int tileWidth(const LayoutMetrics& m) noexcept;
[[nodiscard]] int tileHeight(const LayoutMetrics& m) noexcept;
/// Ancho máximo de una ficha (px): con 2 o 3 canales no salen fichas gigantes.
inline constexpr int kTileMaxWidth = 120;
/// Proporción de la ficha: alto entre 2,5 y 3 veces el ancho (salvo el mínimo, que manda).
inline constexpr float kTileAspectMin = 2.5f;
inline constexpr float kTileAspectMax = 3.0f;
/// Ancho de ficha a partir del cual nombre y número miden 13 px o más.
inline constexpr int kTileFullTextWidth = 80;
/// Tamaños de texto de la ficha (px). Con el ancho mínimo son los de siempre (nombre 10/11, número 11/13, marca 11/12);
/// crecen en línea con el ancho, llegan a 13 px en `kTileFullTextWidth` y siguen subiendo (hasta 18 px).
struct TileText
{
    float name = 10.0f;
    float number = 11.0f;
    float mark = 11.0f;
};
[[nodiscard]] TileText tileTextSizes(const LayoutMetrics& m, int tileW) noexcept;
/// Separación entre fichas (px).
inline constexpr int kTileGap = 4;
/// Grosor reservado a la barra de desplazamiento vertical de la rejilla (px).
inline constexpr int kOverviewScrollBar = 10;

struct OverviewLayout
{
    int tileW = 0; ///< todas las fichas miden lo mismo
    int tileH = 0;
    int perRow = 1;     ///< fichas por fila (en la primera parte; la segunda parte empieza fila nueva)
    int rows = 0;       ///< filas en total (entradas y buses)
    int headerH = 0;    ///< alto de la cabecera («N canales…» y «Borrar picos»)
    int listWidth = 0;  ///< ancho de la zona de fichas (sin barra de desplazamiento si no hace falta)
    int listHeight = 0; ///< alto visible de la zona de fichas
    int contentHeight = 0;
    bool scrolls = false;
    std::vector<GridRect> tiles; ///< una por ficha, en coordenadas de la zona de fichas
};

/// Reparte las fichas en un área de `width` x `height` px (sin la salida «Σ», que queda fuera, a la derecha). Elige el
/// número de columnas y filas que hace las fichas lo más grandes posible (ancho de `tileWidth` a `kTileMaxWidth`, alto
/// de 2,5 a 3 veces el ancho, nunca por debajo del mínimo), todas iguales, sin desplazamiento; si ni con el tamaño
/// mínimo caben, el mínimo con desplazamiento vertical.
[[nodiscard]] OverviewLayout layoutOverview(const LayoutMetrics& m, int width, int height,
                                            const std::vector<OverviewTile>& tiles);
} // namespace backlinedsp::ui
