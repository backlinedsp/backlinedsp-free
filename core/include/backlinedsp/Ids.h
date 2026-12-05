#pragma once

// Identificadores persistentes de BacklineDSP (ADR-0004 §3). Sin dependencias: lo incluyen todos los módulos.
// Convención de anotaciones (@thread, @owner, @blocking): ADR-0005.

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Id numérico tipado de una entidad de la sesión. 0 = sin asignar. Los ids no se reutilizan al borrar y se escriben
/// como prefijo + número: "ch3", "pl12", "sn1" (ADR-0004 §3).
/// @thread any (valor trivialmente copiable) @owner valor, sin propiedad @blocking rt
template <typename Tag> struct EntityId
{
    std::uint32_t value = 0;

    /// ¿Tiene número asignado? @thread any @owner sin transferencia @blocking rt
    [[nodiscard]] constexpr bool isValid() const noexcept
    {
        return value != 0;
    }

    friend constexpr auto operator<=>(const EntityId&, const EntityId&) noexcept = default;
};

/// Canal del rack ("ch1"). @thread any @owner valor @blocking rt
using ChannelId = EntityId<struct ChannelTag>;
/// Instancia de plugin; es también el nodo que la procesa ("pl1"; `nodeId` en el protocolo).
/// @thread any @owner valor @blocking rt
using PluginId = EntityId<struct PluginTag>;
/// Snapshot ("sn1"). @thread any @owner valor @blocking rt
using SnapshotId = EntityId<struct SnapshotTag>;

/// Id estable de un parámetro dentro de su plugin: el id nativo del formato (ParamID de VST3, clap_id de CLAP,
/// AudioUnitParameterID de AU). Los tres son de 32 bits y estables entre versiones del plugin por contrato del formato.
/// En sesión y protocolo se escribe en decimal ("1001"). 0 es un id válido. LV2 (post-v1) identifica por símbolo de
/// texto: necesitará una tabla símbolo -> ParamId guardada en la sesión.
/// @thread any @owner valor @blocking rt
struct ParamId
{
    std::uint32_t value = 0;

    friend constexpr auto operator<=>(const ParamId&, const ParamId&) noexcept = default;
};

/// Dirección global de un parámetro (instancia + id estable): base de snapshots, MIDI learn, OSC y remoto.
/// @thread any @owner valor @blocking rt
struct ParamAddress
{
    PluginId plugin;
    ParamId param;

    friend constexpr auto operator<=>(const ParamAddress&, const ParamAddress&) noexcept = default;
};

/// Texto persistente del id: "ch3", "pl12", "sn1", "1001". Implementa WS-015.
/// @thread any @owner devuelve una copia @blocking no (asigna)
std::string toString(ChannelId id);
std::string toString(PluginId id);
std::string toString(SnapshotId id);
std::string toString(ParamId id);

/// Inverso de toString(): nullopt si el prefijo no corresponde o el número no es válido (> 0 salvo ParamId).
/// Implementa WS-015. @thread any @owner valor @blocking no
std::optional<ChannelId> parseChannelId(std::string_view text) noexcept;
std::optional<PluginId> parsePluginId(std::string_view text) noexcept;
std::optional<SnapshotId> parseSnapshotId(std::string_view text) noexcept;
std::optional<ParamId> parseParamId(std::string_view text) noexcept;
} // namespace backlinedsp
