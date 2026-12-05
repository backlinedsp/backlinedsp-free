#pragma once

// Límites de cantidad por edición. El motor no sabe qué edición es: la app inyecta estos números al arrancar
// el rol motor (la app de cada edición) y el motor sólo los compara.

#include <limits>

namespace backlinedsp
{
/// Límites de una edición: {channels, pluginInstances, remoteClients}. Free usa kFreeEditionLimits; Pro los
/// lee de la licencia y, sin licencia, usa también kFreeEditionLimits. La UI local autenticada con el token de
/// `engine.json` no cuenta en remoteClients (ADR-0003 §c.6).
/// Canales por encima del límite: existen, se ven en gris, no procesan y se guardan intactos (resolveActiveSet()).
/// @thread any (valor inmutable tras el arranque) @owner composition root del motor, copiado por valor @blocking rt
struct EditionLimits
{
    /// Centinela de "sin límite". En JSON se serializa como null.
    static constexpr int kUnlimited = std::numeric_limits<int>::max();

    int channels = kUnlimited;
    int pluginInstances = kUnlimited;
    int remoteClients = kUnlimited;

    /// Sin límites (Pro con licencia válida). @thread any @owner valor @blocking rt
    [[nodiscard]] static constexpr EditionLimits unlimited() noexcept
    {
        return {};
    }

    friend constexpr bool operator==(const EditionLimits&, const EditionLimits&) noexcept = default;
};

/// Límites de Free y de Pro sin licencia: {sin tope, sin tope, 1} (decisión del proyecto 2026-11-13, WS-187). La Free
/// ya no limita canales ni instancias de plugin; sólo un cliente remoto. Vive en core/ porque las dos ediciones lo
/// necesitan y no pueden incluirse entre sí.
inline constexpr EditionLimits kFreeEditionLimits{EditionLimits::kUnlimited, EditionLimits::kUnlimited, 1};

/// Canales de los límites de referencia.
inline constexpr int kReferenceChannels = 4;

/// Límites pequeños de referencia {4, 5, 1}: los que tuvo la Free hasta la beta.9. Ninguna edición los inyecta ya; el
/// mecanismo de límites (canales en gris, «LÍM.», avisos) se ejercita con ellos en tests, demos y capturas.
inline constexpr EditionLimits kReferenceLimits{kReferenceChannels, 5, 1};

/// ¿Es `limit` el centinela de ilimitado? @thread any @owner valor @blocking rt
[[nodiscard]] constexpr bool isUnlimited(int limit) noexcept
{
    return limit == EditionLimits::kUnlimited;
}

/// ¿Cabe uno más si ya hay `inUse`? @thread any @owner valor @blocking rt
[[nodiscard]] constexpr bool canAddOne(int limit, int inUse) noexcept
{
    return isUnlimited(limit) || inUse < limit;
}

/// Uso frente a límite, para `state.full.limits` y el indicador "4/4 · 5/5 (Free)" (WS-039).
/// @thread any @owner valor @blocking rt
struct LimitUsage
{
    int used = 0;
    int max = EditionLimits::kUnlimited;
};

/// Uso de los tres recursos limitados. La calcula el motor en main. @thread any @owner valor @blocking rt
struct EditionUsage
{
    LimitUsage channels;
    LimitUsage pluginInstances;
    LimitUsage remoteClients;
};
} // namespace backlinedsp
