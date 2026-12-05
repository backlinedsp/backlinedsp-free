#pragma once

// Datos de la máquina que necesita el remoto web (WS-037): direcciones IPv4 para mostrar en la UI y carpeta del
// ejecutable (donde está `remote-ui/`). No es API pública: vive en core/src.

#include <filesystem>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Direcciones IPv4 de las interfaces activas, sin loopback ni link-local (169.254.x.x), ordenadas. Vacía si no hay
/// red.
/// @thread any @owner devuelve una copia @blocking sí (consulta al SO, ~ms)
std::vector<std::string> listLanAddresses();

/// Carpeta que contiene el ejecutable en marcha; vacía si el SO no la da. @thread any @owner valor @blocking no
std::filesystem::path executableDirectory();
} // namespace backlinedsp
