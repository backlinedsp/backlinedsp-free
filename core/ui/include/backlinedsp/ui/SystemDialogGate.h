#pragma once

// WS-249 (b), ronda 3 (B2-bis): la guarda ÚNICA de los diálogos del sistema (selectores de archivo y de carpeta).
//
// Nunca hay dos diálogos del sistema abiertos a la vez y, mientras hay uno, cerrar la ventana espera a que termine. La
// ventana de BacklineDSP (`AppShell`) tiene UNA guarda; quien vaya a abrir un diálogo (el ciclo de sesiones de
// `CloseFlow`, el informe de diagnóstico de `AppRoot`, «Importar .RfxChain…» y «Añadir carpeta…» de Ajustes) la toma
// con `acquire()` y la suelta cuando el diálogo termina (elegido o cancelado). Si `acquire()` devuelve false hay otro
// abierto: no se abre un segundo. Va en un `shared_ptr`: el diálogo, que es asíncrono, puede terminar cuando la
// pantalla que lo abrió ya no existe y aun así tiene que soltarla.

#include <functional>

namespace backlinedsp::ui
{
class SystemDialogGate
{
public:
    /// ¿Hay un diálogo del sistema abierto?
    [[nodiscard]] bool open() const noexcept
    {
        return open_;
    }
    /// Toma la guarda. false = ya había un diálogo abierto (no se debe abrir otro).
    [[nodiscard]] bool acquire() noexcept
    {
        if (open_)
            return false;
        open_ = true;
        return true;
    }
    /// Suelta la guarda al terminar el diálogo. `notify` avisa a `onReleased` (cierre de ventana y apertura externa en
    /// espera); quien ya procesa la respuesta él mismo (CloseFlow) lo pasa a false y lo hace a su manera.
    void release(bool notify = true)
    {
        if (!open_)
            return;
        open_ = false;
        if (notify && onReleased)
            onReleased();
    }

    /// Se llama al soltar la guarda con `notify`. Lo conecta `CloseFlow` para atender lo que esperaba.
    std::function<void()> onReleased;

private:
    bool open_ = false;
};
} // namespace backlinedsp::ui
