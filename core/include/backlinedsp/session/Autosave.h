#pragma once

// Autosave y recuperación tras crash (WS-015, ADR-0004 §7): main copia el modelo (pidiendo de nuevo sólo el estado de
// los plugins sucios) y el hilo Disk serializa y escribe `Autosave/<id>.backline` en la carpeta de datos del usuario.
// El temporizador vive en Disk pero sólo marca "toca guardar": quien copia el modelo es main, desde tick().

#include "backlinedsp/Ids.h"
#include "backlinedsp/session/SessionModel.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Intervalo de autosave si hay cambios (ADR-0004 §7: 30 s). Confirmado en WS-003: un ciclo de getState() de 5
/// plugins cuesta menos de 1,3 ms y no provocó xruns en 290 llamadas. Revisar con plugins de estado grande.
inline constexpr std::chrono::seconds kAutosaveInterval{30};

/// WS-249 (a): sufijo de la copia de respaldo de un autoguardado descartado (`<id>.backline.descartado`).
inline constexpr std::string_view kDiscardedAutosaveSuffix = ".descartado";

/// WS-249 (a, ronda 4): si `<autoguardado>.descartado` no se puede escribir, se prueban `.descartado.2`,
/// `.descartado.3`… (sólo nombres que no existan) hasta este número de intentos en total. Pasado eso el autoguardado se
/// conserva.
inline constexpr int kAsideAttempts = 20;

/// WS-249 (a, ronda 4): sufijo (antes de la extensión) del autoguardado de la sesión en curso mientras exista una
/// copia conservada con su mismo id: `<id>.activo.backline`. La copia conservada no se sobrescribe jamás.
inline constexpr std::string_view kActiveAutosaveInfix = ".activo";

/// Quien entrega la copia del modelo a guardar; lo implementa el motor.
/// @thread main @owner composition root del motor @blocking ver métodos
class SessionSaveSource
{
public:
    virtual ~SessionSaveSource() = default;

    /// Copia del modelo; pide de nuevo el estado (getState) sólo de `dirtyPlugins`, los marcados con
    /// AutosaveService::markPluginStateDirty desde la copia anterior. El resto reutiliza el blob que ya tiene el
    /// modelo.
    /// @thread main @owner devuelve una copia @blocking sí (PluginInstance::getState de los sucios)
    virtual SessionModel copyForSave(const std::vector<PluginId>& dirtyPlugins) = 0;
};

/// Autosave encontrado al arrancar tras un cierre no limpio. @thread main @owner valor @blocking no
struct RecoveryCandidate
{
    std::filesystem::path autosaveFile;
    std::filesystem::path originalFile; ///< vacío si la sesión nunca se guardó a mano
    std::int64_t autosavedUnixMs = 0;
    std::int64_t originalSavedUnixMs = 0; ///< 0 si no hay original
};

/// Servicio de autosave. @thread main (escribe en su hilo Disk) @owner composition root del motor
/// @blocking ver métodos
class AutosaveService
{
public:
    virtual ~AutosaveService() = default;

    /// Hay cambios en el modelo. @thread main @owner sin transferencia @blocking no
    virtual void markDirty() = 0;

    /// El estado interno de este plugin cambió (editor, parámetros): pedir getState() en el próximo autosave.
    /// @thread main @owner sin transferencia @blocking no
    virtual void markPluginStateDirty(PluginId plugin) = 0;

    /// Archivo `.backline` guardado a mano al que corresponde esta sesión (vacío si nunca se guardó). Va al archivo
    /// de metadatos del autosave y vuelve en RecoveryCandidate::originalFile.
    /// @thread main @owner copia @blocking no
    virtual void setOriginalFile(const std::filesystem::path& file) = 0;

    /// Lo llama el motor desde su bucle principal. Si el temporizador de Disk marcó "toca guardar" y hay cambios, copia
    /// el modelo con SessionSaveSource::copyForSave (con los plugins sucios) y lo entrega al hilo Disk, que es el
    /// único que escribe. Sin nada pendiente cuesta una lectura atómica.
    /// @thread main @owner sin transferencia @blocking sí (sólo si guarda: getState de los sucios)
    virtual void tick() = 0;

    /// Arranca el temporizador. @thread main @owner sin transferencia @blocking no
    virtual void start(std::chrono::seconds interval = kAutosaveInterval) = 0;

    /// Para el temporizador y espera a la escritura en curso. @thread main @owner sin transferencia
    /// @blocking sí (hasta una escritura)
    virtual void stop() = 0;

    /// Autosave inmediato: copia en main (como tick()) y escribe en Disk sin esperar.
    /// @thread main @owner sin transferencia @blocking sí (getState de los plugins sucios)
    virtual void saveNow() = 0;

    /// ¿Hay un autosave más nuevo que la sesión tras un cierre no limpio?
    /// @thread main @owner devuelve una copia @blocking sí (lee disco)
    virtual std::optional<RecoveryCandidate> findRecovery() const = 0;

    /// Borra el autosave tras recuperar o descartar. @thread main @owner sin transferencia @blocking sí (disco)
    virtual void discardRecovery(const RecoveryCandidate& candidate) = 0;

    /// WS-249 (a): descarta lo recuperado SIN perderlo: el autoguardado se mueve a `<autoguardado>.descartado` (y su
    /// metadato a `<metadato>.descartado`), dentro de la misma carpeta. Normalmente hay una sola copia por
    /// autoguardado: un segundo descarte sustituye a la anterior. Si ese nombre no se puede escribir se prueba uno
    /// alternativo único
    /// (`.descartado.2`…, ver kAsideAttempts) antes de rendirse. Esa copia nunca se ofrece como recuperación
    /// (findRecovery sólo mira las extensiones de sesión). Devuelve false si el autoguardado existe y NO se pudo mover
    /// de ninguna forma: se queda donde estaba, se ofrecerá otra vez al arrancar y el servicio lo da por CONSERVADO
    /// (ronda 4: el autoguardado de otra sesión, ni siquiera con su mismo id, no lo sobrescribe; escribe en
    /// `<id>.activo.backline`). true si se movió o no había nada que mover.
    /// @thread main @owner sin transferencia @blocking sí (disco)
    [[nodiscard]] virtual bool setAsideRecovery(const RecoveryCandidate& candidate) = 0;

    /// WS-249 (a, ronda 4, R5): la sesión en curso se abandona por orden del usuario (`session.new`, `session.load`):
    /// su autoguardado (el último que escribió este servicio) se aparta igual que en setAsideRecovery, para que ni el
    /// cierre limpio ni el siguiente arranque lo traten como algo por recuperar. Espera a la escritura en curso,
    /// descarta lo pendiente y deja el servicio sin «último autoguardado». Devuelve false si existe y no se pudo
    /// apartar (queda conservado, como en setAsideRecovery); true si se apartó o no había nada.
    /// @thread main @owner sin transferencia @blocking sí (disco; espera una escritura)
    [[nodiscard]] virtual bool setAsideAbandoned() = 0;

    /// Marca cierre limpio (lo llama `engine.shutdown`). @thread main @owner sin transferencia @blocking sí (disco)
    virtual void markCleanShutdown() = 0;
};

/// Crea el servicio (WS-015). @thread main @owner el llamante recibe la propiedad; `source` debe vivir más
/// @blocking no
std::unique_ptr<AutosaveService> createAutosaveService(SessionSaveSource& source,
                                                       const std::filesystem::path& autosaveDirectory);
} // namespace backlinedsp
