#pragma once
// WS-106: espera con condición y plazo para los tests que hablan con el motor en proceso.
//
// Sustituye a los `sleep` de tiempo fijo y a los bucles copiados en cada Rig: sondea cada pocos milisegundos, sale en
// cuanto la condición se cumple (la suite no se alarga en condiciones normales) y, si se agota el plazo, devuelve un
// mensaje que dice qué se esperaba y cuánto se esperó. El plazo por defecto es generoso (10 s) porque bajo carga
// (otra compilación, varios tests a la vez) un viaje por el WebSocket puede tardar segundos.
//
// Regla de uso: esperar siempre a lo MISMO que se va a comprobar después. Si el test lee el estado del motor
// (`engine.state()`) y luego la proyección de la fuente (`source.chainState()`), hay que esperar a la proyección:
// la fuente va por detrás del motor un viaje de red (hallazgo WS-106, `ws044b real` de la clave por routing).

#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <utility>

namespace backlinedsp::testing
{
using namespace std::chrono_literals;

/// Plazo por defecto de las esperas con el motor real en proceso.
inline constexpr std::chrono::milliseconds kDefaultWaitTimeout = 10000ms;

struct WaitResult
{
    bool ok = false;
    std::chrono::milliseconds elapsed{0};
    std::string message; ///< vacío si `ok`; si no, «plazo agotado: <what> (esperado N ms)»

    explicit operator bool() const
    {
        return ok;
    }
};

/// Llama a `pump()` (update de la fuente, bucle de mensajes…) y comprueba `done()` hasta que se cumple o vence el
/// plazo. `pump` se ejecuta antes de cada comprobación y también una última vez al vencer el plazo.
template <typename Pred, typename Pump>
WaitResult waitUntil(Pred done, Pump pump, std::chrono::milliseconds timeout = kDefaultWaitTimeout,
                     const std::string& what = "condicion", std::chrono::milliseconds step = 2ms)
{
    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + timeout;
    const auto elapsed = [&]
    { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start); };
    for (;;)
    {
        pump();
        if (done())
            return {true, elapsed(), {}};
        if (std::chrono::steady_clock::now() >= deadline)
            break;
        std::this_thread::sleep_for(step);
    }
    return {false, elapsed(), "plazo agotado: " + what + " (esperado " + std::to_string(timeout.count()) + " ms)"};
}
} // namespace backlinedsp::testing
