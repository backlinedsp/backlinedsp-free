// Autosave y recuperación (ADR-0004 §7). WS-015.
//
// Un hilo Disk propio: duerme hasta que hay un trabajo en cola o toca el temporizador. Un autosave que sobrevive en la
// carpeta significa cierre no limpio: markCleanShutdown() lo borra y findRecovery() lo ofrece al arrancar.

#include "session/AutosaveServiceImpl.h"

#include "backlinedsp/session/SessionIo.h"
#include "session/AtomicFile.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace backlinedsp
{
namespace
{
namespace sd = session_detail;

std::int64_t toUnixMs(fs::file_time_type time)
{
#if defined(_LIBCPP_VERSION)
    // WS-240: libc++ (macOS) no trae std::chrono::clock_cast; file_clock::to_sys hace la misma conversión. Se deja
    // clock_cast en el resto porque el file_clock de MSVC no garantiza to_sys (sólo to_utc/from_utc).
    const auto system = std::chrono::file_clock::to_sys(time);
#else
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(time);
#endif
    return std::chrono::duration_cast<std::chrono::milliseconds>(system.time_since_epoch()).count();
}

std::string fileNameFor(const std::string& sessionId)
{
    // El id es un UUID, pero viene de un archivo: se limpia por si trae separadores o caracteres raros.
    std::string name;
    for (char c : sessionId)
        name.push_back((std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') ? c : '_');
    return name.empty() ? "untitled" : name;
}
} // namespace

AutosaveServiceImpl::AutosaveServiceImpl(SessionSaveSource& source, fs::path autosaveDirectory)
    : source_(source), directory_(std::move(autosaveDirectory))
{
    thread_ = std::thread([this] { diskThreadMain(); });
}

AutosaveServiceImpl::~AutosaveServiceImpl()
{
    {
        std::lock_guard lock(mutex_);
        quit_ = true;
        running_ = false;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
    // Sin markCleanShutdown(): el autosave queda en disco, como tras un crash.
}

fs::path AutosaveServiceImpl::autosavePathFor(const std::string& sessionId) const
{
    return directory_ / (fileNameFor(sessionId) + std::string(kSessionExtension));
}

fs::path AutosaveServiceImpl::metaPathFor(const fs::path& autosaveFile) const
{
    auto meta = autosaveFile;
    meta.replace_extension(".meta.json");
    return meta;
}

void AutosaveServiceImpl::markDirty()
{
    {
        std::lock_guard lock(mutex_);
        dirty_.store(true);
    }
    wake_.notify_all();
}

void AutosaveServiceImpl::markPluginStateDirty(PluginId plugin)
{
    {
        std::lock_guard lock(mutex_);
        dirtyPlugins_.insert(plugin);
    }
    markDirty();
}

void AutosaveServiceImpl::setOriginalFile(const fs::path& file)
{
    std::lock_guard lock(mutex_);
    originalFile_ = file;
}

void AutosaveServiceImpl::start(std::chrono::seconds interval)
{
    startWithInterval(std::chrono::duration_cast<std::chrono::milliseconds>(interval));
}

void AutosaveServiceImpl::startWithInterval(std::chrono::milliseconds interval)
{
    {
        std::lock_guard lock(mutex_);
        interval_ = interval;
        nextDue_ = std::chrono::steady_clock::now() + interval;
        running_ = true;
    }
    wake_.notify_all();
}

void AutosaveServiceImpl::stop()
{
    std::unique_lock lock(mutex_);
    running_ = false;
    wake_.notify_all();
    idle_.wait(lock, [this] { return queue_.empty() && !busy_; });
}

void AutosaveServiceImpl::saveNow()
{
    saveInMain();
}

void AutosaveServiceImpl::tick()
{
    if (due_.exchange(false) && dirty_.load())
        saveInMain();
    else if (!dirty_.load())
        due_.store(false);
}

void AutosaveServiceImpl::saveInMain()
{
    // Todo el acceso al modelo ocurre aquí, en main: se toman los sucios, se copia y se entrega a Disk.
    std::vector<PluginId> dirtyPlugins;
    {
        std::lock_guard lock(mutex_);
        dirtyPlugins.assign(dirtyPlugins_.begin(), dirtyPlugins_.end());
        dirtyPlugins_.clear();
        dirty_.store(false);
        nextDue_ = std::chrono::steady_clock::now() + interval_;
    }
    Job job{source_.copyForSave(dirtyPlugins)};
    {
        std::lock_guard lock(mutex_);
        queue_.push_back(std::move(job));
    }
    wake_.notify_all();
}

void AutosaveServiceImpl::diskThreadMain()
{
    std::unique_lock lock(mutex_);
    while (true)
    {
        if (!queue_.empty())
        {
            Job job = std::move(queue_.front());
            queue_.pop_front();
            busy_ = true;
            lock.unlock();
            writeJob(job);
            lock.lock();
            busy_ = false;
            idle_.notify_all();
            continue;
        }

        // El temporizador sólo avisa a main: la copia del modelo la hace tick().
        if (running_ && dirty_.load() && !due_.load() && std::chrono::steady_clock::now() >= nextDue_)
            due_.store(true);

        if (quit_)
            break;

        if (running_ && dirty_.load() && !due_.load())
            wake_.wait_until(lock, nextDue_);
        else
            wake_.wait(lock);
    }
}

void AutosaveServiceImpl::writeJob(const Job& job)
{
    fs::path original;
    auto file = autosavePathFor(job.model.id);
    {
        std::lock_guard lock(mutex_);
        original = originalFile_;
        lastSessionId_ = job.model.id;
        // WS-249 (a, ronda 4): una copia conservada con este mismo id no se sobrescribe: la sesión en curso escribe en
        // `<id>.activo.backline` mientras dure esta ejecución.
        if (kept_.contains(file))
        {
            auto name = file.stem().string() + std::string(kActiveAutosaveInfix);
            file.replace_filename(name + file.extension().string());
        }
        lastWritten_ = file;
    }

    const auto result = saveSessionFile(file, job.model, false);
    if (!result.ok)
        return; // El autosave anterior sigue intacto (escritura atómica); el próximo ciclo reintenta.

    nlohmann::ordered_json meta = nlohmann::ordered_json::object();
    const auto u8 = original.generic_u8string();
    meta["original"] = std::string(u8.begin(), u8.end());
    std::error_code ec;
    std::int64_t originalMs = 0;
    if (!original.empty() && fs::exists(original, ec))
        originalMs = toUnixMs(fs::last_write_time(original, ec));
    meta["originalSavedUnixMs"] = originalMs;
    sd::writeFileAtomic(metaPathFor(file), meta.dump(2), false);
    written_.fetch_add(1);
}

std::optional<RecoveryCandidate> AutosaveServiceImpl::findRecovery() const
{
    std::error_code ec;
    if (!fs::is_directory(directory_, ec))
        return std::nullopt;

    std::optional<RecoveryCandidate> best;
    for (const auto& entry : fs::directory_iterator(directory_, ec))
    {
        // WS-230 (b): se escribe `.backline`; los `.wstage` de una versión anterior (migrados con la carpeta de datos)
        // se recuperan igual.
        const auto extension = entry.path().extension().string();
        if (!entry.is_regular_file(ec) || (extension != kSessionExtension && extension != kLegacySessionExtension))
            continue;
        const auto autosaveTime = entry.last_write_time(ec);
        if (ec)
            continue;

        RecoveryCandidate candidate;
        candidate.autosaveFile = entry.path();
        candidate.autosavedUnixMs = toUnixMs(autosaveTime);

        std::ifstream metaFile(metaPathFor(entry.path()), std::ios::binary);
        if (metaFile)
        {
            std::ostringstream text;
            text << metaFile.rdbuf();
            const auto meta = nlohmann::ordered_json::parse(text.str(), nullptr, false);
            if (meta.is_object() && meta.contains("original") && meta["original"].is_string())
            {
                const auto name = meta["original"].get<std::string>();
                if (!name.empty())
                    candidate.originalFile = fs::path(std::u8string(name.begin(), name.end()));
            }
        }

        // Si la sesión guardada a mano es más nueva que el autosave, éste es obsoleto: no hay nada que recuperar.
        if (!candidate.originalFile.empty() && fs::exists(candidate.originalFile, ec))
        {
            const auto originalTime = fs::last_write_time(candidate.originalFile, ec);
            if (!ec && originalTime >= autosaveTime)
                continue;
            candidate.originalSavedUnixMs = toUnixMs(originalTime);
        }

        // Un autosave que no se puede leer no sirve de nada ofrecerlo.
        if (!loadSessionFile(candidate.autosaveFile).session)
            continue;

        if (!best || candidate.autosavedUnixMs > best->autosavedUnixMs)
            best = std::move(candidate);
    }
    return best;
}

void AutosaveServiceImpl::discardRecovery(const RecoveryCandidate& candidate)
{
    std::error_code ec;
    fs::remove(candidate.autosaveFile, ec);
    fs::remove(metaPathFor(candidate.autosaveFile), ec);
    fs::remove(sd::tempPathFor(candidate.autosaveFile), ec);
    fs::remove(sd::tempPathFor(metaPathFor(candidate.autosaveFile)), ec);
}

bool AutosaveServiceImpl::moveAside(const fs::path& file)
{
    // WS-249 (a): `<id>.backline` pasa a `<id>.backline.descartado` (y el metadato igual). `rename` sustituye la copia
    // anterior del mismo autoguardado. Ronda 4: si ese nombre no sirve (un obstáculo, un permiso) se prueban nombres
    // alternativos que NO existan (`.descartado.2`…) antes de rendirse. Si no se puede mover de ninguna forma, el
    // autoguardado se queda donde está y se da por conservado: perderlo en silencio sería peor que ofrecerlo otra vez.
    std::error_code ec;
    if (!fs::exists(file, ec))
        return true; // nada que mover
    const auto meta = metaPathFor(file);
    for (int attempt = 1; attempt <= kAsideAttempts; ++attempt)
    {
        std::string suffix(kDiscardedAutosaveSuffix);
        if (attempt > 1)
            suffix += "." + std::to_string(attempt);
        auto aside = file;
        aside += suffix;
        if (attempt > 1 && fs::exists(aside, ec))
            continue; // el alternativo tiene que ser único: nunca pisa otra copia
        fs::rename(file, aside, ec);
        if (ec)
            continue;
        if (fs::exists(meta, ec))
        {
            auto metaAside = meta;
            metaAside += suffix;
            fs::rename(meta, metaAside, ec);
        }
        fs::remove(sd::tempPathFor(file), ec);
        fs::remove(sd::tempPathFor(meta), ec);
        return true;
    }
    std::lock_guard lock(mutex_);
    kept_.insert(file);
    return false;
}

bool AutosaveServiceImpl::setAsideRecovery(const RecoveryCandidate& candidate)
{
    return moveAside(candidate.autosaveFile);
}

void AutosaveServiceImpl::waitIdle()
{
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return queue_.empty() && !busy_; });
}

bool AutosaveServiceImpl::setAsideAbandoned()
{
    // La sesión se abandona: lo pendiente de ella no debe escribirse después de apartar su autoguardado.
    waitIdle();
    fs::path file;
    {
        std::lock_guard lock(mutex_);
        dirty_.store(false);
        due_.store(false);
        dirtyPlugins_.clear();
        file = lastWritten_;
        lastWritten_.clear();
        lastSessionId_.clear(); // el cierre limpio ya no tiene nada que borrar de esta sesión
        if (kept_.contains(file))
            return true; // ya conservado antes (no se pudo apartar): no se vuelve a tocar ni se vuelve a avisar
    }
    if (file.empty())
        return true;
    return moveAside(file);
}

void AutosaveServiceImpl::markCleanShutdown()
{
    stop();
    std::string id;
    fs::path written;
    {
        std::lock_guard lock(mutex_);
        id = lastSessionId_;
        written = lastWritten_;
    }
    if (id.empty())
        return; // nunca se autosaveó: nada que borrar
    // Sólo lo que escribió este servicio: una copia conservada (`kept_`) nunca se borra aquí.
    bool writtenKept = false;
    {
        std::lock_guard lock(mutex_);
        writtenKept = kept_.contains(written);
    }
    if (!written.empty() && !writtenKept)
        discardRecovery(RecoveryCandidate{written, {}, 0, 0});
    // WS-230 (b): un autoguardado recuperado de una versión anterior (`<id>.wstage`) no puede quedar atrás: el
    // siguiente arranque lo ofrecería de nuevo.
    // El metadato es el mismo (`<id>.meta.json`) para `.backline` y `.wstage`: con una copia conservada de este id no
    // se toca.
    const auto base = autosavePathFor(id);
    auto legacy = base;
    legacy.replace_extension(std::string(kLegacySessionExtension));
    {
        std::lock_guard lock(mutex_);
        if (kept_.contains(legacy) || kept_.contains(base))
            return;
    }
    discardRecovery(RecoveryCandidate{legacy, {}, 0, 0});
}

std::unique_ptr<AutosaveService> createAutosaveService(SessionSaveSource& source, const fs::path& autosaveDirectory)
{
    return std::make_unique<AutosaveServiceImpl>(source, autosaveDirectory);
}
} // namespace backlinedsp
