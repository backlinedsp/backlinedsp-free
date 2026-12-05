#pragma once

// Implementación concreta del autosave (WS-015). La fábrica pública devuelve AutosaveService; el motor y los tests
// que necesiten más (ruta del original, intervalo en milisegundos, estado de plugins sucios) incluyen esta cabecera.
// No es API pública: vive en core/src.

#include "backlinedsp/session/Autosave.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace backlinedsp
{
class AutosaveServiceImpl final : public AutosaveService
{
public:
    AutosaveServiceImpl(SessionSaveSource& source, std::filesystem::path autosaveDirectory);
    ~AutosaveServiceImpl() override;

    AutosaveServiceImpl(const AutosaveServiceImpl&) = delete;
    AutosaveServiceImpl& operator=(const AutosaveServiceImpl&) = delete;

    // AutosaveService
    void markDirty() override;
    void markPluginStateDirty(PluginId plugin) override;
    void setOriginalFile(const std::filesystem::path& file) override;
    void tick() override;
    void start(std::chrono::seconds interval = kAutosaveInterval) override;
    void stop() override;
    void saveNow() override;
    std::optional<RecoveryCandidate> findRecovery() const override;
    void discardRecovery(const RecoveryCandidate& candidate) override;
    bool setAsideRecovery(const RecoveryCandidate& candidate) override; // WS-249 (a)
    bool setAsideAbandoned() override;                                  // WS-249 (a, ronda 4)
    void markCleanShutdown() override;

    /// Intervalo con granularidad de milisegundos (tests). start(seconds) llama a esto.
    void startWithInterval(std::chrono::milliseconds interval);

    /// Ruta del autosave de una sesión: `<carpeta>/<id>.backline`.
    std::filesystem::path autosavePathFor(const std::string& sessionId) const;

    /// Número de autosaves escritos con éxito (tests y diagnóstico).
    std::uint64_t writtenCount() const noexcept
    {
        return written_.load();
    }

private:
    struct Job
    {
        SessionModel model;
    };

    void saveInMain();
    void diskThreadMain();
    void writeJob(const Job& job);
    std::filesystem::path metaPathFor(const std::filesystem::path& autosaveFile) const;
    /// Mueve `file` (y su metadato) a `.descartado` o a un nombre alternativo único; false si no pudo (queda
    /// conservado).
    bool moveAside(const std::filesystem::path& file);
    /// Espera a que Disk termine lo encolado (sin parar el temporizador).
    void waitIdle();

    SessionSaveSource& source_;
    const std::filesystem::path directory_;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::deque<Job> queue_;
    bool busy_ = false;
    bool quit_ = false;
    bool running_ = false;
    std::chrono::milliseconds interval_{std::chrono::seconds(30)};
    std::chrono::steady_clock::time_point nextDue_{};
    std::filesystem::path originalFile_;
    std::set<PluginId> dirtyPlugins_; ///< protegido por mutex_
    std::string lastSessionId_;
    std::filesystem::path lastWritten_;    ///< último autoguardado escrito (puede ser `<id>.activo.backline`)
    std::set<std::filesystem::path> kept_; ///< autoguardados que no se pudieron apartar: no se sobrescriben

    std::atomic<bool> dirty_{false};
    std::atomic<bool> due_{false}; ///< el temporizador de Disk pide que main guarde en el próximo tick()
    std::atomic<std::uint64_t> written_{0};
    std::thread thread_;
};
} // namespace backlinedsp
