#pragma once

// Ayudas comunes de los tests del protocolo y del motor (WS-017): carpeta de datos temporal, puertos propios y un hilo
// que hace de main (pump) del servidor o del motor.

#include "TestTmp.h" // WS-250 (c): ScratchDir
#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "protocol/Env.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace backlinedsp::testing
{
/// Apunta BACKLINEDSP_DATA_DIR a una carpeta nueva mientras viva: los tests no tocan el engine.json de un motor real.
class DataDirGuard
{
public:
    DataDirGuard() : scratch_("ws017"), path(scratch_.path()) // WS-250 (c): dentro de build/<preset>/t
    {
        previous_ = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", path.string());
    }

    ~DataDirGuard()
    {
        if (previous_.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous_);
        // La carpeta la borra `scratch_` al destruirse (sólo la suya, y sólo si sigue dentro de la raíz).
    }

    DataDirGuard(const DataDirGuard&) = delete;
    DataDirGuard& operator=(const DataDirGuard&) = delete;

private:
    ScratchDir scratch_;
    std::string previous_;

public:
    std::filesystem::path path;
};

/// Rango de 10 puertos propio de cada llamada. WS-366: dentro de una ventana de 500 puertos que este proceso reclama en
/// exclusiva (`testPortWindowBase`), así que dos procesos de test en paralelo no comparten ni un puerto (antes, todos
/// daban 29470+10·n y un cliente podía conectar con el motor de otro proceso). Tras 50 rangos da la vuelta dentro de
/// la ventana del propio proceso.
inline std::uint16_t testPort()
{
    static std::atomic<int> next{0};
    return static_cast<std::uint16_t>(testPortWindowBase() + 10 * (next++ % 50));
}

/// Llama a `pump` cada milisegundo en un hilo, como haría el bucle principal del motor.
class PumpThread
{
public:
    explicit PumpThread(std::function<void()> pump)
        : thread_(
              [this, fn = std::move(pump)]
              {
                  while (!stop_)
                  {
                      fn();
                      std::this_thread::sleep_for(std::chrono::milliseconds(1));
                  }
              })
    {
    }

    ~PumpThread()
    {
        stop();
    }

    void stop()
    {
        stop_ = true;
        if (thread_.joinable())
            thread_.join();
    }

private:
    std::atomic<bool> stop_{false};
    std::thread thread_;
};
} // namespace backlinedsp::testing
