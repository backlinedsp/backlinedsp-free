#pragma once

// WS-365: renombrado con reintento acotado para el guardado atómico. No es API pública.
//
// En Windows, `rename(.tmp -> destino)` puede fallar un instante con ERROR_ACCESS_DENIED (5) o ERROR_SHARING_VIOLATION
// (32) si otro proceso (antivirus, indexador) tiene abierto el destino recién escrito sin FILE_SHARE_DELETE (medido en
// WS-338: ocurre si el destino se escribió hace menos de ~20 ms; un segundo intento 50 ms después siempre funcionó).
// Este ayudante repite el renombrado SOLO ante esos dos errores. Cualquier otro error, y cualquier error en
// macOS/Linux, falla a la primera como antes. Agotados los reintentos devuelve el último error: quien llama lo trata
// como siempre.
//
// Peor caso de espera: 10 + 20 + 30 + 40 + 50 = 150 ms (más el tiempo de cada intento). Bloquea el hilo que llama, así
// que sólo se usa desde hilos de interfaz, de sesión/motor (principal) o de trabajo; nunca desde el hilo de audio.

#include <chrono>
#include <filesystem>
#include <functional>
#include <system_error>

namespace backlinedsp::session_detail
{
/// Esperas antes de cada reintento (5 reintentos, 6 intentos en total).
inline constexpr std::chrono::milliseconds kRenameRetryWaits[] = {
    std::chrono::milliseconds(10), std::chrono::milliseconds(20), std::chrono::milliseconds(30),
    std::chrono::milliseconds(40), std::chrono::milliseconds(50)};

/// Piezas sustituibles (para los tests). Un campo vacío usa el valor real.
struct RenameRetryHooks
{
    std::function<void(const std::filesystem::path&, const std::filesystem::path&, std::error_code&)> rename;
    std::function<void(std::chrono::milliseconds)> sleep;
    std::function<bool(const std::error_code&)> isTransient;
};

/// ¿Es un error pasajero que merece reintento? Windows: códigos 5 y 32 de la categoría del sistema. Resto de
/// plataformas: nunca.
bool isTransientRenameError(const std::error_code& ec);

/// `std::filesystem::rename(from, to, ec)` con reintento acotado ante errores pasajeros. `ec` queda con el último error
/// (vacío si funcionó).
void renameWithRetry(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec,
                     const RenameRetryHooks& hooks = {});
} // namespace backlinedsp::session_detail
