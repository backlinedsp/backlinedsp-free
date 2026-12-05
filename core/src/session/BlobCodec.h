#pragma once

// Utilidades internas de la sesión (WS-015): sha256 y base64 de los blobs de estado (ADR-0004 §5).
// No es API pública: vive en core/src.

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::session_detail
{
/// SHA-256 en hexadecimal minúsculo (64 caracteres).
std::string sha256Hex(std::span<const std::byte> data);

/// Base64 estándar con relleno "=".
std::string base64Encode(std::span<const std::byte> data);

/// Inverso de base64Encode; nullopt si el texto no es base64 válido.
std::optional<std::vector<std::byte>> base64Decode(std::string_view text);
} // namespace backlinedsp::session_detail
