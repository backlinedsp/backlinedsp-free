#pragma once

// Cierre de la ventana con confirmación (WS-039 c, ADR-0003) y ciclo de sesiones de la interfaz (WS-249 b): Nueva,
// Abrir, Abrir reciente, Guardar, Guardar como…, Volver a la versión guardada y la segunda apertura. Pega la elección
// del usuario en el panel de AppShell con el protocolo. "Guardar y salir" pide `session.save` y sólo sale cuando el
// motor contesta bien; si falla, el panel vuelve con el motivo. "Salir sin guardar" pide a quien monta la app que
// cierre el motor sin guardar.
//
// Los diálogos del sistema (elegir archivo para abrir o guardar) llegan por ganchos inyectables y son SIEMPRE
// asíncronos: nunca un bucle modal. Los tests inyectan su propia respuesta y jamás abren uno real. Guardar, guardar
// como, nueva y abrir no avisan de lo que acaban de hacer (la confirmación es el nombre, el punto «●» y el título de la
// ventana); sólo avisan de fallos, con el mecanismo persistente de la shell (`AppShell::showSessionProblem`).
// Sin ventana propia ni diálogos: se prueba con una AppShell fuera del escritorio.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace backlinedsp::ui
{
class CloseFlow
{
public:
    /// Diálogos del sistema (asíncronos). `chosen` se llama con la ruta elegida (UTF-8, absoluta) o con "" si se
    /// cancela. Sin gancho, la acción avisa de que no está disponible (demostraciones y capturas).
    struct Dialogs
    {
        /// Abrir: `startDir` es la carpeta por defecto (`<documentos>/BacklineDSP`).
        std::function<void(const std::string& startDir, std::function<void(const std::string& chosen)> chosen)>
            chooseOpen;
        /// Guardar como: `suggestedPath` es la ruta propuesta (carpeta y nombre).
        std::function<void(const std::string& suggestedPath, std::function<void(const std::string& chosen)> chosen)>
            chooseSave;
    };

    /// `quit(saveEngine)`: la app debe salir; `saveEngine` dice si `engine.shutdown` lleva `save`. `documentsDir` es
    /// la carpeta Documentos (la de sesiones por defecto es `<documentsDir>/BacklineDSP`).
    CloseFlow(IRackSource& source, AppShell& shell, std::function<void(bool saveEngine)> quit,
              std::string documentsDir);
    ~CloseFlow();

    CloseFlow(const CloseFlow&) = delete;
    CloseFlow& operator=(const CloseFlow&) = delete;

    void setDialogs(Dialogs dialogs);

    /// Elección del usuario en el panel (la conecta a AppShell::onCloseAction): cerrar la ventana, o seguir con la
    /// acción de sesión que esperaba la pregunta («Guardar» / «No guardar»).
    void handle(CloseAction action);

    /// Ctrl/Cmd+S (WS-059) y Archivo › Guardar: guarda la sesión sin salir. Sin archivo (o de sólo lectura) pide
    /// nombre y carpeta con «Guardar como…» (S3). Sin avisos de «guardado»: sólo el fallo.
    void save();

    /// Nueva, Abrir…, Abrir reciente, Guardar como…, Volver a la versión guardada (y Guardar). Aplica
    /// `planSessionRequest`: bloqueada (aviso con el motivo), con pregunta por los cambios, o directa.
    void request(const SessionRequest& request);

    /// Segunda apertura (S6): un archivo que entrega el sistema (doble clic, `--session` a la ventana ya abierta).
    /// Pregunta por los cambios y lo abre; con SHOW lo rechaza con un aviso.
    void openExternal(const std::string& path);

    /// Respuesta de un comando. true = la consumió el flujo (guardado o acción de sesión) y la shell no debe tratarla
    /// como aviso.
    bool handleOutcome(const CommandOutcome& outcome);

    /// Hay un guardado con el panel «Guardando…» (Guardar y salir, o guardar antes de abrir otra sesión).
    bool saving() const noexcept
    {
        return saving_;
    }
    /// Hay una acción de sesión esperando la pregunta o el guardado.
    bool hasPending() const noexcept
    {
        return pending_.has_value();
    }
    /// Hay un diálogo del sistema abierto (de sesión, o cualquier otro que haya tomado la guarda: Ajustes, informe).
    bool dialogOpen() const noexcept
    {
        return dialogOpen_ || gate_->open();
    }
    /// El flujo no admite otra orden de sesión: hay un diálogo abierto, un guardado en curso o una pregunta en
    /// pantalla. Las órdenes que llegan entonces (menú, atajo, paleta) no hacen nada y nunca pisan lo pendiente; sólo
    /// una apertura externa (doble clic) espera, y sólo la última; «cerrar la ventana» con un diálogo abierto también
    /// espera hasta que termine y manda sobre la apertura en espera.
    bool busy() const noexcept;
    /// WS-345 (b, B2): hay una orden de sesión ENVIADA y sin respuesta: un guardado (`saveKind_`) o un Abrir, Nuevo o
    /// Volver (`awaiting_`). No cuenta para `busy()` (que también decide qué órdenes se aceptan). Se da por terminada
    /// pasados `inFlightLimit()` (30 s por defecto: una respuesta perdida no bloquea para siempre) o si el enlace con
    /// el motor no está `Connected` (la respuesta ya no va a llegar).
    bool commandInFlight() const;
    /// El reinicio de la interfaz por cambio de idioma no debe empezar ahora: `busy()` o `commandInFlight()`.
    bool blocksRestart() const
    {
        return busy() || commandInFlight();
    }
    void setInFlightLimit(std::chrono::milliseconds limit) noexcept
    {
        inFlightLimit_ = limit;
    }
    /// Hay un cierre de ventana en espera de que termine el diálogo.
    bool closeDeferred() const noexcept
    {
        return closeDeferred_;
    }
    /// Ruta de la apertura externa en espera (vacía = ninguna).
    const std::string& deferredExternal() const noexcept
    {
        return deferredExternal_;
    }

private:
    enum class SaveKind : std::uint8_t
    {
        None,
        InPlace, ///< `session.save` sin ruta
        As       ///< `session.save {path}`
    };

    bool consumeOutcome(const CommandOutcome& outcome);
    void settle();      ///< atiende lo que esperaba a que el flujo quedara libre (cierre y apertura externa)
    void afterDialog(); ///< el diálogo del sistema terminó y su respuesta ya se procesó
    void fail(const std::string& message);
    void execute(const SessionRequest& request);
    void sendSessionCommand(const SessionRequest& request, CommandResult result);
    void beginPanelSave();
    void startSaveAsDialog();
    void onSavePathChosen(const std::string& chosen);
    void finishPanelSave();
    void problem(const std::string& text);
    [[nodiscard]] SessionContext context() const;
    [[nodiscard]] std::string suggestedSavePath() const;

    IRackSource& source_;
    AppShell& shell_;
    std::shared_ptr<SystemDialogGate> gate_; ///< la guarda única de diálogos del sistema (la de la shell)
    std::function<void(bool)> quit_;
    std::string documentsDir_;
    Dialogs dialogs_;
    std::shared_ptr<bool> alive_ =
        std::make_shared<bool>(true);       ///< los diálogos asíncronos no tocan un flujo destruido
    std::optional<SessionRequest> pending_; ///< espera la pregunta o el guardado previo
    SaveKind saveKind_ = SaveKind::None;
    bool saving_ = false; ///< el guardado va con el panel «Guardando…»
    bool dialogOpen_ = false;
    bool closeDeferred_ = false;   ///< llegó «cerrar la ventana» con un diálogo abierto
    std::string deferredExternal_; ///< apertura externa recibida con el flujo ocupado (la última gana)
    std::chrono::steady_clock::time_point inFlightSince_{}; ///< cuándo se envió el último guardado o Abrir/Nuevo/Volver
    std::chrono::milliseconds inFlightLimit_{30000};
    std::string awaiting_; ///< tipo de la orden de sesión que espera respuesta ("session.load"…); vacío = ninguna
    SessionRequest awaitingRequest_;
};
} // namespace backlinedsp::ui
