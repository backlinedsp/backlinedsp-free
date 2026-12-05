// Ejecución del motor dentro del bucle de mensajes JUCE (WS-017): --engine y --headless. Ver Engine.h.

#include "backlinedsp/engine/Engine.h"

#include "engine/SystemProcess.h"  // WS-198 (b): SIGPIPE en los roles motor
#include "platform/MacWindowing.h" // WS-242: fuera de macOS, funciones vacías

#include <juce_events/juce_events.h>

#include <atomic>
#include <iostream>

namespace backlinedsp
{
namespace
{
/// El motor corre en el hilo de mensajes de JUCE: el hilo de red avisa con callAsync (wakeMain) y un temporizador de
/// 10 ms cubre el autosave y el latido aunque nadie escriba.
class RunnerImpl final : public EngineRunner, private juce::Timer
{
public:
    RunnerImpl(std::function<void()> onFinished)
        : onFinished_(std::move(onFinished)), alive_(std::make_shared<std::atomic<bool>>(true))
    {
    }

    ~RunnerImpl() override
    {
        *alive_ = false;
        stopTimer();
        if (engine_)
            engine_->stop();
    }

    bool start(EngineOptions options, std::string& error)
    {
        const auto alive = alive_;
        // wakeMain lo llama el hilo de red, que puede seguir vivo mientras el runner se destruye: solo captura estado
        // compartido; `this` solo se toca dentro del callAsync, tras comprobar `alive`.
        const auto queued = queued_;
        options.wakeMain = [this, alive, queued]
        {
            if (queued->exchange(true))
                return;
            juce::MessageManager::callAsync(
                [this, alive, queued]
                {
                    queued->store(false);
                    if (*alive)
                        pump();
                });
        };
        engine_ = createEngine(std::move(options));
        const auto result = engine_->start();
        if (!result.ok)
        {
            error = result.error;
            engine_.reset();
            return false;
        }
        port_ = result.port;
        std::cout << "BacklineDSP engine listo: ws://127.0.0.1:" << result.port
                  << "/ws http://127.0.0.1:" << result.httpPort << "/api/health" << std::endl;
        startTimer(10);
        return true;
    }

    std::uint16_t port() const noexcept override
    {
        return port_;
    }

private:
    void timerCallback() override
    {
        pump();
    }

    void pump()
    {
        if (!engine_ || finished_)
            return;
        engine_->pump();
        if (engine_->shutdownRequested())
        {
            finished_ = true;
            stopTimer();
            engine_->stop();
            if (onFinished_)
                onFinished_();
        }
    }

    std::function<void()> onFinished_;
    std::shared_ptr<std::atomic<bool>> alive_;
    std::shared_ptr<std::atomic<bool>> queued_ = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<Engine> engine_;
    std::uint16_t port_ = 0;
    bool finished_ = false;
};
} // namespace

std::unique_ptr<EngineRunner> startEngineRunner(EngineOptions options, std::function<void()> onFinished,
                                                std::string& error)
{
    // WS-198 (b): `--engine` y `--headless`. En POSIX, muerta la interfaz, su stdout y su stderr son una tubería sin
    // lector: la primera escritura del motor (p. ej. un `[motor] ...`) recibiría SIGPIPE y lo mataría, cortando el
    // audio. En Windows no hace nada.
    ignoreBrokenPipeSignal();
    // WS-242: en macOS el motor es un proceso *accessory* (sin icono en el Dock ni en Cmd+Tab, no se cierra desde el
    // Dock) y su Cmd+Q cierra la app madre. Antes de que corra el bucle de mensajes: el icono nunca llega a salir.
    macwin::useAccessoryActivationPolicy();
    macwin::installQuitForwarding();
    auto runner = std::make_unique<RunnerImpl>(std::move(onFinished));
    if (!runner->start(std::move(options), error))
        return nullptr;
    return runner;
}
} // namespace backlinedsp
