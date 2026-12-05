#pragma once

// Identificadores estables de plugin por formato (ADR-0004 §4) y su correspondencia con las descripciones de JUCE
// (WS-012). Sin JUCE: son funciones puras que se prueban sin plugins. No es API pública.
//
// VST3: el `uid` es el class ID en la forma de FUID::toString del SDK: los cuatro enteros de 32 bits de getLong1..4 en
// hexadecimal (32 caracteres). Es la misma cadena en todas las plataformas aunque el TUID en memoria cambie de orden
// de bytes (COM_COMPATIBLE en Windows). JUCE no guarda el class ID: identifica la clase por nombre + un hash de 32 bits
// (`PluginDescription::uniqueId`, o `deprecatedUid` en descripciones antiguas), que aquí se calcula desde el uid.
// AU: el `uid` es "tipo:subtipo:fabricante" con los tres códigos de cuatro caracteres.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace backlinedsp::plugins_detail
{
/// Class ID de VST3 en forma canónica (getLong1..4 de FUID). @thread any @owner valor @blocking rt
using Vst3ClassId = std::array<std::uint32_t, 4>;

/// Lee un class ID de 32 dígitos hexadecimales (mayúsculas o minúsculas). nullopt si no tiene exactamente 32.
/// @thread any @owner valor @blocking rt
std::optional<Vst3ClassId> parseVst3ClassId(std::string_view text) noexcept;

/// Class ID -> "0F1E2D3C4B5A69788796A5B4C3D2E1F0" (mayúsculas, como FUID::toString).
/// @thread any @owner devuelve una copia @blocking no (asigna)
std::string formatVst3ClassId(const Vst3ClassId& id);

/// TUID tal como lo guarda el SDK en memoria en esta plataforma (orden COM en Windows).
/// @thread any @owner valor @blocking rt
std::array<std::uint8_t, 16> vst3TuidBytes(const Vst3ClassId& id) noexcept;

/// `juce::PluginDescription::uniqueId` de JUCE 8 para la clase (hash de getLong1..4).
/// @thread any @owner valor @blocking rt
std::int32_t juceVst3UniqueId(const Vst3ClassId& id) noexcept;

/// `juce::PluginDescription::deprecatedUid` de JUCE 8 para la clase (hash del TUID en memoria de esta plataforma).
/// @thread any @owner valor @blocking rt
std::int32_t juceVst3DeprecatedUid(const Vst3ClassId& id) noexcept;

/// Class ID de la cabecera de un .vstpreset ("VST3", versión, 32 caracteres ASCII del class ID, desplazamiento de la
/// lista de chunks). nullopt si no es una cabecera válida. @thread any @owner valor @blocking rt
std::optional<Vst3ClassId> vst3ClassIdFromPreset(std::span<const std::byte> preset) noexcept;

/// "AudioUnit:Effects/aufx,NoVa,TDRL" (identificador de JUCE) -> "aufx:NoVa:TDRL". nullopt si no tiene tres códigos de
/// cuatro caracteres. @thread any @owner devuelve una copia @blocking no (asigna)
std::optional<std::string> auUidFromJuceIdentifier(std::string_view fileOrIdentifier);

/// "aufx:NoVa:TDRL" -> "AudioUnit:aufx,NoVa,TDRL", que JUCE acepta en `fileOrIdentifier` para instanciar.
/// @thread any @owner devuelve una copia @blocking no (asigna)
std::optional<std::string> juceIdentifierFromAuUid(std::string_view uid);
} // namespace backlinedsp::plugins_detail
