#pragma once

// WS-198 (a): política de supervisión de la interfaz de escritorio. Lógica pura: sin reloj, sin procesos, sin hilos.
// El motor la alimenta con lo que ve (clientes que conectan y se van, procesos que mueren) y le pregunta cuándo
// relanzar. Todos los tiempos son milisegundos de un reloj monótono que pone quien llama. No es API pública.
//
// Reglas (enmienda de WS-198):
//  - Sólo la muerte del PROCESO de una interfaz cuenta. Una desconexión del socket (interfaz colgada, `network.set`)
//    no dispara nada; el proceso vigilado puede conocerse por `--ui-pid` o por `hello.pid`.
//  - Muerte sin `bye` en su última conexión y con código distinto de 0 (o desconocido) = pérdida. Tras 1 s de gracia
//    (una despedida tardía, o el orden inverso muerte/cierre del socket) se registra y, si procede, se relanza.
//  - Procede relanzar: modo On o Log, motor no cerrándose, ninguna otra interfaz de escritorio viva, y quedan intentos.
//  - Como mucho 3 relanzamientos seguidos. «Seguidos» = sin que una interfaz haya estado conectada 60 s: así un
//  relanzado
//    que cae una y otra vez, o que nunca conecta (20 s), agota la cuenta en vez de repetirse sin fin. Agotada
//    (`gaveUp`), no se relanza más hasta que una interfaz conecte y aguante 60 s.
//  - El motor no se apaga por nada de esto: este módulo ni siquiera sabe cómo.

#include "backlinedsp/engine/UiSupervision.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace backlinedsp
{
/// Por qué murió la interfaz, según el código de salida (Windows: ≥ 0xC0000000 o 3 = fallo; 1 = «Finalizar tarea»).
enum class UiLossCause : std::uint8_t
{
    Crash,
    Killed,
    Unknown
};

/// Texto de `engine.uiLoss.cause`: "crash", "killed" o "unknown". @thread any @owner literal @blocking no
const char* toString(UiLossCause cause) noexcept;

/// Causa que corresponde a un código de salida (vacío = desconocido). @thread any @owner valor @blocking no
UiLossCause classifyExit(const std::optional<std::uint32_t>& exitCode) noexcept;

/// Lo que publica `engine.uiLoss`. @thread main @owner valor @blocking no
struct UiLossInfo
{
    std::uint32_t id = 0;        ///< 1, 2, 3…: la interfaz que conecta muestra el aviso una vez por id
    std::int64_t atMs = 0;       ///< reloj del motor al morir el proceso
    std::int64_t wallTimeMs = 0; ///< milisegundos desde 1970 al morir (para mostrar la hora)
    UiLossCause cause = UiLossCause::Unknown;
    int relaunches = 0;  ///< relanzamientos de la serie actual, al día de hoy
    bool gaveUp = false; ///< se agotaron los relanzamientos
};

/// @thread main @owner el motor (EngineImpl) @blocking no
class UiSupervisor
{
public:
    explicit UiSupervisor(UiRelaunchMode mode = UiRelaunchMode::Off);

    /// Vigila el proceso `pid` (viene de `--ui-pid` o de un relanzamiento). Sin conexión todavía.
    void watchProcess(std::int64_t pid, std::int64_t now);

    /// Una interfaz de escritorio local completó el handshake. `pid` = 0 si no lo dice (no se vigilará su proceso,
    /// pero cuenta como interfaz viva).
    void onDesktopConnected(std::uint32_t clientId, std::int64_t pid, std::int64_t now);

    /// Se cerró la conexión de esa interfaz; `saidBye` = se despidió con `bye`.
    void onDesktopDisconnected(std::uint32_t clientId, bool saidBye, std::int64_t now);

    /// El vigilante informa de que un proceso vigilado terminó. `wallMs` = milisegundos desde 1970 (para el aviso).
    void onProcessExited(std::int64_t pid, std::optional<std::uint32_t> exitCode, std::int64_t now,
                         std::int64_t wallMs);

    /// El motor empieza a cerrarse: ya no se relanza nada ni se registran pérdidas.
    void onEngineStopping();

    /// Llamar cada ~250 ms (es también el reloj de la política). true UNA vez por decisión de relanzar: quien llama
    /// debe lanzar la interfaz (modo On) o anotarlo (modo Log) y avisar con onRelaunched().
    bool shouldRelaunch(std::int64_t now);

    /// Se intentó relanzar. `pid` = 0 si no se lanzó nada (modo Log o fallo al crear el proceso). En modo On se espera
    /// 20 s a que una interfaz conecte; si no lo hace, cuenta como fallido y se decide de nuevo.
    void onRelaunched(std::int64_t pid, std::int64_t now);

    /// Última pérdida registrada (nullopt = nunca se perdió la interfaz). @thread main @owner copia @blocking no
    [[nodiscard]] std::optional<UiLossInfo> lastLoss() const;

    /// Aumenta cada vez que `lastLoss()` cambia: el motor publica el estado sólo entonces.
    [[nodiscard]] std::uint64_t version() const noexcept
    {
        return version_;
    }

    /// Interfaces de escritorio vivas ahora (proceso no muerto). Para tests y diagnóstico.
    [[nodiscard]] std::size_t liveDesktopClients() const;

    /// ¿Se vigila `pid`? (tests)
    [[nodiscard]] bool isWatching(std::int64_t pid) const;

private:
    struct Proc
    {
        std::int64_t pid = 0;
        bool saidBye = false; ///< en la última conexión que tuvo
        bool exited = false;
        bool abandoned = false; ///< relanzado que no conectó a tiempo: su muerte posterior ya no cuenta
        bool lossPending = false;
        std::int64_t lossDueMs = 0;
        std::int64_t exitAtMs = 0;
        std::int64_t exitWallMs = 0;
        std::optional<std::uint32_t> exitCode;
    };
    struct Client
    {
        std::uint32_t id = 0;
        std::int64_t pid = 0;
    };

    Proc* find(std::int64_t pid);
    const Proc* find(std::int64_t pid) const;
    Proc& findOrAdd(std::int64_t pid);
    bool clientAlive(const Client& client) const;
    void bump();

    UiRelaunchMode mode_;
    bool stopping_ = false;
    std::vector<Proc> procs_;
    std::vector<Client> clients_;
    std::optional<UiLossInfo> loss_;
    std::uint32_t nextLossId_ = 1;
    bool relaunchWanted_ = false; ///< hay una decisión de relanzar pendiente de evaluar
    int relaunchCount_ = 0;       ///< relanzamientos de la serie actual
    bool gaveUp_ = false;
    std::int64_t awaitingUntilMs_ = 0; ///< >0: relanzado a la espera de que una interfaz conecte
    std::int64_t awaitingPid_ = 0;
    std::int64_t stableSinceMs_ = -1; ///< desde cuándo hay una interfaz viva sin interrupción; -1 = ninguna
    std::uint64_t version_ = 0;
};
} // namespace backlinedsp
