// Escáner de plugins (WS-013): lanza el proceso hijo `--scan-worker`, lo vigila y vuelca los resultados en el catálogo.
// El padre nunca carga plugins: solo recorre carpetas, mide archivos y lee las líneas que escribe el hijo
// (ScanWorker.h).

#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/plugins/ScanWorker.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"
#include "plugins/ScannerInternal.h"
#include "protocol/Scratch.h" // WS-278

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <random>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace backlinedsp::scan_detail
{
namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

constexpr int kMaxFolderDepth = 8;
constexpr auto kCatalogSaveInterval = std::chrono::seconds(5);

std::string lowerCopy(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool hasExtension(const fs::path& path, const std::string& extension)
{
    return lowerCopy(toUtf8(path.extension())) == extension;
}

/// Proceso hijo con un hilo lector. `juce::ChildProcess::readProcessOutput` bloquea hasta llenar el buffer pedido, así
/// que se lee de byte en byte y el hilo de escaneo espera las líneas con plazo; si vence, mata al hijo.
class ChildRun
{
public:
    enum class Wait
    {
        Line,
        Eof,
        Timeout,
        Cancelled
    };

    ChildRun() = default;
    ChildRun(const ChildRun&) = delete;
    ChildRun& operator=(const ChildRun&) = delete;

    ~ChildRun()
    {
        stop();
    }

    bool start(const std::vector<std::string>& args)
    {
        juce::StringArray array;
        for (const auto& arg : args)
            array.add(juce::String::fromUTF8(arg.c_str(), static_cast<int>(arg.size())));
        if (!process_.start(array, juce::ChildProcess::wantStdOut))
            return false;
        started_ = true;
        reader_ = std::thread([this] { readLoop(); });
        return true;
    }

    Wait next(std::string& line, Clock::time_point deadline, const std::atomic<bool>& cancel)
    {
        std::unique_lock lock(mutex_);
        for (;;)
        {
            if (cancel.load())
                return Wait::Cancelled;
            if (!lines_.empty())
            {
                line = std::move(lines_.front());
                lines_.pop_front();
                return Wait::Line;
            }
            if (eof_)
                return Wait::Eof;
            const auto now = Clock::now();
            if (now >= deadline)
                return Wait::Timeout;
            cv_.wait_until(lock, std::min(deadline, now + std::chrono::milliseconds(50)));
        }
    }

    void stop()
    {
        if (started_ && process_.isRunning())
            process_.kill();
        if (reader_.joinable())
            reader_.join();
        started_ = false;
    }

private:
    void push(std::string line)
    {
        std::lock_guard lock(mutex_);
        lines_.push_back(std::move(line));
        cv_.notify_all();
    }

    void readLoop()
    {
        std::string current;
        bool finalPass = false;
        for (;;)
        {
            char c = 0;
            if (process_.readProcessOutput(&c, 1) > 0)
            {
                if (c == '\n')
                {
                    push(std::move(current));
                    current.clear();
                }
                else if (c != '\r' && current.size() < (1u << 20))
                    current.push_back(c);
                continue;
            }
            // Sin datos: si el hijo ya terminó, una última lectura recoge lo que escribió justo antes de salir.
            if (finalPass)
                break;
            finalPass = !process_.isRunning();
            if (!finalPass)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!current.empty())
            push(std::move(current));
        std::lock_guard lock(mutex_);
        eof_ = true;
        cv_.notify_all();
    }

    juce::ChildProcess process_;
    std::thread reader_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::string> lines_;
    bool eof_ = false;
    bool started_ = false;
};

struct Item
{
    fs::path path;
    PluginFormatId format = PluginFormatId::Vst3;
    FileSignature signature;
};

struct Event
{
    enum class Kind
    {
        Total,
        Begin,
        Described,
        Failed,
        Finished
    };

    Kind kind = Kind::Finished;
    fs::path file;
    FileSignature signature;
    std::vector<PluginDescription> descriptions;
    ScanFailure failure = ScanFailure::LoadError;
    bool blacklist = false;
    bool cancelled = false;
    int total = 0;
    int alreadyDone = 0;
    int cachedPlugins = 0;
    bool purge = false; ///< WS-089: rescanAll por carpetas; `keepKeys` = todo lo encontrado
    std::vector<std::string> keepKeys;
};

class ScannerImpl final : public PluginScanner
{
public:
    ScannerImpl(CatalogImpl& catalog, ScannerOptions options) : catalog_(catalog), options_(std::move(options))
    {
        if (options_.workerExecutable.empty())
            options_.workerExecutable = fromUtf8(
                juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName().toStdString());
        defaultFormats_ = options_.formats.empty();
        if (defaultFormats_)
            options_.formats = builtInFormats();
    }

    /// Crear el formato no carga ningún plugin: solo se le pregunta por sus carpetas estándar.
    static std::vector<ScannerFormatSpec> builtInFormats()
    {
        std::vector<ScannerFormatSpec> result;
        for (const auto& format : createBuiltInPluginFormats())
            result.push_back({format->id(), format->defaultSearchPaths()});
        return result;
    }

    std::vector<ScanRoot> searchRoots() const override
    {
        // Con los formatos integrados se consulta de nuevo (CLAP_PATH puede haber cambiado); el escaneo en curso
        // usa su propia copia, así que no se toca options_ desde aquí.
        const auto specs = defaultFormats_ ? builtInFormats() : options_.formats;
        std::vector<ScanRoot> roots;
        for (const auto& spec : specs)
            for (const auto& path : spec.searchPaths)
                roots.push_back({spec.id, toUtf8(path)});
        return roots;
    }

    ~ScannerImpl() override
    {
        cancel_ = true;
        if (thread_.joinable())
            thread_.join();
    }

    bool start(const ScanRequest& request, ScanListener& listener) override
    {
        if (running_.load())
            return false;
        if (thread_.joinable())
            thread_.join();
        {
            std::lock_guard lock(mutex_);
            events_.clear();
        }
        listener_ = &listener;
        cancel_ = false;
        progress_ = {};
        found_ = 0;
        fromCache_ = 0;
        failures_.clear();
        purge_ = false;
        purgeKeys_.clear();
        purgeFormats_ = request.formats;
        if (defaultFormats_)
            options_.formats = builtInFormats(); // WS-089: CLAP_PATH y similares al día en cada escaneo
        lastSave_ = Clock::now();
        running_ = true;
        thread_ = std::thread([this, request, cache = catalog_.cacheSnapshot(), black = catalog_.blacklistSnapshot()]
                              { run(request, cache, black); });
        return true;
    }

    void cancel() override
    {
        cancel_ = true;
    }

    bool isRunning() const override
    {
        return running_.load();
    }

    void pump() override
    {
        std::deque<Event> batch;
        {
            std::lock_guard lock(mutex_);
            batch.swap(events_);
        }
        if (batch.empty())
            return;

        bool progressChanged = false;
        bool finished = false;
        bool cancelled = false;
        for (auto& event : batch)
        {
            switch (event.kind)
            {
            case Event::Kind::Total:
                progress_.filesTotal = event.total;
                progress_.filesDone = event.alreadyDone;
                found_ += event.cachedPlugins;
                fromCache_ += event.cachedPlugins;
                if (event.purge)
                {
                    purge_ = true;
                    purgeKeys_.insert(event.keepKeys.begin(), event.keepKeys.end());
                }
                progressChanged = true;
                break;
            case Event::Kind::Begin:
                progress_.currentFile = toUtf8(event.file);
                progressChanged = true;
                break;
            case Event::Kind::Described:
                if (event.descriptions.empty())
                    failures_.emplace_back(event.file, ScanFailure::NotAPlugin);
                found_ += static_cast<int>(event.descriptions.size());
                catalog_.store(event.file, event.signature, std::move(event.descriptions));
                ++progress_.filesDone;
                progressChanged = true;
                break;
            case Event::Kind::Failed:
                failures_.emplace_back(event.file, event.failure);
                if (event.blacklist)
                    catalog_.blacklist(event.file, event.failure);
                ++progress_.filesDone;
                progressChanged = true;
                break;
            case Event::Kind::Finished:
                finished = true;
                cancelled = event.cancelled;
                break;
            }
        }

        // Guardado periódico: si la app muere a mitad de un escaneo largo no se pierde todo lo descrito.
        if (!finished && catalog_.dirty() && Clock::now() - lastSave_ >= kCatalogSaveInterval)
        {
            catalog_.save();
            lastSave_ = Clock::now();
        }
        if (progressChanged && listener_ != nullptr)
            listener_->onScanProgress(progress_);
        if (finished)
            finish(cancelled);
    }

private:
    void finish(bool cancelled)
    {
        if (!cancelled)
        {
            catalog_.pruneMissingFiles();
            if (purge_) // WS-089: "Volver a escanear todo" reconstruye el catálogo con lo que hay en las carpetas
            {
                catalog_.purgeOutside(purgeKeys_, purgeFormats_);
                catalog_.pruneBlacklistMissing();
            }
        }
        catalog_.save();

        ScanSummary summary;
        summary.found = found_;
        summary.fromCache = fromCache_;
        summary.failures = failures_;
        summary.cancelled = cancelled;
        progress_.currentFile.clear();
        running_ = false; // antes de avisar: el listener puede lanzar otro escaneo desde onScanFinished
        if (listener_ != nullptr)
            listener_->onScanFinished(summary);
    }

    // --- hilo de segundo plano ------------------------------------------------------------------------------

    void post(Event event)
    {
        std::lock_guard lock(mutex_);
        events_.push_back(std::move(event));
    }

    void postFailure(const Item& item, ScanFailure failure, bool blacklist)
    {
        Event event;
        event.kind = Event::Kind::Failed;
        event.file = item.path;
        event.failure = failure;
        event.blacklist = blacklist;
        post(std::move(event));
    }

    void run(const ScanRequest& request, const std::unordered_map<std::string, CacheInfo>& cache,
             const std::unordered_set<std::string>& black)
    {
        bool interrupted = false;
        try
        {
            scan(request, cache, black);
        }
        catch (const std::exception& error)
        {
            // Un fallo inesperado no debe dejar al motor esperando un Finished que no llega (WS-193: y no se calla).
            interrupted = true;
            std::fprintf(stderr, "[motor] El escaneo de plugins se interrumpió por un error inesperado (%s)\n",
                         error.what());
        }
        catch (...)
        {
            interrupted = true;
            std::fprintf(stderr, "[motor] El escaneo de plugins se interrumpió por un error inesperado\n");
        }
        Event done;
        done.kind = Event::Kind::Finished;
        // Interrumpido = el resumen sale como cancelado: no se poda ni se purga el catálogo con un escaneo a medias.
        done.cancelled = cancel_.load() || interrupted;
        post(std::move(done));
    }

    void scan(const ScanRequest& request, const std::unordered_map<std::string, CacheInfo>& cache,
              const std::unordered_set<std::string>& black)
    {
        const auto candidates = enumerate(request);

        std::vector<Item> toScan;
        std::vector<Item> missing;
        int alreadyDone = 0;
        int cachedPlugins = 0;
        for (auto item : candidates)
        {
            if (cancel_)
                break;
            item.signature = fileSignature(item.path);
            const auto key = pathKey(item.path);
            if (!item.signature.exists)
            {
                missing.push_back(std::move(item));
                continue;
            }
            if (black.count(key) != 0)
            {
                ++alreadyDone; // en la lista negra: no se carga, sale con unblacklist()
                continue;
            }
            if (!request.rescanAll)
            {
                const auto it = cache.find(key);
                if (it != cache.end() && it->second.signature == item.signature)
                {
                    ++alreadyDone;
                    cachedPlugins += it->second.plugins;
                    continue;
                }
            }
            toScan.push_back(std::move(item));
        }

        Event total;
        total.kind = Event::Kind::Total;
        total.total = static_cast<int>(candidates.size());
        total.alreadyDone = alreadyDone;
        total.cachedPlugins = cachedPlugins;
        if (request.rescanAll && request.onlyFiles.empty() && !cancel_)
        {
            total.purge = true;
            for (const auto& item : candidates)
                total.keepKeys.push_back(pathKey(item.path));
        }
        post(std::move(total));

        for (const auto& item : missing)
            postFailure(item, ScanFailure::LoadError, false);
        runWorkers(std::move(toScan));
    }

    void collect(const fs::path& entry, const std::string& extension, int depth,
                 const std::function<void(const fs::path&)>& add)
    {
        std::error_code ec;
        const auto status = fs::status(entry, ec);
        if (ec || !fs::exists(status))
            return;
        if (hasExtension(entry, extension))
        {
            add(entry); // archivo o bundle; no se entra en un bundle
            return;
        }
        if (!fs::is_directory(status) || depth > kMaxFolderDepth)
            return;
        fs::directory_iterator it(entry, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && !cancel_ && it != fs::directory_iterator(); it.increment(ec))
        {
            std::error_code entryError;
            const auto& child = it->path();
            if (hasExtension(child, extension))
                add(child);
            else if (it->is_directory(entryError) && !it->is_symlink(entryError))
                collect(child, extension, depth + 1, add);
        }
    }

    std::vector<Item> enumerate(const ScanRequest& request)
    {
        std::vector<Item> items;
        std::unordered_set<std::string> seen;
        const auto wanted = [&](PluginFormatId format)
        {
            return request.formats.empty() ||
                   std::find(request.formats.begin(), request.formats.end(), format) != request.formats.end();
        };
        const auto add = [&](PluginFormatId format, const fs::path& path)
        {
            if (seen.insert(pathKey(path)).second)
                items.push_back({path, format, {}});
        };

        if (!request.onlyFiles.empty())
        {
            for (const auto& file : request.onlyFiles)
                if (const auto format = formatForFile(file); format && wanted(*format))
                    add(*format, file);
            return items;
        }

        for (const auto& spec : options_.formats)
        {
            const auto extension = extensionFor(spec.id);
            if (extension.empty() || !wanted(spec.id))
                continue;
            std::vector<fs::path> roots = spec.searchPaths;
            roots.insert(roots.end(), request.extraPaths.begin(), request.extraPaths.end());
            for (const auto& root : roots)
                collect(root, extension, 0, [&](const fs::path& path) { add(spec.id, path); });
        }
        return items;
    }

    fs::path writeList(const std::vector<Item>& items)
    {
        std::random_device device;
        const auto path = scratchDirectory() / ("backlinedsp-scan-" + std::to_string(device()) + ".txt");
        std::string text;
        for (const auto& item : items)
            text += std::string(toString(item.format)) + "\t" + toUtf8(item.path) + "\n";
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
        return path;
    }

    /// Lanza el hijo con los archivos pendientes; si muere o se cuelga, culpa al archivo en curso y lo relanza con el
    /// resto. Cada vuelta resuelve al menos un archivo, así que termina.
    void runWorkers(std::vector<Item> remaining)
    {
        while (!remaining.empty() && !cancel_)
        {
            const auto listFile = writeList(remaining);
            std::vector<std::string> args{toUtf8(options_.workerExecutable)};
            args.insert(args.end(), options_.workerArgs.begin(), options_.workerArgs.end());
            args.push_back("--scan-list=" + toUtf8(listFile));

            std::vector<bool> resolved(remaining.size(), false);
            bool ready = false;
            bool done = false;
            bool timedOut = false;
            bool cancelled = false;
            int current = -1;
            {
                ChildRun child;
                if (!child.start(args))
                {
                    for (const auto& item : remaining)
                        postFailure(item, ScanFailure::LoadError, false);
                    std::error_code ec;
                    fs::remove(listFile, ec);
                    return;
                }
                auto deadline = Clock::now() + options_.fileTimeout;
                std::string line;
                for (bool running = true; running;)
                {
                    switch (child.next(line, deadline, cancel_))
                    {
                    case ChildRun::Wait::Line:
                        if (handleLine(line, remaining, resolved, ready, done, current))
                            deadline = Clock::now() + options_.fileTimeout;
                        break;
                    case ChildRun::Wait::Eof:
                        running = false;
                        break;
                    case ChildRun::Wait::Timeout:
                        timedOut = true;
                        running = false;
                        break;
                    case ChildRun::Wait::Cancelled:
                        cancelled = true;
                        running = false;
                        break;
                    }
                }
                child.stop();
            }
            std::error_code ec;
            fs::remove(listFile, ec);
            if (cancelled)
                return; // cancelar no es culpa de ningún plugin

            if (!done)
            {
                if (!ready || (timedOut && current < 0))
                {
                    // El hijo no llegó a arrancar o se colgó sin cargar nada: no hay a quién culpar, así que se
                    // abandona el resto en vez de vaciar el catálogo por un ejecutable roto.
                    failUnresolved(remaining, resolved, ScanFailure::LoadError);
                    return;
                }
                if (current >= 0)
                {
                    const auto index = static_cast<std::size_t>(current);
                    postFailure(remaining[index], timedOut ? ScanFailure::TimedOut : ScanFailure::Crashed, true);
                    resolved[index] = true;
                }
            }

            std::vector<Item> next;
            for (std::size_t i = 0; i < remaining.size(); ++i)
                if (!resolved[i])
                    next.push_back(std::move(remaining[i]));
            if (next.size() == remaining.size())
            {
                // Terminó sin resolver nada: evita relanzar para siempre.
                for (const auto& item : next)
                    postFailure(item, ScanFailure::LoadError, false);
                return;
            }
            remaining = std::move(next);
        }
    }

    void failUnresolved(const std::vector<Item>& items, const std::vector<bool>& resolved, ScanFailure failure)
    {
        for (std::size_t i = 0; i < items.size(); ++i)
            if (!resolved[i])
                postFailure(items[i], failure, false);
    }

    /// Interpreta una línea del hijo. true si es un mensaje del protocolo (reinicia el plazo del archivo).
    bool handleLine(const std::string& line, const std::vector<Item>& items, std::vector<bool>& resolved, bool& ready,
                    bool& done, int& current)
    {
        if (line.compare(0, kLinePrefix.size(), kLinePrefix) != 0)
            return false; // basura que un plugin escribió en stdout
        const auto message = json::parse(line.substr(kLinePrefix.size()), nullptr, false);
        if (!message.is_object())
            return false;

        const auto indexOf = [&](const char* key) -> std::optional<std::size_t>
        {
            const auto it = message.find(key);
            if (it == message.end() || !it->is_number_integer())
                return std::nullopt;
            const auto value = it->get<long long>();
            if (value < 0 || static_cast<std::size_t>(value) >= items.size())
                return std::nullopt;
            return static_cast<std::size_t>(value);
        };

        if (message.contains("ready"))
        {
            ready = true;
            return true;
        }
        if (message.contains("done"))
        {
            done = true;
            return true;
        }
        if (const auto index = indexOf("begin"))
        {
            current = static_cast<int>(*index);
            Event event;
            event.kind = Event::Kind::Begin;
            event.file = items[*index].path;
            post(std::move(event));
            return true;
        }
        if (const auto index = indexOf("file"); index && !resolved[*index])
        {
            resolved[*index] = true;
            current = -1;
            const auto& item = items[*index];
            if (message.contains("descriptions") && message["descriptions"].is_array())
            {
                Event event;
                event.kind = Event::Kind::Described;
                event.file = item.path;
                event.signature = item.signature;
                for (const auto& entry : message["descriptions"])
                {
                    auto description = descriptionFromJson(entry);
                    if (!description)
                        continue;
                    description->absolutePath = toUtf8(item.path);
                    description->fileSize = item.signature.size;
                    description->fileModifiedUnixMs = item.signature.modifiedMs;
                    event.descriptions.push_back(std::move(*description));
                }
                post(std::move(event));
            }
            else
            {
                // Un "failure" que no es texto (número, lista...) no lanza: se trata como motivo desconocido, es decir,
                // fallo de carga de ese archivo; el escaneo sigue con los demás (WS-193).
                const auto failureIt = message.find("failure");
                const auto failure =
                    parseFailure(failureIt != message.end() && failureIt->is_string() ? failureIt->get<std::string>()
                                                                                      : std::string{});
                if (failure == ScanFailure::NotAPlugin)
                {
                    Event event; // se cachea como "sin plugins" para no volver a cargarlo en el próximo escaneo
                    event.kind = Event::Kind::Described;
                    event.file = item.path;
                    event.signature = item.signature;
                    post(std::move(event));
                }
                else
                    postFailure(item, ScanFailure::LoadError, false);
            }
            return true;
        }
        return false;
    }

    CatalogImpl& catalog_;
    ScannerOptions options_;
    ScanListener* listener_ = nullptr;

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
    std::mutex mutex_;
    std::deque<Event> events_;

    // Estado del escaneo en curso: solo se toca en main (start/pump).
    ScanProgress progress_;
    bool defaultFormats_ = false;
    bool purge_ = false; ///< WS-089
    std::unordered_set<std::string> purgeKeys_;
    std::vector<PluginFormatId> purgeFormats_;
    int found_ = 0;
    int fromCache_ = 0;
    std::vector<std::pair<fs::path, ScanFailure>> failures_;
    Clock::time_point lastSave_ = Clock::now();
};
} // namespace

std::unique_ptr<PluginScanner> createScannerWith(PluginCatalog& catalog, ScannerOptions options)
{
    auto* impl = dynamic_cast<CatalogImpl*>(&catalog);
    if (impl == nullptr)
        return nullptr;
    return std::make_unique<ScannerImpl>(*impl, std::move(options));
}
} // namespace backlinedsp::scan_detail

namespace backlinedsp
{
std::unique_ptr<PluginScanner> createPluginScanner(PluginCatalog& catalog)
{
    return scan_detail::createScannerWith(catalog, {});
}
} // namespace backlinedsp
