#pragma once

// Supervisión de la interfaz de escritorio por el motor (WS-198, ADR-0003 §b enmendado). El motor `--engine` sobrevive
// a su interfaz; si el PROCESO de la interfaz muere sin despedirse, el motor la relanza (como mucho 3 veces seguidas) y
// publica `engine.uiLoss`. Esta cabecera define sólo las costuras: quién vigila procesos y quién lanza la interfaz. Las
// implementaciones del sistema son de la parte b; aquí se inyectan falsas en los tests. Sin JUCE ni APIs del sistema.

#include <cstdint>
#include <optional>
#include <vector>

namespace backlinedsp
{
/// Qué hace el motor cuando muere la interfaz. `--engine` = On; `--headless` = Off (nunca relanza). Log anota la
/// decisión en stderr y la cuenta, sin lanzar nada (pruebas y diagnóstico). @thread any @owner valor @blocking no
enum class UiRelaunchMode : std::uint8_t
{
    Off,
    On,
    Log
};

/// Tiempos de la política, en milisegundos. @thread any @owner constantes @blocking no
/// Espera tras la muerte: una despedida tardía o la llegada de otra interfaz cancelan el relanzamiento.
inline constexpr std::int64_t kUiRelaunchGraceMs = 1000;
/// Relanzamientos seguidos (sin una interfaz estable) antes de rendirse (`gaveUp`).
inline constexpr int kUiMaxRelaunches = 3;
/// Un relanzado que no conecta en este tiempo cuenta como fallido.
inline constexpr std::int64_t kUiConnectTimeoutMs = 20000;
/// Con una interfaz conectada tanto tiempo se reinicia la cuenta de relanzamientos.
inline constexpr std::int64_t kUiStableMs = 60000;
/// Cada cuánto consulta `pump()` al vigilante.
inline constexpr std::int64_t kUiPollIntervalMs = 250;

/// Un proceso vigilado que terminó. `exitCode` vacío = el sistema no lo da (macOS: el padre no es nuestro).
/// @thread main @owner valor @blocking no
struct ProcessExit
{
    std::int64_t pid = 0;
    std::optional<std::uint32_t> exitCode;
};

/// Vigilante de procesos del sistema. @thread main @owner el motor (lo crea la fábrica de EngineOptions) @blocking no
class ProcessWatch
{
public:
    virtual ~ProcessWatch() = default;

    /// Empieza a vigilar `pid`. false si ya no existe (o no se puede vigilar con garantías, p. ej. un pid reutilizado).
    /// @thread main @blocking no
    virtual bool watch(std::int64_t pid) = 0;

    /// Los procesos vigilados que terminaron desde la última llamada (cada uno una sola vez). @thread main
    /// @blocking no (no espera)
    virtual std::vector<ProcessExit> poll() = 0;
};

/// Lanza la interfaz de escritorio. @thread main @owner el motor @blocking no
class UiLauncher
{
public:
    virtual ~UiLauncher() = default;

    /// Crea el proceso de la interfaz (sin rol, desacoplado, sin tomar el primer plano) y devuelve su pid; nullopt si
    /// no se pudo crear. Sólo crea el proceso: no espera a nada. @thread main @blocking no
    virtual std::optional<std::int64_t> launch() = 0;
};
} // namespace backlinedsp
