#pragma once

// WS-225 (a): bancos de seis faders en el Rack. Lógica pura, sin JUCE: qué bancos hay (numerados, uno por grupo,
// «Buses» y «Todos»), cuándo hace falta la barra, el punto de actividad de cada botón y la geometría de la barra y de
// la fila de seis tiras. La vista (RackView, BankBar) sólo pinta lo que sale de aquí. Diseño aprobado:
// maqueta WS-225 v2.

#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Tiras por banco, siempre (decisión del proyecto, 2026-11-17).
inline constexpr int kBankSize = 6;
/// Tiras por banco en Táctil cuando con seis el nombre del canal no tendría sitio (WS-225 a2).
inline constexpr int kBankSizeTouchNarrow = 5;
/// Ancho mínimo (px) del área del nombre en la cabecera de la tira para que el banco conserve seis tiras en Táctil.
inline constexpr int kBankMinTitleWidth = 80;
/// Hasta este número de canales nunca hay barra de bancos. Un banco de grupo lleva `size - 1` canales y, en la última
/// posición, la tira del propio grupo (cinco en un banco de seis, cuatro en uno de cinco).
inline constexpr int kBankBarMinChannels = 4;

enum class BankKind : std::uint8_t
{
    Numbered, ///< los canales de entrada en su orden: «1–6», «7–12»…
    Group,    ///< los canales que salen por un grupo (`outBus`) y, al final, la tira del grupo
    Buses,    ///< los buses de efecto y los grupos sin canales
    All       ///< «Todos»: la disposición de siempre, en varias filas
};

struct Bank
{
    std::string id;     ///< estable entre sesiones: `num:1`, `grp:<id del grupo>:<parte>`, `buses:<parte>`, `all`
    std::string label;  ///< texto del botón («1–6», «Batería», «Batería 2», «Buses», «Todos»)
    std::string spoken; ///< nombre para el lector de pantalla sin estado: «Banco 1 a 6», «Banco Batería»
    BankKind kind = BankKind::Numbered;
    /// Una entrada por posición, `kBankSize` en total salvo en «Todos» (vacío); `ChannelId{}` = posición libre.
    std::vector<ChannelId> slots;
    int groupSlot = -1; ///< posición de la tira del grupo (la última); -1 si no es un banco de grupo
    ChannelId group;    ///< sólo `Group`
    int part = 1;       ///< parte (desde 1) cuando un grupo o «Buses» se parte en varios
    int parts = 1;

    /// Canales con tira en el banco, en orden de posición (sin huecos).
    [[nodiscard]] std::vector<ChannelId> channels() const;
};

/// Los bancos del Rack, en el orden de la barra: numerados, grupos con canales, «Buses» (si hay) y «Todos» (siempre,
/// al final). Un canal puede estar en dos bancos (el numerado y el de su grupo): es la misma tira lógica.
[[nodiscard]] std::vector<Bank> computeBanks(const std::vector<ChannelView>& channels, int size = kBankSize);

/// ¿Hace falta la barra? Sólo con más de `kBankBarMinChannels` canales y si la disposición de hoy (`layoutRackGrid` sin
/// barra) no deja todos los canales en una fila con el ancho mínimo de hoy; si no, el Rack es idéntico al de antes.
[[nodiscard]] bool needsBankBar(const RackGrid& todayGrid) noexcept;

/// Ancho mínimo de una de las seis tiras para que valga la pena la barra. Por debajo (ventanas estrechas, p. ej. las
/// mínimas de WS-085) no hay barra y el Rack es el de hoy: seis tiras de menos de 150 px dejarían el fader y los
/// botones por debajo de lo usable.
inline constexpr int kBankMinStripWidth = 150;
/// ¿Caben seis tiras de `kBankMinStripWidth` con la barra en un Rack de `areaWidth` px de ancho?
[[nodiscard]] bool bankBarViable(const LayoutMetrics& m, int areaWidth, int outputs, int size = kBankSize) noexcept;

/// Ancho que le queda al nombre del canal en la cabecera de una tira de `stripWidth` px: entre `titleLeft` (borde del
/// nombre, tras el bloque del número) y «⋯» (el botón de acceso rápido ya no existe: el nombre es el botón), con 4 px
/// de separación y el relleno de la tira a la derecha. Es la misma cuenta que hace `ChannelColumn::layoutParts`.
[[nodiscard]] int bankTitleWidth(const LayoutMetrics& m, int stripWidth, int titleLeft) noexcept;
/// Tiras por banco según la densidad y el ancho del visor de tiras (`viewWidth`, ya sin la barra): en Normal, seis
/// siempre; en Táctil, seis si el área del nombre con seis tiras mide al menos `kBankMinTitleWidth`, y si no, cinco.
[[nodiscard]] int bankSizeFor(const LayoutMetrics& m, bool touch, int viewWidth, int outputs, int titleLeft) noexcept;

/// Banco con ese id, o nulo.
[[nodiscard]] const Bank* findBank(const std::vector<Bank>& banks, const std::string& id) noexcept;
/// El id del banco elegido: `wanted` si existe; si no (se quitó el grupo, preferencia antigua o vacía), el primero.
[[nodiscard]] std::string resolveBankId(const std::vector<Bank>& banks, const std::string& wanted);
/// Banco numerado, de grupo o «Buses» donde está el canal por primera vez (para saltar a él); vacío si no está.
[[nodiscard]] std::string bankIdOfChannel(const std::vector<Bank>& banks, ChannelId channel);

// ---- punto de actividad ------------------------------------------------------------------------------------------

enum class BankActivity : std::uint8_t
{
    Silent, ///< punto hueco
    Signal, ///< punto verde
    Clip    ///< punto rojo
};

/// Pico por debajo del cual se considera silencio (dB). Entre el ruido de fondo y -60 («-inf»).
inline constexpr float kBankSignalFromDb = -50.0f;

/// Actividad de un banco con el mayor pico de salida de sus canales.
[[nodiscard]] BankActivity activityOf(float peakDb) noexcept;
/// Mayor pico de salida de los canales del banco (`peaks` en el orden de `bank.channels()`); `kMinDb` si no hay.
[[nodiscard]] float maxPeakDb(const std::vector<float>& peaks) noexcept;

/// Retiene el rojo 2 s desde la última vez que algún canal del banco tocó 0 dBFS (como el indicador de clip del medidor
/// grande), para que una saturación breve se vea.
class BankActivityHold
{
public:
    static constexpr std::int64_t kClipHoldMs = 2000;
    /// Devuelve true si cambió lo que se ve.
    bool update(float peakDb, std::int64_t nowMs) noexcept;
    [[nodiscard]] BankActivity shown() const noexcept
    {
        return shown_;
    }
    void reset() noexcept
    {
        *this = BankActivityHold{};
    }

private:
    BankActivity shown_ = BankActivity::Silent;
    std::int64_t clipUntilMs_ = 0;
};

/// Algún canal del banco en mute o en solo (se enseña en los bancos que no están a la vista).
struct BankMarks
{
    bool mute = false;
    bool solo = false;
    [[nodiscard]] bool any() const noexcept
    {
        return mute || solo;
    }
};
[[nodiscard]] BankMarks marksOf(const Bank& bank, const std::vector<ChannelView>& channels);
/// Un solo símbolo: «S» si hay algún solo (es lo que más cambia lo que se oye), si no «M» si hay algún mute; vacío
/// si ninguno.
[[nodiscard]] std::string markGlyph(const BankMarks& marks);
/// Nombre accesible: «Banco 1 a 6, con señal», «Banco Batería, saturando, con solo, seleccionado».
[[nodiscard]] std::string bankAccessibleName(const Bank& bank, BankActivity activity, const BankMarks& marks,
                                             bool selected);

// ---- geometría ---------------------------------------------------------------------------------------------------

/// Ancho de la barra de bancos (px): el de la maqueta aprobada (88) en Normal, 96 en Táctil.
[[nodiscard]] int bankBarWidth(const LayoutMetrics& m) noexcept;
/// Lo que la barra quita del ancho del Rack: su margen izquierdo y la barra. El visor de tiras empieza ahí.
[[nodiscard]] int bankBlockWidth(const LayoutMetrics& m) noexcept;

/// Una fila de seis tiras iguales y la salida «Σ» fija a la derecha, dentro del visor (`width` = ancho del visor, ya
/// sin la barra). Sin desplazamiento horizontal ni filas.
struct BankGrid
{
    int stripWidth = 0;
    int rowHeight = 0;
    int clientHeight = 0; ///< `Hc` efectivo para `layoutStrip`: `rowHeight + windowChrome`
    int contentHeight = 0;
    int outputWidth = 0;
    std::vector<GridRect> strips; ///< `size` (seis, o cinco en Táctil estrecho)
    GridRect output;
};
[[nodiscard]] BankGrid layoutBankGrid(const LayoutMetrics& m, int width, int height, int outputs, int size = kBankSize);

/// Botones de la barra, de arriba abajo: cada uno con su rectángulo en el contenido desplazable, salvo «Todos», que va
/// fijo al pie. Los botones miden `ctl` de alto (objetivo táctil); si no caben, la lista se desplaza.
struct BankBarLayout
{
    std::vector<GridRect> buttons; ///< uno por banco (el de «Todos» en coordenadas de la barra, fijo al pie)
    GridRect listArea;             ///< zona desplazable (sin «Todos»)
    int listContentHeight = 0;
    bool scrolls = false;
};
[[nodiscard]] BankBarLayout layoutBankBar(const LayoutMetrics& m, int width, int height,
                                          const std::vector<Bank>& banks);
} // namespace backlinedsp::ui
