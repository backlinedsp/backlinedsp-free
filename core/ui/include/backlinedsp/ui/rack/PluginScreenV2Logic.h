#pragma once

// WS-079: lógica pura (sin JUCE) de la pantalla de plugin v2: rejilla de la sección Clave, búsqueda de parámetros,
// grupos plegables, A/B del estado del plugin y "Escuchar sin plugin" (bypass mientras se mantiene pulsado).

#include "backlinedsp/Ids.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
// ---- Rejilla de la sección Clave ---------------------------------------------------------------------------------
inline constexpr int kKeyColumnsMin = 2;
inline constexpr int kKeyColumnsMax = 4;

/// Ancho mínimo de una tarjeta de Clave: 5 · ctl (220 px en Normal, 280 en Táctil).
[[nodiscard]] constexpr int keyCardMinWidth(const LayoutMetrics& m) noexcept
{
    return 5 * m.ctl;
}

struct KeyGrid
{
    int columns = 1;
    int cardWidth = 0;
    int rows = 0;
};

/// Rejilla adaptativa: entre 2 y 4 columnas según el ancho (tantas como quepan con `keyCardMinWidth`), nunca más
/// columnas que tarjetas (con 1 sola tarjeta, 1 columna). Reparte el ancho sobrante entre las tarjetas.
[[nodiscard]] KeyGrid keyGrid(int width, int cardCount, const LayoutMetrics& m) noexcept;

// ---- Búsqueda ---------------------------------------------------------------------------------------------------
/// Texto de búsqueda normalizado: minúsculas, sin tildes y sin espacios en los extremos.
[[nodiscard]] std::string normalizeSearch(std::string_view utf8);
/// El nombre del parámetro (ya sin grupo) contiene la búsqueda normalizada. Búsqueda vacía = coincide todo.
[[nodiscard]] bool paramMatches(const ParamRow& row, std::string_view normalizedQuery);

// ---- Grupos plegables ---------------------------------------------------------------------------------------------
/// Qué grupos están abiertos. Lo que no se ha tocado usa el valor por defecto que pide quien pinta.
class GroupOpenState
{
public:
    [[nodiscard]] bool isOpen(const std::string& group, bool defaultOpen) const;
    void set(const std::string& group, bool open);
    /// Devuelve el nuevo estado.
    bool toggle(const std::string& group, bool defaultOpen);
    /// "Abrir todo" / "Cerrar todo" de estos grupos.
    void setAll(const std::vector<std::string>& groups, bool open);
    void clear();

private:
    std::map<std::string, bool> explicit_;
};

// ---- A/B ----------------------------------------------------------------------------------------------------------
enum class AbSlot : std::uint8_t
{
    A,
    B
};

struct ParamChange
{
    ParamId id;
    float value = 0.0f;
    friend bool operator==(const ParamChange&, const ParamChange&) = default;
};

/// Un parámetro entra en A/B si es automatizable y no es de sólo lectura (medidores de salida y similares no).
[[nodiscard]] bool abParticipates(const ParamView& param) noexcept;

/// Dos juegos de valores normalizados del plugin. El activo es el "vivo" (lo que suena); el otro se guarda aquí. No se
/// persiste en la sesión: es una herramienta de ajuste.
class AbState
{
public:
    static constexpr float kEpsilon = 1.0e-4f;

    [[nodiscard]] AbSlot active() const noexcept
    {
        return active_;
    }
    /// B existe (se pasó a B alguna vez o se copió A→B).
    [[nodiscard]] bool hasB() const noexcept
    {
        return hasB_;
    }
    /// Pasa a `target`. Guarda el estado vivo en el juego activo y devuelve lo que hay que enviar para que suene el
    /// otro. La primera vez que se pasa a B, B = copia del vivo (no hay nada que enviar).
    [[nodiscard]] std::vector<ParamChange> switchTo(AbSlot target, const std::vector<ParamView>& live);
    /// "Copiar A→B": B pasa a ser igual que A. Con A activo no hay nada que enviar; con B activo, el vivo pasa a ser A.
    [[nodiscard]] std::vector<ParamChange> copyAToB(const std::vector<ParamView>& live);
    /// Cuántos parámetros difieren entre A y B (el activo se lee de `live`). 0 si B no existe.
    [[nodiscard]] int differences(const std::vector<ParamView>& live) const;
    /// Los que difieren entre el juego guardado en `slot` y el vivo (sólo participantes).
    [[nodiscard]] std::vector<ParamChange> diffAgainst(AbSlot slot, const std::vector<ParamView>& live) const;
    void reset();

private:
    using Values = std::map<std::uint32_t, float>;
    [[nodiscard]] static Values capture(const std::vector<ParamView>& live);
    [[nodiscard]] static std::vector<ParamChange> diff(const Values& target, const std::vector<ParamView>& live);
    Values& slot(AbSlot s) noexcept
    {
        return s == AbSlot::A ? a_ : b_;
    }
    const Values& slot(AbSlot s) const noexcept
    {
        return s == AbSlot::A ? a_ : b_;
    }

    AbSlot active_ = AbSlot::A;
    bool hasB_ = false;
    Values a_, b_;
};

/// Texto de la diferencia entre A y B para el chip: «Iguales», «1 difiere», «5 difieren». UTF-8.
[[nodiscard]] std::string abDifferenceText(int differences);

// ---- Escuchar sin plugin ------------------------------------------------------------------------------------------
/// Máquina de estados de "Escuchar sin plugin": mientras se mantiene pulsado el plugin está en bypass; al soltar se
/// quita. Si el plugin ya estaba en bypass no hay nada que escuchar (no hace nada). El estado de bypass guardado no
/// cambia: al soltar vuelve a donde estaba.
class HoldBypass
{
public:
    enum class Action : std::uint8_t
    {
        None,
        Engage, ///< poner el bypass
        Release ///< quitar el bypass
    };

    /// Se pulsa. `currentlyBypassed` = estado actual del plugin.
    [[nodiscard]] Action press(bool currentlyBypassed) noexcept;
    /// El motor aceptó (o rechazó) el bypass pedido por `press`.
    void confirm(bool accepted) noexcept;
    /// Se suelta (o se pierde el contacto).
    [[nodiscard]] Action release() noexcept;
    [[nodiscard]] bool held() const noexcept
    {
        return held_;
    }
    /// El bypass lo puso esta función (y hay que quitarlo).
    [[nodiscard]] bool engaged() const noexcept
    {
        return engaged_;
    }

private:
    bool held_ = false;
    bool engaged_ = false;
    bool pendingEngage_ = false;
};
} // namespace backlinedsp::ui
