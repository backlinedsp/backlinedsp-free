#pragma once

// WS-065: hilo auxiliar de un test (el que hace de audio, de sonda o de cliente) que se para y se une al salir del
// ámbito, también cuando un REQUIRE, FAIL o SKIP lanza a mitad del test. Un std::thread unible en su destructor llama a
// std::terminate (con MSVC: abort() -> __fastfail, el proceso de tests termina con 0xC0000409 y se pierde el resto de
// la pasada) y, si no, su cuerpo seguiría usando variables del test ya destruidas. El cuerpo no lleva aserciones de
// Catch2 (lanzar fuera del hilo del test también termina el proceso): deja banderas o contadores y el test los
// comprueba después de join(). Portable (std::jthread aún es experimental en la libc++ de Xcode).
// Apoyo común de tests (core/tests/support): se incluye con ruta relativa desde cada carpeta de tests.

#include <functional>
#include <thread>
#include <utility>

namespace backlinedsp::test
{
/// @thread hilo del test (crear, join, destruir) @owner el test @blocking join() espera al cuerpo
class ScopedTestThread
{
public:
    /// Arranca `body`. `stop` (opcional) le pide terminar (bajar una bandera, abrir una compuerta) antes del join: el
    /// destructor lo llama, así que el cuerpo debe acabar en cuanto lo vea.
    explicit ScopedTestThread(std::function<void()> body, std::function<void()> stop = {})
        : stop_(std::move(stop)), thread_(std::move(body))
    {
    }

    ~ScopedTestThread()
    {
        join();
    }

    ScopedTestThread(const ScopedTestThread&) = delete;
    ScopedTestThread& operator=(const ScopedTestThread&) = delete;

    /// Llama a `stop` y espera al cuerpo. Idempotente.
    void join()
    {
        if (!thread_.joinable())
            return;
        if (stop_)
            stop_();
        thread_.join();
    }

private:
    std::function<void()> stop_; ///< antes que thread_: existe cuando el hilo arranca
    std::thread thread_;
};
} // namespace backlinedsp::test
