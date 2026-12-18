// Orquestador del rol motor (WS-017): sesión + límites + autosave + servidor del protocolo. Ver Engine.h.

#include "backlinedsp/engine/Engine.h"

#include "audio/SystemAudioWarmUp.h"             // WS-241
#include "backlinedsp/audio/UrgentPanic.h"       // WS-179 (c)
#include "backlinedsp/edition/EngineExtension.h" // WS-260 (e2)
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/edition/ModuleRegistry.h"
#include "backlinedsp/plugins/PluginScanner.h"
#include "backlinedsp/protocol/DataMigration.h" // WS-230 (b)
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/Autosave.h"
#include "backlinedsp/session/RecentSessions.h" // WS-249 (a)
#include "backlinedsp/session/SessionIo.h"
#include "control/ControlService.h"
#include "engine/AudioCommands.h"     // WS-022
#include "engine/AudioHost.h"         // WS-056
#include "engine/DiagnosticsReport.h" // WS-051
#include "engine/InputListenHolds.h"  // WS-219 (b2)
#include "engine/LiveDirtyWatch.h"    // WS-249 (a)
#include "engine/NetworkInfo.h"       // WS-037
#include "engine/RfxCommands.h"       // WS-038
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"
#include "engine/StateDocument.h"
#include "engine/StatePublisher.h"          // WS-107
#include "engine/SystemProcess.h"           // WS-198 (b): vigilante y lanzador del sistema
#include "engine/UiSupervisor.h"            // WS-198
#include "engine/UrgentPanicConfirmation.h" // WS-264 (b)
#include "protocol/EngineTexts.h"           // WS-334
#include "protocol/Env.h"                   // WS-230 (b)
#include "session/AtomicFile.h"             // WS-051: diagnostics.save
#include "session/RenameRetry.h"            // WS-365
#include "system/ProcessSampler.h"          // WS-159

#include <juce_core/juce_core.h> // WS-051: SystemStats (SO, CPU, nombre del equipo)
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <bit> // WS-260 (e4): comparación exacta de los valores de un recall ajustado
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <exception> // WS-264 (b)
#include <fstream>
#include <functional> // WS-273: notifyObservers sin plantilla
#include <limits>
#include <map> // WS-264 (b)
#include <mutex>
#include <random>
#include <sstream>
#include <string> // WS-264 (b)
#include <type_traits>
#include <utility>
#include <variant>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;

/// WS-260 (e2): ¿es `first` el primer segmento del `type` de alguna orden de core (`param`, `session`, `engine`…)?
/// Se saca de `Command`, sin el marcador de ExtensionCommand, así que no hay lista que mantener a mano.
template <std::size_t... I> bool isCoreCommandNamespace(std::string_view first, std::index_sequence<I...>)
{
    bool found = false;
    (
        [&]
        {
            using Alternative = std::variant_alternative_t<I, Command>;
            if constexpr (!std::is_same_v<Alternative, ExtensionCommand>)
            {
                const std::string_view type = Alternative::type;
                if (type.substr(0, type.find('.')) == first)
                    found = true;
            }
        }(),
        ...);
    return found;
}

bool isCoreCommandNamespace(std::string_view first)
{
    return isCoreCommandNamespace(first, std::make_index_sequence<std::variant_size_v<Command>>{});
}

/// WS-265 (h3): ¿es `first` un espacio de nombres que core ya usa y que un id de módulo no puede tomar? Los de las
/// órdenes de core (`Command`), los prefijos de `kErrorCodeNames` (así un código de error nuevo queda cubierto sin
/// tocar esta lista) y los que core sólo usa en avisos, diagnósticos o en la interfaz (lista explícita; sacada de `git
/// grep -hoE '"[a-z]+\.[a-z][A-Za-z]+"' -- core/src core/ui/src` descartando nombres de archivo).
bool isReservedModuleNamespace(std::string_view first)
{
    if (isCoreCommandNamespace(first))
        return true;
    for (const auto name : kErrorCodeNames)
        if (name.substr(0, name.find('.')) == first)
            return true;
    for (const std::string_view reserved :
         {"connection", "data", "internal", "license", "limit", "module", "solo", "thumbnail"})
        if (first == reserved)
            return true;
    return false;
}

/// WS-238: esquema que declara un archivo SI es una sesión de BacklineDSP (raíz objeto con `format` ==
/// `kSessionFormat` y `schemaVersion` entero); 0 en cualquier otro caso. Regla común de la lectura entera y de la
/// parcial.
int sessionSchemaOf(const json& doc)
{
    if (!doc.is_object())
        return 0;
    const auto format = doc.find("format");
    const auto version = doc.find("schemaVersion");
    if (format == doc.end() || !format->is_string() || !isReadableSessionFormat(format->get<std::string>()) ||
        version == doc.end() || !version->is_number_integer())
        return 0;
    if (version->is_number_unsigned()) // los enteros sin signo >= 2^63 no caben en int64: se saturan igual que en el
                                       // sondeo
        return version->get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<int>::max())
                   ? std::numeric_limits<int>::max()
                   : static_cast<int>(version->get<std::uint64_t>());
    const auto value = version->get<std::int64_t>();
    return value > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max()
                                                   : static_cast<int>(std::max<std::int64_t>(value, 0));
}

/// WS-238: analizador SAX que sólo mira las claves de profundidad 1 de la raíz (`format` y `schemaVersion`). No
/// construye el documento; lee el tramo sondeado entero (64 KiB, ~1 ms) para ver si una de las dos claves se repite.
/// SÓLO decide el caso positivo (`format` correcto y `schemaVersion` entero, sin claves repetidas vistas hasta ese
/// punto); ante cualquier otra cosa (`format` ajeno, `schemaVersion` no entero, clave repetida, raíz que no es objeto,
/// raíz cerrada sin las dos claves) se detiene SIN decidir y quien llama recurre a la lectura entera, que es la
/// referencia (coincide con el cargador).
struct SessionProbe final : nlohmann::json_sax<json>
{
    bool decided = false; // positivo: ya se sabe el esquema (`result`)
    int result = 0;

    bool null() override
    {
        return value(false, false);
    }
    bool boolean(bool) override
    {
        return value(false, false);
    }
    bool number_integer(number_integer_t v) override
    {
        return value(true, true, v);
    }
    bool number_unsigned(number_unsigned_t v) override
    {
        return value(true, true,
                     v > static_cast<number_unsigned_t>(std::numeric_limits<std::int64_t>::max())
                         ? std::numeric_limits<std::int64_t>::max()
                         : static_cast<std::int64_t>(v));
    }
    bool number_float(number_float_t, const string_t&) override
    {
        return value(true, false);
    }
    bool string(string_t& v) override
    {
        return value(false, false, 0, &v);
    }
    bool binary(binary_t&) override
    {
        return value(false, false);
    }
    bool start_object(std::size_t) override
    {
        if (depth_ == 0)
        {
            ++depth_;
            return true;
        }
        const bool keep = value(false, false);
        ++depth_;
        return keep;
    }
    bool key(string_t& k) override
    {
        key_ = depth_ == 1 ? k : std::string();
        if (key_ == "format" || key_ == "schemaVersion")
        {
            bool& seen = key_ == "format" ? formatSeen_ : schemaSeen_;
            if (seen)
            {
                decided = false; // clave repetida (aunque sea tras decidir): ambiguo, a la lectura entera
                return false;
            }
            seen = true;
        }
        return true;
    }
    bool end_object() override
    {
        if (--depth_ == 0) // la raíz se cerró (con las dos claves decididas o sin ellas)
            return false;
        return true;
    }
    bool start_array(std::size_t) override
    {
        if (depth_ == 0)
            return false; // la raíz no es un objeto: a la lectura entera
        const bool keep = value(false, false);
        ++depth_;
        return keep;
    }
    bool end_array() override
    {
        --depth_;
        return true;
    }
    bool parse_error(std::size_t, const std::string&, const json::exception&) override
    {
        return false;
    }

private:
    /// Decide el caso positivo y SIGUE leyendo el tramo sondeado para ver si alguna de las dos claves se repite
    /// después.
    void finish(int schema)
    {
        decided = true;
        result = schema;
    }

    /// Un valor: si es de la raíz y su clave es una de las dos, se anota.
    bool value(bool isNumber, bool isInteger, std::int64_t integer = 0, const std::string* text = nullptr)
    {
        if (depth_ == 0)
            return false; // la raíz no es un objeto: a la lectura entera
        if (depth_ != 1 || decided)
            return true;
        if (key_ == "format")
        {
            if (text == nullptr || !isReadableSessionFormat(*text))
                return false; // `format` ajeno: a la lectura entera
            formatOk_ = true;
        }
        else if (key_ == "schemaVersion")
        {
            if (!isNumber || !isInteger)
                return false; // no entero: a la lectura entera
            schema_ = integer;
            haveSchema_ = true;
        }
        key_.clear();
        if (formatOk_ && haveSchema_)
            finish(schema_ > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max()
                                                             : static_cast<int>(std::max<std::int64_t>(schema_, 0)));
        return true;
    }

    int depth_ = 0;
    std::string key_;
    bool formatSeen_ = false;
    bool schemaSeen_ = false;
    bool formatOk_ = false;
    bool haveSchema_ = false;
    std::int64_t schema_ = 0;
};

std::string randomHex(std::size_t bytes)
{
    // random_device es criptográfico en MSVC (rand_s), libstdc++ (getrandom) y libc++ (arc4random).
    std::random_device device;
    std::string text;
    char buffer[3];
    for (std::size_t i = 0; i < bytes; ++i)
    {
        std::snprintf(buffer, sizeof(buffer), "%02x", static_cast<unsigned>(device() & 0xFFu));
        text += buffer;
    }
    return text;
}

// --- WS-110 ---
/// 32 caracteres hexadecimales en minúscula, como los que genera randomHex(16).
bool isValidToken(const std::string& token)
{
    const auto isHex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    return token.size() == 32 && std::all_of(token.begin(), token.end(), isHex);
}
// --- fin WS-110 ---

std::string makeUuid()
{
    auto hex = randomHex(16);
    hex[12] = '4';                                        // versión 4
    hex[16] = "89ab"[static_cast<unsigned>(hex[16]) % 4]; // variante RFC 4122
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" +
           hex.substr(20, 12);
}

std::int64_t currentPid()
{
#if defined(_WIN32)
    return static_cast<std::int64_t>(GetCurrentProcessId());
#else
    return static_cast<std::int64_t>(getpid());
#endif
}

const char* osName()
{
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

/// Descripción de plugin para el protocolo. `absolutePath` (WS-089) es la ruta real del archivo o bundle en la máquina
/// del motor y sólo se manda a la UI local (loopback); los clientes remotos no la reciben (WS-037 b). `path` sigue
/// siendo la ruta simbólica que se guarda en la sesión.
json pluginToJson(const PluginDescription& d, bool includeAbsolutePath)
{
    json result = {{"format", std::string(toString(d.ref.format))},
                   {"uid", d.ref.uid},
                   {"name", d.ref.name},
                   {"vendor", d.ref.vendor},
                   {"version", d.ref.version},
                   {"path", d.ref.path},
                   {"category", d.category},
                   {"numInputs", d.numInputs},
                   {"numOutputs", d.numOutputs},
                   {"hasEditor", d.hasEditor},
                   {"isInstrument", d.isInstrument},
                   {"acceptsMidi", d.acceptsMidi},
                   {"sidechainChannels", d.sidechainChannels},
                   {"latencySamples48k", d.latencySamples48k},
                   {"latencyVariesWithBuffer", d.latencyVariesWithBuffer}};
    if (includeAbsolutePath)
        result["absolutePath"] = d.absolutePath;
    return result;
}

const char* failureText(ScanFailure failure)
{
    switch (failure)
    {
    case ScanFailure::Crashed:
        return "crashed";
    case ScanFailure::TimedOut:
        return "timedOut";
    case ScanFailure::NotAPlugin:
        return "notAPlugin";
    case ScanFailure::LoadError:
        return "loadError";
    }
    return "loadError";
}

// --- WS-037: preferencias del motor (no van en la sesión) ---
/// `prefs.json` en la carpeta de datos del usuario: {"network": {"lan": bool}}. Ilegible o ausente = valores por
/// defecto (LAN cerrada, ADR-0003).
bool readLanPreference()
{
    std::ifstream in(userDataDirectory() / "prefs.json", std::ios::binary);
    if (!in)
        return false;
    const auto document = json::parse(in, nullptr, false);
    if (!document.is_object() || !document.contains("network") || !document["network"].is_object())
        return false;
    const auto lan = document["network"].value("lan", json(false));
    return lan.is_boolean() && lan.get<bool>();
}

void writeLanPreference(bool lan)
{
    const auto file = userDataDirectory() / "prefs.json";
    json document = json::object();
    {
        std::ifstream in(file, std::ios::binary);
        if (in)
        {
            auto previous = json::parse(in, nullptr, false);
            if (previous.is_object())
                document = std::move(previous);
            else
            {
                // WS-193: existe y no se pudo leer: antes de reescribirlo se deja una copia y se avisa. Tras esta
                // escritura el archivo ya es válido, así que no se vuelve a copiar en el mismo arranque.
                in.close();
                std::string error;
                const auto copy = session_detail::copyDamagedFile(file, error);
                if (copy.empty())
                    std::fprintf(stderr,
                                 "[motor] prefs.json estaba dañado y no se pudo guardar una copia (%s); se "
                                 "sobrescribe igualmente\n",
                                 error.c_str());
                else
                    std::fprintf(stderr,
                                 "[motor] prefs.json estaba dañado; se guarda una copia en %s antes de "
                                 "sobrescribirlo\n",
                                 copy.filename().string().c_str());
            }
        }
    }
    document["network"] = {{"lan", lan}};
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const auto temp = fs::path(file).concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << document.dump(2) << "\n";
    }
    fs::remove(file, ec);                            // en Windows rename no pisa un archivo existente
    session_detail::renameWithRetry(temp, file, ec); // WS-365
}
// --- fin WS-037 ---

DeltaOpKind opKind(const std::string& text)
{
    if (text == "add")
        return DeltaOpKind::Add;
    if (text == "remove")
        return DeltaOpKind::Remove;
    return DeltaOpKind::Replace;
}

class EngineImpl final : public Engine, public CommandHandler, public SessionSaveSource, private ScanListener
{
public:
    explicit EngineImpl(EngineOptions options) : options_(std::move(options))
    {
    }

    ~EngineImpl() override
    {
        stop();
    }

    // --- Engine ---------------------------------------------------------------------------------------------

    EngineStartResult start() override
    {
        EngineStartResult result;
        if (started_)
        {
            result.error = "El motor ya está arrancado";
            return result;
        }
        stopping_ = false; // WS-179 (c)
        // WS-179 (c) ronda 3 (R2): un UrgentPanic nuevo en cada arranque, antes del audio, el control y el servidor. Lo
        // que quedó pedido y sin confirmar en el anterior (el pedal pisado durante stop()) no fuerza el grafo nuevo; la
        // bandeja MIDI confirma en el objeto viejo lo que aún traiga marcado para él (MidiInbox::drainWithUrgency).
        urgentPanic_ = std::make_shared<UrgentPanic>();
        lock_ = tryAcquireEngineLock();
        if (!lock_)
        {
            result.error = "Ya hay un motor en marcha (engine.lock está tomado)";
            return result;
        }
        // --- WS-110: token heredado de un motor caído (lo pasa la app); si no es válido se genera uno nuevo ---
        if (isValidToken(options_.token))
            token_ = options_.token;
        else
        {
            if (!options_.token.empty())
                std::fputs(
                    "[motor] El token recibido no es válido (se esperan 32 caracteres hex): se genera uno nuevo\n",
                    stderr);
            token_ = randomHex(16);
        }
        options_.token.clear(); // no se queda en memoria más de lo necesario
        // --- fin WS-110 ---
        instanceId_ = makeUuid();
        // WS-230 (b): lo que dejó la migración de la carpeta de datos (la hizo `main` antes de crear el motor). Se lee
        // aquí, con el lock tomado, y se entrega a cada cliente que conecte.
        dataNotices_ = takeDataMigrationNotices(userDataDirectory());
        for (const auto& notice : dataNotices_)
            notify(notice); // al registro del informe de diagnóstico (aún no hay servidor ni clientes)
        autosave_ = createAutosaveService(*this, userDataDirectory() / "Autosave");
        recent_ = std::make_unique<RecentSessions>(userDataDirectory() / "recent-sessions.json"); // WS-249 (a)
        recent_->load();
        catalog_ = createPluginCatalog(userDataDirectory() / "plugins");
        try
        {
            catalog_->load(); // una caché con firma rota se descarta y vuelve a escanearse bajo demanda
        }
        catch (const std::exception&
                   error) // WS-189: load() no lanza; red de seguridad, el arranque no depende del catálogo
        {
            std::fprintf(stderr, "[motor] El catálogo de plugins no se pudo leer (%s): se ignora\n", error.what());
        }
        scanner_ = options_.scannerFactory ? options_.scannerFactory(*catalog_) : createPluginScanner(*catalog_);
        refreshScannerRoots();

        if (const auto error = openInitialSession(); !error.empty())
        {
            result.error = error;
            releaseResources();
            return result;
        }
        refreshRecentView(); // WS-249 (a)
        resolveMissingPlugins();
        startModules(); // WS-260 (e2): tras la sesión inicial y antes del audio y del servidor (sin módulos, no hace
                        // nada)
        notifyObservers("onSessionLoaded", [](EngineObserver& observer) { observer.onSessionLoaded(); }); // WS-260 (e4)
        // --- WS-056: audio real (grafo vacío ahora; plugins y dispositivo en los pump() siguientes) ---
        if (options_.audio == EngineAudioMode::Device)
            createAudioHost();
        // --- fin WS-056 ---
        control_ = std::make_unique<ControlService>(options_.midiInbox);
        // WS-179 (c): el pedal pide el pánico en el hilo *midi*, antes de abrir el dispositivo; sin audio real no hay
        // atajo (nullptr también suelta el objeto de un arranque anterior en una bandeja inyectada).
        control_->setUrgentPanic(audioHost_ ? urgentPanic_ : nullptr);
        control_->configure(session_.control);
        lastNotifiedSnapshot_ = session_.activeSnapshot;
        resetPublishedState(); // WS-107

        server_ = createProtocolServer();
        ServerConfig config;
        config.firstPort = options_.firstPort;
        config.lastPort = options_.lastPort;
        config.localToken = token_;
        config.instanceId = instanceId_;
        config.engineVersion = options_.appVersion;
        config.wakeMain = options_.wakeMain;
        for (const auto& route : extensionRoutes_) // WS-260 (e3): el hilo de red filtra por estos prefijos
            config.extensionPrefixes.push_back(route.prefix);
        // --- WS-179 (c): `panic.set {on: true}` llega al audio desde el hilo de red; main lo confirma ---
        if (audioHost_)
        {
            config.urgentPanic = [urgent = urgentPanic_] { urgent->request(); };
            config.urgentPanicDone = [urgent = urgentPanic_] { urgent->acknowledge(); };
        }
        // --- fin WS-179 (c) ---
        // --- WS-037 ---
        config.allowLan = readLanPreference();
        // Carpeta del remoto web: la opción explícita, o `remote-ui` junto al ejecutable; en un bundle de macOS el
        // ejecutable está en Contents/MacOS y el remoto viaja en Contents/Resources/remote-ui (make-dmg.sh, WS-041).
        auto uiDirectory =
            options_.remoteUiDirectory ? *options_.remoteUiDirectory : executableDirectory() / "remote-ui";
        if (!options_.remoteUiDirectory && !fs::is_directory(uiDirectory))
        {
            const auto bundled = executableDirectory() / ".." / "Resources" / "remote-ui";
            if (fs::is_directory(bundled))
                uiDirectory = fs::weakly_canonical(bundled);
        }
        if (!uiDirectory.empty())
            config.staticRoot = uiDirectory;
        network_.lan = config.allowLan;
        network_.addresses = listLanAddresses();
        // --- fin WS-037 ---
        const auto serverResult = server_->start(config, *this);
        if (!serverResult.ok)
        {
            result.error = serverResult.error;
            releaseResources();
            return result;
        }

        network_.port = serverResult.port; // WS-037
        resetPublishedState();             // WS-037: el estado inicial ya lleva `network`
        EngineDiscoveryInfo info;
        info.pid = currentPid();
        info.port = serverResult.port;
        info.httpPort = serverResult.httpPort;
        info.token = token_;
        info.instanceId = instanceId_;
        info.role = roleText(); // WS-198
        if (!writeDiscoveryFile(info))
        {
            result.error = "No se pudo escribir engine.json en " + userDataDirectory().string();
            releaseResources();
            return result;
        }

        if (options_.autosave)
            autosave_->start(options_.autosaveInterval);
        startUiSupervision(); // WS-198
        started_ = true;
        result.ok = true;
        result.port = serverResult.port;
        result.httpPort = serverResult.httpPort;
        return result;
    }

    void pump() override
    {
        if (!started_)
            return;
        // WS-264 (b, capa 3): red por etapa. Una excepción C++ de una etapa no sale de pump() (en la app terminaría el
        // proceso y cortaría el audio): se anota (`engine.internalError`), se avisa como mucho una vez por etapa cada
        // kStageNoticeWindowMs y las demás etapas de esta vuelta corren. Ver stageFailed().
        guardStage("server", [&] { server_->pump(); });
        guardStage("modules", [&] { pumpModuleTasks(); }); // WS-260 (e2): lo que los módulos encolaron con postToMain()
        guardStage("lan", [&] { applyPendingLan(); });     // WS-037
        guardStage("scanner", [&] { pumpScanner(); });
        guardStage("control", [&] { pumpControl(); });
        guardStage("audioCommands", [&] { audioCommands_.pump(); }); // WS-022: sondas de dispositivo terminadas
        guardStage("audio", [&] { pumpAudio(); });                   // WS-056
        guardStage("inputListen", [&] { expireInputListen(); });     // WS-219 (b2): tras las órdenes (y renovaciones)
        guardStage("pluginListen", [&] { expirePluginListen(); });   // WS-220 (a): ídem para «Escuchar sin plugin»
        guardStage("uiSupervision", [&] { pumpUiSupervision(); });   // WS-198
        guardStage("housekeeping", [&] { pumpSessionHousekeeping(); }); // WS-249 (a)
        if (options_.autosave)
            guardStage("autosave", [&] { autosave_->tick(); });
    }

    // --- WS-264 (b, capa 3): red por etapa en pump() ---------------------------------------------------------------
    /// Ventana del aviso `engine.internalError`: como mucho uno por etapa en este tiempo.
    static constexpr std::uint64_t kStageNoticeWindowMs = 60'000;
    /// Entradas del informe por etapa y ventana: una etapa que falla en cada vuelta (100 veces por segundo) no echa del
    /// anillo de 50 avisos todo lo demás; las que sobran se cuentan y se anotan juntas al abrir la ventana siguiente.
    static constexpr int kStageRecordsPerWindow = 5;

    template <typename Fn> void guardStage(const char* stage, Fn&& fn)
    {
        try
        {
            fn();
        }
        catch (const std::exception& error)
        {
            stageFailed(stage, error.what());
        }
        catch (...)
        {
            stageFailed(stage, "excepción desconocida");
        }
    }

    /// Una etapa de pump() lanzó. Al informe (`engine.internalError`, «<etapa>: <texto>», `reason` = la etapa) y una
    /// línea en stderr, hasta kStageRecordsPerWindow por ventana; a los clientes, un aviso `engine.internalError`
    /// (warning) al abrir cada ventana. La etapa de audio deja la reconciliación para la vuelta siguiente (lo hace
    /// AudioHost::pump al relanzar; catalogChanged() lo asegura). Lo que lance aquí se traga: la red nunca deja salir
    /// nada de pump() (salvo memoria agotada, que puede dejar el aviso sin dar). @thread main
    void stageFailed(const char* stage, const char* what)
    {
        try
        {
            if (audioHost_ && std::string_view(stage) == "audio")
                audioHost_->catalogChanged();
            const auto now = engineClockMs();
            auto& failures = stageFailures_[stage];
            const bool newWindow = !failures.active || now - failures.windowStartMs >= kStageNoticeWindowMs;
            if (newWindow)
            {
                if (failures.suppressed > 0)
                    recordDiagnostics("engine", NoticeLevel::Error, "engine.internalError",
                                      std::string(stage) + ": " + std::to_string(failures.suppressed) +
                                          " fallos más sin anotar en la ventana anterior",
                                      stage);
                failures = StageFailures{now, true, 0, 0};
            }
            if (failures.recorded < kStageRecordsPerWindow)
            {
                ++failures.recorded;
                recordDiagnostics("engine", NoticeLevel::Error, "engine.internalError",
                                  std::string(stage) + ": " + what, stage);
                std::fprintf(stderr, "[motor] error interno en la etapa «%s»: %s; el motor sigue\n", stage, what);
                std::fflush(stderr);
            }
            else
                ++failures.suppressed;
            if (newWindow && server_)
            {
                // WS-264 (c1): texto corto para el usuario; la etapa va en `reason` y el detalle, en el informe.
                const auto text = engine_texts::engineInternalError(); // WS-334: texto fijo con forma en los catálogos
                Notice notice{NoticeLevel::Warning, "engine.internalError", text.message};
                notice.reason = stage;
                notice.args = text.args;
                server_->sendNotice(notice);
            }
        }
        catch (...)
        {
        }
    }
    // --- fin WS-264 (b, capa 3) -------------------------------------------------------------------------------------

    bool shutdownRequested() const noexcept override
    {
        return shutdownRequested_;
    }

    void stop() override
    {
        if (!started_ && !lock_)
            return;
        if (started_)
        {
            supervisor_.onEngineStopping(); // WS-198: lo primero; ya no se relanza ni se registra nada
            stopping_ = true; // WS-179 (c): server_->stop() aún aplica los `panic.set` urgentes; nada se reabre
            if (scanner_)
                scanner_->cancel();
            if (control_)
                control_->close();
            // WS-159: el hilo del muestreador de procesos termina antes que nada más
            processSampler_->stop();
            if (audioHost_) // WS-056: callback parado y editores cerrados antes de soltar nada más
                audioHost_->shutdown();
            stopModules(); // WS-260 (e2)
            if (options_.autosave)
            {
                autosave_->stop();
                if (!keepAutosave_) // WS-236: el autoguardado final de una sesión de sólo lectura con cambios se
                                    // conserva
                    autosave_->markCleanShutdown();
            }
            audioCommands_.reset(); // WS-241: las órdenes de audio en cola se contestan antes de cerrar el servidor
            server_->stop();
            std::error_code ec;
            fs::remove(userDataDirectory() / "engine.json", ec);
        }
        started_ = false;
        releaseResources();
    }

    // --- SessionSaveSource ----------------------------------------------------------------------------------

    SessionModel copyForSave(const std::vector<PluginId>& dirtyPlugins) override
    {
        // --- WS-056: con audio real se pide getState() a las instancias de los plugins sucios ---
        if (audioHost_)
        {
            audioHost_->flushParamUpdates(session_);
            audioHost_->captureStates(session_, dirtyPlugins);
        }
        // --- fin WS-056 ---
        // Procesador nulo: los blobs de estado ya viven en el modelo; no hay getState() que pedir a los plugins.
        // WS-236: una sesión de sólo lectura lleva su condición DENTRO del autoguardado (clave reservada en la raíz,
        // escrita en el mismo archivo atómico): inseparable de él, no puede borrarse ni desparejarse.
        if (readOnly_)
        {
            auto copy = session_;
            copy.unknown = withReadOnlyMark(copy.unknown);
            return copy;
        }
        return session_;
    }

    // --- CommandHandler -------------------------------------------------------------------------------------

    std::variant<Welcome, ErrorInfo> onHello(const ClientInfo& client, const Hello& hello) override
    {
        if (!client.localUi)
        {
            int remote = 0;
            for (const auto& other : clients_)
                if (!other.localUi)
                    ++remote;
            if (const auto limit = checkCanAddRemoteClient(remote, options_.limits))
                return makeLimitError(*limit);
        }
        clients_.push_back(client);
        // --- WS-198: sólo la interfaz de escritorio local cuenta como interfaz y puede declarar su pid ---
        if (isDesktopUi(client))
        {
            const std::int64_t pid = hello.processId > 0 ? hello.processId : 0;
            const auto now = static_cast<std::int64_t>(engineClockMs());
            // un pid que el vigilante no puede seguir (ya no existe, reutilizado) no se vigila: cuenta como «sin pid»
            const bool watched = pid != 0 && watch_ && watch_->watch(pid);
            supervisor_.onDesktopConnected(client.clientId, watched ? pid : 0, now);
        }
        // --- fin WS-198 ---
        if (client.localUi && network_.lan) // WS-037: la red pudo cambiar (wifi nueva) desde el último hello
            network_.addresses = listLanAddresses();
        publishChanges(std::nullopt);

        Welcome welcome;
        welcome.engineVersion = options_.appVersion;
        welcome.product = options_.product;
        welcome.instanceId = instanceId_;
        welcome.clientId = client.clientId;
        welcome.modules = modules_.ids();
        welcome.limits = options_.limits;
        return welcome;
    }

    Pong makePong(std::uint64_t seq) override
    {
        // audioBlocks: 0 hasta que WS-010 se enchufe. WS-050: clockMs = reloj de `engine.panic.since`.
        return Pong{seq, revision_, 0, engineClockMs()};
    }

    StateFull makeStateFull() override
    {
        return StateFull{revision_, publisher_.document().dump(-1, ' ', false, json::error_handler_t::replace)};
    }

    void onCommand(const ClientInfo& client, const CommandEnvelope& envelope, ReplyFn reply) override
    {
        // WS-260 (e3): una orden de módulo va antes que cualquier otro camino
        if (const auto* extension = std::get_if<ExtensionCommand>(&envelope.command))
        {
            dispatchExtension(client, envelope, *extension, std::move(reply));
            return;
        }
        // WS-022: audio.listDevices y audio.describeDevice sólo leen (SHOW no los bloquea) y pueden responder después.
        if (audioCommands_.handle(envelope, reply))
            return;
        // --- WS-241: control.devices y control.setDevice abren CoreMIDI (listMidiInputs, MidiInput::openDevice) en
        // main: la primera vez en el proceso esperan al servidor MIDI (hasta 4,75 s). Esperan al calentamiento en
        // cola. control.devices con una lista inyectada no toca CoreMIDI: sólo espera si ya hay un calentamiento. ---
        const bool listsSystemMidi =
            std::holds_alternative<ControlDevices>(envelope.command) && !options_.midiDeviceLister;
        const bool systemMidi = std::holds_alternative<ControlSetDevice>(envelope.command) || listsSystemMidi;
        if ((std::holds_alternative<ControlDevices>(envelope.command) ||
             std::holds_alternative<ControlSetDevice>(envelope.command)) &&
            audioCommands_.holdUntilWarm(envelope, reply,
                                         systemMidi && audio_detail::systemAudioNeedsWarmUp()
                                             ? AudioCommands::WarmUp([] { audio_detail::warmUpSystemAudio(); })
                                             : AudioCommands::WarmUp{},
                                         [this, client](const CommandEnvelope& held, ReplyFn heldReply)
                                         { onCommand(client, held, std::move(heldReply)); }))
            return;
        // --- fin WS-241 ---
        // --- WS-056: audio.setDevice abre en segundo plano; el `result` llega al abrir o fallar ---
        if (audioHost_ && std::holds_alternative<AudioSetDevice>(envelope.command) &&
            !(showMode_ && isLockedByShowMode(envelope.command)))
        {
            setAudioDevice(client, envelope, std::move(reply));
            return;
        }
        // --- fin WS-056 ---
        // --- WS-086 (b): plugin.thumbnail sólo lee (SHOW no lo bloquea) y puede responder en un pump() posterior ---
        if (const auto* thumbnail = std::get_if<PluginThumbnail>(&envelope.command))
        {
            requestThumbnail(*thumbnail, envelope.requestId, std::move(reply));
            return;
        }
        // --- fin WS-086 (b) ---
        EditOutcome outcome;
        // WS-264 (a, capa 2; ronda 2, H3): exactamente un `result` por orden síncrona, también si lanza algo, y nunca
        // dos (las ramas de arriba guardan `reply` y contestan después). Fase 1, aplicar: lo que lance aquí deja la
        // orden sin aplicar o con el audio igualado al modelo (AudioHost) y contesta `internal`. Fase 2, después del
        // punto de no retorno: la orden ya está decidida; lo que lance un paso va al informe y no cambia el `result`
        // (un `ok` convertido en `internal` haría que el cliente la repitiera) ni impide los pasos siguientes.
        const Command& command = envelope.command;
        bool edited = false; // applyEdit atendió la orden: el modelo pudo cambiar
        bool threw = false;
        try
        {
            if (showMode_ && isLockedByShowMode(command))
            {
                outcome = failWith(ErrorCode::ShowLocked, engine_texts::showLocked());
            }
            else
            {
                edited = true;
                outcome = applyEdit(command, ChangeSource::Client); // WS-056: sobre copia + commit al audio
                if (!outcome.handled)
                {
                    edited = false;
                    outcome = handleEngineCommand(client, command);
                }
            }
        }
        catch (const std::exception& error)
        {
            threw = true;
            outcome = commandException(command, edited, error.what());
        }
        catch (...)
        {
            threw = true;
            outcome = commandException(command, edited, "excepción desconocida");
        }

        if (edited && !threw && outcome.ok())
        {
            afterStep(command, "markDirty",
                      [&]
                      {
                          if (outcome.modifiesSession)
                              markDirty();
                      });
            afterStep(command, "pruneGestures", [&] { pruneGestures(); });
            afterStep(command, "pruneSoloed", [&] { pruneSoloed(); });           // --- WS-025 (b) ---
            afterStep(command, "pruneInputListen", [&] { pruneInputListen(); }); // WS-219 (b2): canal borrado
            afterStep(command, "prunePluginListen",
                      [&]
                      {
                          // WS-220 (a): un plugin que cambia de canal deja de escucharse; uno borrado (o su canal),
                          // también
                          if (const auto* moved = std::get_if<PluginMove>(&command))
                              pluginHolds_.dropKey(moved->nodeId);
                          prunePluginListen();
                      });
            if (std::holds_alternative<ListenSet>(command) || std::holds_alternative<ListenClear>(command))
                afterStep(command, "syncListenToAudio", [&] { syncListenToAudio(); }); // WS-252 (b)
        }
        if (!threw && !outcome.ok() && outcome.error && !isDiagnosticsCommand(command)) // WS-051
            afterStep(command, "recordDiagnostics",
                      [&]
                      {
                          recordDiagnostics("command", NoticeLevel::Error, std::string(toString(outcome.error->code)),
                                            commandType(command) + ": " + outcome.error->message);
                      });
        afterStep(command, "noticeRetiredChainOutGain", [&] { noticeRetiredChainOutGain(command); }); // WS-215
        afterStep(command, "afterModelChange", [&] { afterModelChange(); });
        afterStep(command, "publishChanges",
                  [&] { publishChanges(DeltaCause{client.clientId, envelope.requestId, {}}); });

        Result result;
        result.requestId = envelope.requestId;
        result.ok = outcome.ok();
        result.revision = revision_;
        result.error = outcome.error;
        result.data = outcome.data;
        reply(std::move(result));
    }

    void onDisconnected(const ClientInfo& client, bool saidBye) override
    {
        if (isDesktopUi(client)) // WS-198: la despedida decide si la caída posterior del proceso se relanza
            supervisor_.onDesktopDisconnected(client.clientId, saidBye, static_cast<std::int64_t>(engineClockMs()));
        std::erase_if(clients_, [&](const ClientInfo& other) { return other.clientId == client.clientId; });
        std::erase_if(gestures_, [&](const auto& entry) { return entry.second == client.clientId; });
        listenHolds_.dropClient(client.clientId); // WS-219 (b2): un cliente caído no deja el canal en crudo
        syncInputListen();
        pluginHolds_.dropClient(client.clientId); // WS-220 (a): ni el plugin en bypass
        syncPluginListen();
        publishChanges(std::nullopt);
    }

private:
    // --- escáner de plugins (WS-013) --------------------------------------------------------------------------

    std::string catalogJson(bool includeAbsolutePath) const
    {
        json plugins = json::array();
        if (catalog_)
            for (const auto& description : catalog_->all())
            {
                auto item = pluginToJson(description, includeAbsolutePath);
                // WS-086 (b): la última miniatura vista de ese tipo (null si no hay o sin audio real)
                item["thumbnail"] = nullptr;
                if (audioHost_)
                    if (const auto meta = audioHost_->catalogThumbnail(description.ref.format, description.ref.uid))
                        item["thumbnail"] = {
                            {"revision", meta->revision}, {"width", meta->width}, {"height", meta->height}};
                plugins.push_back(std::move(item));
            }
        return json{{"plugins", plugins}}.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    /// `state.full.scanner.roots` (WS-089): las carpetas estándar reales de cada formato en esta máquina.
    void refreshScannerRoots()
    {
        json roots = json::array();
        if (scanner_)
            for (const auto& root : scanner_->searchRoots())
                roots.push_back({{"format", std::string(toString(root.format))}, {"path", root.path}});
        if (roots != scannerState_.roots)
        {
            scannerState_.roots = std::move(roots);
            scannerDirty_ = true;
        }
    }

    EditOutcome startScan(const ScanRequest& request)
    {
        if (!scanner_ || !scanner_->start(request, *this))
            return failWith(ErrorCode::EngineBusy, engine_texts::engineBusyScanRunning());
        scannerState_.running = true;
        scannerState_.filesDone = 0;
        scannerState_.filesTotal = 0;
        scannerState_.currentFile.clear();
        return {};
    }

    /// Entrega los avisos del escáner y publica el progreso como mucho ~10 veces por segundo.
    void pumpScanner()
    {
        if (!scanner_)
            return;
        scanner_->pump();
        if (!scannerDirty_)
            return;
        const auto now = std::chrono::steady_clock::now();
        if (scannerState_.running && now - lastScannerPublish_ < std::chrono::milliseconds(100))
            return;
        lastScannerPublish_ = now;
        scannerDirty_ = false;
        publishChanges(std::nullopt);
    }

    void onScanProgress(const ScanProgress& progress) override
    {
        scannerState_.filesDone = progress.filesDone;
        scannerState_.filesTotal = progress.filesTotal;
        scannerState_.currentFile = progress.currentFile;
        scannerDirty_ = true;
    }

    void onScanFinished(const ScanSummary& summary) override
    {
        json failures = json::array();
        for (const auto& [file, failure] : summary.failures)
        {
            const auto utf8 = file.generic_u8string();
            failures.push_back({{"file", std::string(utf8.begin(), utf8.end())}, {"reason", failureText(failure)}});
        }
        scannerState_.running = false;
        scannerState_.currentFile.clear();
        scannerState_.lastSummary = {{"found", summary.found},
                                     {"fromCache", summary.fromCache},
                                     {"failures", failures},
                                     {"cancelled", summary.cancelled}};
        resolveMissingPlugins();
        if (audioHost_) // WS-056
            audioHost_->catalogChanged();
        refreshScannerRoots();
        scannerDirty_ = true;
    }

    /// Marca `missing` en los plugins de la sesión que el catálogo no conoce (sin cargar nada). Con el catálogo vacío
    /// (aún sin escanear) no se marca ninguno: no se sabe si faltan.
    void resolveMissingPlugins()
    {
        if (!catalog_ || catalog_->all().empty())
            return;
        for (auto& plugin : session_.plugins)
        {
            const bool missing = !catalog_->find(plugin.ref.format, plugin.ref.uid).has_value();
            // --- WS-025 (b) --- aviso al pasar a "falta" (al cargar la sesión o tras un escaneo)
            if (missing && !plugin.missing && server_)
            {
                // WS-334: el mismo nombre y formato en el texto y en `args`; sin nombre ni uid no hay forma que
                // componer.
                const auto& shown = plugin.ref.name.empty() ? plugin.ref.uid : plugin.ref.name;
                const auto text = engine_texts::sessionPluginMissing(shown, toString(plugin.ref.format));
                Notice missingNotice{NoticeLevel::Warning, "session.pluginMissing", text.message};
                missingNotice.nodeId = plugin.id; // WS-257
                missingNotice.args = text.args;
                notify(std::move(missingNotice));
            }
            // --- fin WS-025 (b) ---
            plugin.missing = missing;
        }
    }

    // --- sesión ---------------------------------------------------------------------------------------------

    /// WS-348: el nombre que `session.new` pide para la sesión sin guardar. Recorta espacios, cambia los caracteres de
    /// control por espacios y corta en 200 bytes sin partir un carácter UTF-8; vacío = «Sin título».
    static std::string sanitizedSessionName(const std::string& requested)
    {
        std::string text = requested;
        for (auto& c : text)
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
                c = ' ';
        constexpr std::size_t kMaxBytes = 200;
        if (text.size() > kMaxBytes)
        {
            std::size_t cut = kMaxBytes;
            while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
                --cut;
            text.resize(cut);
        }
        const auto first = text.find_first_not_of(' ');
        if (first == std::string::npos)
            return "Sin título";
        const auto last = text.find_last_not_of(' ');
        return text.substr(first, last - first + 1);
    }

    SessionModel newSession(const std::string& name = {}) const
    {
        SessionModel model;
        model.id = makeUuid();
        model.name = name.empty() ? std::string("Sin título") : name;
        model.savedWith = {options_.product, options_.appVersion, osName()};
        return model;
    }

    /// WS-249 (a): abre `file` como sesión de arranque. false si no se pudo leer (el motivo, en `reason`); en ese caso
    /// no toca nada.
    bool openStartupFile(const fs::path& file, engine_texts::Cause& reason)
    {
        auto loaded = loadSessionFile(file);
        if (!loaded.session)
        {
            reason = firstIssueCause(loaded);
            return false;
        }
        loadChangesFile_ = rewriteWouldChange(file, *loaded.session); // WS-233
        session_ = std::move(*loaded.session);
        unsavedName_.clear(); // WS-348
        readOnly_ = loaded.readOnly;
        adoptSessionPath(file, loaded.importedLegacyFormat);  // WS-230 (b)
        eraseReadOnlyMark(session_.unknown);                  // WS-236 (H5)
        takeBaseline();                                       // WS-233
        readOnlySchema_ = readOnly_ ? schemaOfFile(file) : 0; // WS-236
        autosave_->setOriginalFile(sessionPath_);
        reportLoadIssues(loaded); // WS-188
        recordRecent();           // WS-249 (a)
        return true;
    }

    /// WS-249 (a): la sesión de arranque no se pudo abrir: sesión vacía y un aviso que dice cuál falló. El arranque
    /// del motor no se detiene (antes un archivo ilegible impedía arrancar y «Reintentar» repetía el fallo).
    void startEmptyAfterFailure(const fs::path& file, const engine_texts::Cause& reason)
    {
        session_ = newSession();
        ++loadId_;
        loadNotices_.clear();
        // WS-334 (2a3): la ruta y el motivo viajan como datos (el motivo, una causa con forma si es del motor).
        const auto text = engine_texts::sessionOpenFailedNotice(RecentSessions::toUtf8(file), reason);
        Notice notice{NoticeLevel::Warning, "session.openFailed", text.message, loadId_};
        notice.args = text.args;
        loadNotices_.push_back(notice);
        notify(notice);
    }

    std::string openInitialSession()
    {
        engine_texts::Cause reason;
        if (!options_.sessionFile.empty())
        {
            if (!openStartupFile(options_.sessionFile, reason))
                startEmptyAfterFailure(options_.sessionFile, reason);
            return {};
        }
        if (options_.recoverAutosave && options_.autosave)
        {
            if (const auto candidate = autosave_->findRecovery())
            {
                auto recovery = loadRecovered(*candidate); // WS-236
                auto& loaded = recovery.loaded;
                if (loaded.session)
                {
                    session_ = std::move(*loaded.session);
                    unsavedName_.clear(); // WS-348
                    // WS-230 (b): el original de un autoguardado de una versión anterior puede ser un `.wstage`.
                    adoptSessionPath(candidate->originalFile,
                                     candidate->originalFile.extension() == kLegacySessionExtension);
                    takeBaseline();          // WS-233 (dirty_ ya fuerza el guardado)
                    dirty_ = true;           // lo recuperado no está guardado a mano
                    loadChangesFile_ = true; // WS-233: lo recuperado difiere del original por definición
                    autosave_->setOriginalFile(sessionPath_);
                    reportLoadIssues(loaded); // WS-188
                    if (recovery.readOnly)    // WS-236
                        applyRecoveredReadOnly(recovery.schema);
                    recovered_ = *candidate;
                    return {};
                }
            }
        }
        // WS-249 (a, S2): sin `--session` y sin autoguardado, la primera sesión reciente que exista en el disco.
        if (options_.reopenLastSession && recent_)
            for (const auto& entry : recent_->paths())
            {
                const auto file = RecentSessions::fromUtf8(entry);
                std::error_code ec;
                if (!fs::is_regular_file(file, ec))
                    continue;
                if (!openStartupFile(file, reason))
                    startEmptyAfterFailure(file, reason);
                return {};
            }
        session_ = newSession();
        return {};
    }

    /// WS-236: lo recuperado y si venía de una sesión de sólo lectura.
    struct RecoveredLoad
    {
        SessionParseResult loaded;
        bool readOnly = false;
        int schema = 0;
    };

    /// Clave reservada de la raíz del autoguardado de una sesión de sólo lectura (ver copyForSave), y la que escribían
    /// las versiones anteriores a WS-230 (b): se lee, nunca se escribe.
    static constexpr const char* kReadOnlyKey = "x-backlinedsp-readOnly";
    static constexpr const char* kLegacyReadOnlyKey = "x-workstage-readOnly";

    /// WS-230 (b): fija la ruta de la sesión que se acaba de abrir de `file`. Una sesión con el formato antiguo
    /// (`workstage.session`) es una IMPORTACIÓN: `importedFrom_` recuerda el original, que nunca se toca, y la ruta de
    /// guardado pasa a ser el mismo nombre con `.backline` (o `<nombre> (importada).backline` si ya existe otro).
    void adoptSessionPath(const fs::path& file, bool legacy)
    {
        importedFrom_.clear();
        sessionPath_ = file;
        if (!legacy || file.empty())
            return;
        auto target = file;
        target.replace_extension(std::string(kSessionExtension));
        std::error_code ec;
        if (!sameFile(target, file) && fs::exists(target, ec))
        {
            for (int n = 1; n < 1000; ++n)
            {
                const std::string suffix = n == 1 ? " (importada)" : " (importada " + std::to_string(n) + ")";
                auto candidate = file.parent_path() / file.stem();
                candidate += fs::path(suffix);
                candidate += fs::path(std::string(kSessionExtension));
                if (!fs::exists(candidate, ec))
                {
                    target = candidate;
                    break;
                }
            }
        }
        importedFrom_ = file;
        sessionPath_ = target;
    }

    /// WS-236: carga el autoguardado. Dos señales independientes de sólo lectura: (1) la clave reservada dentro del
    /// propio autoguardado (se quita antes de leer: no ensucia el modelo ni dispara avisos de datos ajenos) y (2) el
    /// archivo original, si existe y declara un esquema más nuevo del que esta versión entiende (aunque el autoguardado
    /// no lleve la clave: p. ej. uno de otra versión). Cualquiera de las dos deja la sesión recuperada en sólo lectura.
    RecoveredLoad loadRecovered(const RecoveryCandidate& candidate) const
    {
        RecoveredLoad out;
        std::ifstream in(candidate.autosaveFile, std::ios::binary);
        std::ostringstream bytes;
        bytes << in.rdbuf();
        auto doc = nlohmann::json::parse(bytes.str(), nullptr, false);
        const char* markKey = !doc.is_object()                   ? nullptr
                              : doc.contains(kReadOnlyKey)       ? kReadOnlyKey
                              : doc.contains(kLegacyReadOnlyKey) ? kLegacyReadOnlyKey
                                                                 : nullptr;
        if (markKey != nullptr)
        {
            // Sólo vale si declara el mismo `original` que el `.meta.json` que escribió este motor (la ruta de la
            // sesión que se recupera): una clave ajena o de fábrica con otra ruta no deja una sesión normal en sólo
            // lectura (WS-236, H5). La defensa del archivo original (abajo) no depende de ella.
            const auto& mark = doc[markKey];
            const bool declaresThisOriginal =
                mark.is_object() && mark.contains("original") && mark["original"].is_string() &&
                !candidate.originalFile.empty() &&
                sameFile(fs::path(mark["original"].get<std::string>()), candidate.originalFile);
            if (declaresThisOriginal)
            {
                out.readOnly = true;
                if (mark.contains("schemaVersion") && mark["schemaVersion"].is_number_integer())
                    out.schema = mark["schemaVersion"].get<int>();
            }
            doc.erase(kReadOnlyKey);
            doc.erase(kLegacyReadOnlyKey);
            out.loaded = parseSession(doc.dump(2));
        }
        else
            out.loaded = parseSession(bytes.str());
        if (!candidate.originalFile.empty())
            if (const int schema = schemaOfFile(candidate.originalFile); schema > kSessionSchemaVersion)
            {
                out.readOnly = true;
                out.schema = std::max(out.schema, schema);
            }
        return out;
    }

    /// WS-236: la sesión recuperada vuelve a ser de sólo lectura (`session.save` sobre su ruta original se rechaza;
    /// sólo «Guardar como») y se repite el aviso de esquema más nuevo, igual que en la carga normal.
    void applyRecoveredReadOnly(int schema)
    {
        readOnly_ = true;
        readOnlySchema_ = schema;
        preserveOriginal_ = false;
        const int shownSchema = schema > 0 ? schema : kSessionSchemaVersion + 1;
        Notice notice{NoticeLevel::Warning, "session.newerSchema", newerSchemaText(shownSchema), loadId_};
        notice.args = engine_texts::sessionNewerSchema(shownSchema, kSessionSchemaVersion).args;
        loadNotices_.push_back(notice);
        notify(notice);
    }

    /// El motivo de que una sesión no abra: el primer error (o el primer aviso). Con forma si es del motor
    /// (`session.fileUnreadable`, y desde la fase 4ab los errores del lector que llevan `args`: `{"code", "args"}` con
    /// `engine.cause.<código>`); si no, su texto (WS-334, 2a3). R4: sólo un error con `args` de un nivel dentro de la
    /// causa; un aviso (que no es un motivo) o una causa más honda sale como texto.
    static engine_texts::Cause firstIssueCause(const SessionParseResult& result)
    {
        const SessionIssue* found = nullptr;
        for (const auto& issue : result.issues)
            if (issue.severity == IssueSeverity::Error)
            {
                found = &issue;
                break;
            }
        if (found == nullptr && !result.issues.empty())
            found = &result.issues.front();
        if (found == nullptr)
            return engine_texts::causeSessionNoReason(); // M2: antes `causeText("error desconocido")`
        if (found->code == "session.fileUnreadable" && !found->causeForm.empty())
            return engine_texts::causeSessionFile(found->causeForm);
        if (found->severity == IssueSeverity::Error && !found->args.empty())
            if (auto cause = engine_texts::sessionIssueCause(found->code, found->args))
                return std::move(*cause);
        return engine_texts::causeText(found->message);
    }

    void markDirty()
    {
        const bool wasClean = !dirty_;
        dirty_ = true;
        if (options_.autosave)
        {
            autosave_->markDirty();
            // WS-254: al pasar de limpia a modificada, lo que se tocó en las carátulas abiertas sin llegar a poner
            // `dirty` (p. ej. mientras su estado se estabilizaba) entra en el primer autoguardado.
            if (wasClean)
                for (const auto id : liveDirtyOpen_)
                    autosave_->markPluginStateDirty(id);
        }
    }

    // --- WS-025 (b) ---
    /// Quita del solo los canales que ya no existen.
    void pruneSoloed()
    {
        std::erase_if(soloed_,
                      [&](ChannelId id)
                      {
                          return std::none_of(session_.channels.begin(), session_.channels.end(),
                                              [&](const ChannelModel& c) { return c.id == id; });
                      });
    }

    // --- WS-219 (b2, ADR-0018): «Escuchar entrada» ---
    /// `channel.listenInput`: toma, renueva o suelta la retención de este cliente. Repetir `on: true` es la renovación.
    EditOutcome listenInput(const ClientInfo& client, const ChannelListenInput& c)
    {
        const bool exists = std::any_of(session_.channels.begin(), session_.channels.end(),
                                        [&](const ChannelModel& ch) { return ch.id == c.channelId; });
        if (!exists)
            return failWith(ErrorCode::NotFoundChannel, engine_texts::notFoundChannel(toString(c.channelId)));
        if (c.on)
        {
            // Sin cruce que enseñar (la entrada sólo va como key o el canal genera): pulsar no deja el canal mudo
            if (audioHost_ && audioHost_->inputListenKind(c.channelId) == InputListenKind::Silent)
                return failWith(
                    ErrorCode::ChannelInputNotAudible,
                    engine_texts::channelInputNotAudible(ownChannelName(c.channelId), channelName(c.channelId)));
            listenHolds_.hold(c.channelId, client.clientId, engineClockMs(), kInputListenLeaseMs);
        }
        else
            listenHolds_.release(c.channelId, client.clientId);
        syncInputListen();
        EditOutcome ok;
        if (c.on)
            ok.data = json{{"leaseMs", kInputListenLeaseMs}}.dump();
        return ok; // estado de ejecución: no ensucia la sesión
    }

    /// WS-334 (fase 4): un aviso cuyo texto y `args` salen de EngineTexts.
    static Notice noticeOf(NoticeLevel level, std::string code, const engine_texts::EngineText& text)
    {
        Notice notice{level, std::move(code), text.message};
        notice.args = text.args;
        return notice;
    }

    /// El nombre que el usuario le puso al canal (vacío si no tiene): sólo ése viaja como dato en los `args`.
    std::string ownChannelName(ChannelId id) const
    {
        for (const auto& channel : session_.channels)
            if (channel.id == id)
                return channel.name;
        return {};
    }

    std::string channelName(ChannelId id) const
    {
        for (const auto& channel : session_.channels)
            if (channel.id == id)
                return channel.name.empty() ? "Canal " + std::to_string(id.value) : channel.name;
        return "Canal " + std::to_string(id.value); // WS-257: sin `chN` en los textos para el usuario
    }

    /// Lleva al audio los canales que escuchan (sólo los que cambiaron desde la última vez).
    void syncInputListen()
    {
        const auto now = listenHolds_.channels();
        if (now == appliedListen_)
            return;
        if (audioHost_)
        {
            const auto has = [](const std::vector<ChannelId>& list, ChannelId id)
            { return std::find(list.begin(), list.end(), id) != list.end(); };
            for (const auto id : appliedListen_)
                if (!has(now, id))
                    audioHost_->setInputListen(id, false);
            for (const auto id : now)
                if (!has(appliedListen_, id))
                    audioHost_->setInputListen(id, true);
        }
        appliedListen_ = now;
    }

    /// Suelta las retenciones de los canales que ya no existen.
    void pruneInputListen()
    {
        for (const auto id : listenHolds_.channels())
            if (std::none_of(session_.channels.begin(), session_.channels.end(),
                             [&](const ChannelModel& c) { return c.id == id; }))
                listenHolds_.dropChannel(id);
        syncInputListen();
    }

    /// Caducidad de las retenciones que nadie renovó en kInputListenLeaseMs. Va tras despachar las órdenes de la
    /// vuelta: una renovación en cola tras un parón de main llega antes que la caducidad.
    void expireInputListen()
    {
        if (listenHolds_.size() == 0)
            return;
        // Con órdenes aún sin despachar (el presupuesto de pump() se agotó) una renovación podría estar en el backlog:
        // no se caduca hasta que main las haya atendido todas.
        if (server_ && server_->commandQueueStats().pending > 0)
            return;
        const auto lost = listenHolds_.expire(engineClockMs());
        if (lost.empty())
            return;
        syncInputListen();
        for (const auto& hold : lost)
            if (hold.channelStopped)
            {
                Notice expired = noticeOf(
                    NoticeLevel::Warning, "channel.listenExpired",
                    engine_texts::channelListenExpired(ownChannelName(hold.channel), channelName(hold.channel)));
                expired.channelId = hold.channel; // WS-257
                notify(std::move(expired));
            }
        publishChanges(std::nullopt);
    }
    // --- fin WS-219 (b2) ---

    // --- WS-220 (a): «Escuchar sin plugin» ---
    /// `plugin.listenBypass`: toma, renueva o suelta la retención de este cliente sobre el plugin. Repetir `on: true`
    /// es la renovación. No edita la sesión: el motor sólo suma la escucha al bypass guardado al empujarlo al grafo.
    EditOutcome listenBypass(const ClientInfo& client, const PluginListenBypass& c)
    {
        if (findPlugin(c.pluginId) == nullptr)
            return failWith(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(c.pluginId)));
        if (c.on)
            pluginHolds_.hold(c.pluginId, client.clientId, engineClockMs(), kInputListenLeaseMs);
        else
            pluginHolds_.release(c.pluginId, client.clientId);
        syncPluginListen();
        EditOutcome ok;
        if (c.on)
            ok.data = json{{"leaseMs", kInputListenLeaseMs}}.dump();
        return ok; // estado de ejecución: no ensucia la sesión
    }

    /// Nombre visible para los avisos: la etiqueta del plugin y, si está en la cadena de un canal, el canal.
    std::string pluginDisplayName(PluginId id) const
    {
        const PluginModel* plugin = findPlugin(id);
        // WS-257: etiqueta, nombre del catálogo o uid (la regla de AudioHost::nameOf), nunca `plN`.
        std::string name = plugin == nullptr           ? std::string("Un plugin")
                           : !plugin->label.empty()    ? plugin->label
                           : !plugin->ref.name.empty() ? plugin->ref.name
                                                       : plugin->ref.uid;
        for (const auto& channel : session_.channels)
            if (std::find(channel.chain.begin(), channel.chain.end(), id) != channel.chain.end())
                return name + " (" + channelName(channel.id) + ")";
        return name;
    }

    /// WS-334 (fase 4): el texto de `plugin.listenExpired`, igual que con `pluginDisplayName` y con sus `args`.
    engine_texts::EngineText pluginListenExpiredText(PluginId id) const
    {
        const PluginModel* plugin = findPlugin(id);
        const std::string name = plugin == nullptr           ? std::string()
                                 : !plugin->label.empty()    ? plugin->label
                                 : !plugin->ref.name.empty() ? plugin->ref.name
                                                             : plugin->ref.uid;
        for (const auto& channel : session_.channels)
            if (std::find(channel.chain.begin(), channel.chain.end(), id) != channel.chain.end())
                return engine_texts::pluginListenExpired(name, true, channel.name, channelName(channel.id));
        return engine_texts::pluginListenExpired(name, false, {}, {});
    }

    /// Lleva al audio los plugins que se escuchan (sólo si el conjunto cambió desde la última vez).
    void syncPluginListen()
    {
        const auto now = pluginHolds_.keys();
        if (now == appliedPluginListen_)
            return;
        appliedPluginListen_ = now;
        if (audioHost_)
            audioHost_->setListenBypass(now, session_, soloed_);
    }

    /// Suelta las retenciones de los plugins que ya no existen (quitados, o con su canal quitado).
    void prunePluginListen()
    {
        for (const auto id : pluginHolds_.keys())
            if (findPlugin(id) == nullptr)
                pluginHolds_.dropKey(id);
        syncPluginListen();
    }

    /// Caducidad de las retenciones que nadie renovó. Mismas reglas que expireInputListen() (también espera a que la
    /// cola de órdenes esté vacía).
    void expirePluginListen()
    {
        if (pluginHolds_.size() == 0)
            return;
        if (server_ && server_->commandQueueStats().pending > 0)
            return;
        const auto lost = pluginHolds_.expire(engineClockMs());
        if (lost.empty())
            return;
        syncPluginListen();
        for (const auto& hold : lost)
            if (hold.channelStopped)
            {
                Notice expired =
                    noticeOf(NoticeLevel::Warning, "plugin.listenExpired", pluginListenExpiredText(hold.channel));
                expired.nodeId = hold.channel; // WS-257
                notify(std::move(expired));
            }
        publishChanges(std::nullopt);
    }
    // --- fin WS-220 (a) ---

    /// Aviso (`notice`) si la sesión recién abierta pasa de los límites de la edición: se conserva entera pero lo que
    /// sobra no suena.
    void noticeOverEdition()
    {
        if (!server_)
            return;
        const auto active = resolveActiveSet(session_, options_.limits);
        if (active.inactiveChannels.empty() && active.inactivePlugins.empty())
            return;
        notify(
            noticeOf(NoticeLevel::Warning, "license.overLimit",
                     engine_texts::licenseOverLimit(session_.channels.size(), session_.plugins.size(), options_.product,
                                                    active.activeChannels.size(), active.activePlugins.size())));
    }
    // --- fin WS-025 (b) ---

    void pruneGestures()
    {
        std::erase_if(gestures_,
                      [&](const auto& entry)
                      {
                          const auto& key = entry.first;
                          const auto plugin =
                              std::find_if(session_.plugins.begin(), session_.plugins.end(),
                                           [&](const PluginModel& p) { return p.id.value == key.first; });
                          if (plugin == session_.plugins.end())
                              return true;
                          return std::none_of(plugin->params.begin(), plugin->params.end(),
                                              [&](const ParamProjection& p) { return p.id.value == key.second; });
                      });
    }

    // --- estado y deltas ------------------------------------------------------------------------------------

    /// Llama a `fn` con las entradas del documento de estado (WS-107: las comparten buildState() y el publicador).
    template <typename Fn> decltype(auto) withStateInputs(Fn&& fn) const
    {
        StateInputs inputs{session_,  options_.limits,  RecentSessions::toUtf8(sessionPath_),
                           dirty_,    readOnly_,        clients_,
                           gestures_, controlRuntime(), scannerState_};
        inputs.showMode = showMode_;
        inputs.network = network_;                    // WS-037
        inputs.soloed = soloed_;                      // WS-025 (b)
        inputs.listenInput = listenHolds_.channels(); // WS-219 (b2)
        inputs.listenBypass = pluginHolds_.keys();    // WS-220 (a)
        inputs.panic = panic_;                        // WS-050 (a)
        inputs.panicSinceMs = panicSinceMs_;
        inputs.sessionImportedFrom = RecentSessions::toUtf8(importedFrom_); // WS-230 (b)
        inputs.sessionName = publishedSessionName();                        // WS-249 (a)
        inputs.recent = recentView_;                                        // WS-249 (a)
        if (recovered_)
            inputs.recovered = toRecoveredView(*recovered_);
        inputs.engineRole = roleText();  // WS-198
        inputs.uiLoss = uiLossJson();    // WS-198
        inputs.modules = &moduleStates_; // WS-260 (e2): vacío = sin clave `modules`
        // --- WS-056 ---
        std::optional<AudioRuntime> audio;
        if (audioHost_)
        {
            audio = audioHost_->runtime();
            inputs.audioRuntime = &*audio;
        }
        inputs.listen = listenRuntime(inputs.audioRuntime); // WS-252 (b)
        // --- fin WS-056 ---
        return std::forward<Fn>(fn)(static_cast<const StateInputs&>(inputs));
    }

    json buildState() const
    {
        return withStateInputs([](const StateInputs& inputs) { return buildStateDocument(inputs); });
    }

    /// WS-107: documento publicado desde cero (arranque).
    void resetPublishedState()
    {
        withStateInputs([this](const StateInputs& inputs) { publisher_.reset(inputs); });
    }

    // --- WS-252 (b): bus de escucha ---------------------------------------------------------------------------------

    /// La escucha de la sesión como la entiende el audio.
    static ListenConfig toListenConfig(const ListenModel& model)
    {
        ListenConfig config;
        config.outputs = model.outputs;
        config.point = model.afl ? ListenPoint::Afl : ListenPoint::Pfl;
        config.levelDb = model.levelDb;
        return config;
    }

    /// Lleva al audio la escucha de la sesión (no hace nada si no cambió). Contrato de AudioHost::setListen(): se llama
    /// en el arranque, en `session.new`/`session.load` (antes de replaceSession) y en `listen.set`/`listen.clear`. Al
    /// quitarla, el bus conserva su nivel y su punto mientras sus tomas se cierran: lo hace AudioHost (condición 1 de
    /// la QA de WS-252 b), no hace falta repetirlos aquí.
    void syncListenToAudio()
    {
        if (!audioHost_)
            return;
        audioHost_->setListen(toListenConfig(session_.listen));
    }

    /// Disponibilidad de la escucha, por dónde suenan los solos y las salidas que se pueden ofrecer, para el estado.
    ListenRuntime listenRuntime(const AudioRuntime* audio) const
    {
        ListenRuntime runtime;
        const auto config = toListenConfig(session_.listen);
        if (audioHost_)
        {
            if (config.designated()) // sin escucha designada el audio puede ir un pump por detrás: no se publica
            {
                runtime.status = audioHost_->listenStatus();
                runtime.routing = audioHost_->soloRouting();
            }
            if (audio != nullptr && audio->device)
                runtime.freeOutputs = freeListenOutputs(session_, static_cast<int>(audio->device->outputNames.size()));
        }
        else
            runtime.status = listenAvailability(config, session_, false, {});
        return runtime;
    }

    /// Avisa cuando la escucha designada pasa a no estar disponible porque al dispositivo le FALTAN sus salidas (tiene
    /// menos que el número pedido: otro dispositivo, o la sesión de otra máquina) o porque se solapa con un canal. Que
    /// una salida del dispositivo aún no esté abierta no es un fallo: designarla reabre el dispositivo con ella (P3) y
    /// durante esos segundos el estado dice `missingChannels` sin avisar. Sin dispositivo abierto (cambio, reapertura)
    /// tampoco: ya avisa `audio.*`.
    void noticeListenAvailability()
    {
        if (!audioHost_ || session_.listen.outputs.empty())
        {
            lastListenStatus_ = {};
            return;
        }
        const auto status = audioHost_->listenStatus();
        if (status == lastListenStatus_)
            return;
        std::optional<AudioDeviceDescription> device;
        if (status.state == ListenState::MissingChannels)
        {
            device = audioHost_->runtime().device; // sólo cuando cambia la disponibilidad
            if (!device)
                return; // el dispositivo se está abriendo y aún no se sabe cuántas salidas tiene: se mira en el pump
                        // siguiente
        }
        lastListenStatus_ = status;
        if (status.state == ListenState::MissingChannels)
        {
            const auto physical = static_cast<int>(device->outputNames.size());
            std::string outputs;
            for (const int ch : status.missing)
                if (ch > physical)
                    outputs += (outputs.empty() ? "" : ", ") + std::to_string(ch);
            if (outputs.empty())
                return; // las tiene el dispositivo: se están abriendo
            Notice notice = noticeOf(NoticeLevel::Warning, "listen.unavailable",
                                     engine_texts::listenUnavailableMissingChannels(outputs));
            notice.reason = toString(status.state);
            notify(std::move(notice));
        }
        else if (status.state == ListenState::Overlap)
        {
            Notice notice =
                noticeOf(NoticeLevel::Warning, "listen.unavailable", engine_texts::listenUnavailableOverlap());
            notice.reason = toString(status.state);
            notify(std::move(notice));
        }
    }
    // --- fin WS-252 (b) ---

    ControlRuntime controlRuntime() const
    {
        ControlRuntime runtime;
        if (!control_)
            return runtime;
        runtime.learnArmed = control_->learn().armed();
        runtime.midiOpen = control_->midiOpen();
        runtime.oscOpen = control_->oscOpen();
        runtime.oscPort = control_->oscInPort();
        runtime.dropped = control_->dropped();
        runtime.lastError = control_->lastError();
        runtime.lastErrorCause = control_->lastErrorCause();
        runtime.lastMessage = publishedLastMessage_;
        return runtime;
    }

    // --- control externo (WS-018) ---------------------------------------------------------------------------

    /// Tras cambiar el modelo por un comando: reabre MIDI/OSC si el mapa cambió y avisa por OSC del snapshot activo.
    void afterModelChange()
    {
        if (!control_ || stopping_) // WS-179 (c): al parar no se reabre el MIDI ni el OSC
            return;
        control_->configure(session_.control);
        notifyActiveSnapshot();
    }

    void notifyActiveSnapshot()
    {
        if (session_.activeSnapshot == lastNotifiedSnapshot_)
            return;
        lastNotifiedSnapshot_ = session_.activeSnapshot;
        if (!lastNotifiedSnapshot_)
            return;
        const auto it = std::find_if(session_.snapshots.begin(), session_.snapshots.end(),
                                     [&](const Snapshot& sn) { return sn.id == *lastNotifiedSnapshot_; });
        if (it != session_.snapshots.end())
            control_->sendActiveSnapshot(it->id, it->name);
    }

    /// Drena MIDI y OSC y aplica lo recibido por el mismo camino que los comandos del protocolo (SessionEditor),
    /// publicando un delta con `cause.source` = "midi" u "osc".
    void pumpControl()
    {
        if (!control_)
            return;
        const auto now = Learn::Clock::now();
        auto polled = control_->poll(session_.control, session_.snapshots, now);
        // WS-264 (b): si algo de esta tanda lanza, el pánico que pidió el pedal se aplica y se confirma igual al salir
        // (si no, el audio se quedaría forzado al pánico para siempre). Camino normal: confirm(), abajo.
        engine_detail::UrgentPanicConfirmation urgent(*urgentPanic_, polled.urgentPanics, [this] { setPanic(true); });
        // El último mensaje viaja en el primer delta que se publique en este pump; si no hay otro, en uno propio.
        const bool lastMidiChanged = updateLastMidi(polled.lastMidi, now);
        for (auto& binding : polled.learned)
        {
            binding.id = session_.control.nextBindingId++;
            session_.control.bindings.push_back(std::move(binding));
            markDirty();
            publishChanges(DeltaCause{0, 0, "midi"});
        }
        // Ráfagas (p. ej. un fader que manda 100 CC por segundo): los eventos consecutivos con el mismo origen, binding
        // y destino se aplican todos y publican un solo delta con el último valor.
        for (std::size_t first = 0; first < polled.events.size();)
        {
            std::size_t next = first;
            do
                applyControlCommand(polled.events[next++]); // WS-056: con su origen (MIDI u OSC)
            while (next < polled.events.size() && sameControlTarget(polled.events[next - 1], polled.events[next]));
            publishChanges(
                DeltaCause{0, 0, polled.events[first].source == ControlEvent::Source::Midi ? "midi" : "osc"});
            first = next;
        }
        urgent.confirm(); // WS-179 (c): el pánico que pidió el pedal ya está aplicado y publicado
        if (lastMidiChanged && polled.learned.empty() && polled.events.empty())
            publishChanges(DeltaCause{0, 0, "midi"});
        notifyActiveSnapshot();
        // Cambios que no vienen de un mensaje (learn caducado, cola desbordada, error): sin `cause`.
        if (polled.learnExpired || control_->dropped() != lastDropped_ || control_->lastError() != lastControlError_)
        {
            lastDropped_ = control_->dropped();
            lastControlError_ = control_->lastError();
            publishChanges(std::nullopt);
        }
    }

    /// WS-062: `state.control.lastMessage` se publica como mucho cada 100 ms; en una ventana gana el último mensaje.
    /// La edad (`ageMs`) se calcula al publicar y se queda fija hasta la siguiente publicación (así no hay deltas
    /// espurios); los clientes que quieran la edad viva la cuentan desde que reciben el delta.
    bool updateLastMidi(const std::optional<MidiMessage>& received, Learn::Clock::time_point now)
    {
        constexpr auto window = std::chrono::milliseconds(100);
        if (received)
        {
            pendingMidi_ = *received;
            pendingMidiAt_ = now;
        }
        if (!pendingMidi_ || (lastMidiPublishedAt_ && now - *lastMidiPublishedAt_ < window))
            return false;
        ControlRuntime::LastMessage last;
        switch (pendingMidi_->kind)
        {
        case MidiKind::ProgramChange:
            last.kind = "programChange";
            break;
        case MidiKind::ControlChange:
            last.kind = "controlChange";
            break;
        case MidiKind::Note:
        case MidiKind::NoteOff: // WS-050: ControlService no lo pasa a lastMidi; por completitud
            last.kind = "note";
            break;
        }
        last.channel = pendingMidi_->channel;
        last.number = pendingMidi_->number;
        last.value = pendingMidi_->value;
        last.ageMs = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now - pendingMidiAt_).count());
        publishedLastMessage_ = last;
        lastMidiPublishedAt_ = now;
        pendingMidi_.reset();
        return true;
    }

    static bool sameControlTarget(const ControlEvent& a, const ControlEvent& b)
    {
        const auto& x = a.command;
        const auto& y = b.command;
        return a.source == b.source && x.kind == y.kind && x.binding == y.binding && x.snapshot == y.snapshot &&
               x.step == y.step && x.param.plugin == y.param.plugin && x.param.param == y.param.param &&
               x.plugin == y.plugin && x.channel == y.channel;
    }

    // --- WS-056 ---
    void applyControlCommand(const ControlEvent& event)
    {
        applyControlCommand(event.command,
                            event.source == ControlEvent::Source::Midi ? ChangeSource::Midi : ChangeSource::Osc);
    }
    // --- fin WS-056 ---

    /// Convierte la acción resuelta en el comando del protocolo equivalente y lo aplica al modelo.
    void applyControlCommand(const ControlCommand& action, ChangeSource source = ChangeSource::Midi)
    {
        std::optional<Command> command;
        engine_texts::Cause problem; // `null` = sin problema
        switch (action.kind)
        {
        case ControlActionKind::RecallSnapshot:
            command = SnapshotRecall{action.snapshot};
            break;
        case ControlActionKind::StepSnapshot:
            command = stepCommand(action.step, problem);
            break;
        case ControlActionKind::SetParam:
            command = ParamSet{action.param.plugin, action.param.param, action.value};
            break;
        case ControlActionKind::SetBypass:
        {
            const auto* plugin = findPlugin(action.plugin);
            if (!plugin)
                problem = engine_texts::causeControlNoNode(toString(action.plugin));
            else
                command = PluginBypass{action.plugin, action.toggle ? !plugin->bypass : action.state};
            break;
        }
        case ControlActionKind::SetMute:
        {
            const auto it = std::find_if(session_.channels.begin(), session_.channels.end(),
                                         [&](const ChannelModel& c) { return c.id == action.channel; });
            if (it == session_.channels.end())
            {
                problem = engine_texts::causeControlNoChannel(toString(action.channel));
                break;
            }
            ChannelSet set;
            set.channelId = action.channel;
            set.mute = action.toggle ? !it->mute : action.state;
            command = set;
            break;
        }
        case ControlActionKind::Panic: // WS-050: control del motor, no edita la sesión (no marca sucia)
            setPanic(action.toggle ? !panic_ : action.state);
            control_->setActionError({});
            return;
        }
        if (command)
        {
            try // WS-264 (a, capa 2): un evento que lanza no corta la tanda (ni la confirmación del pánico urgente)
            {
                const auto outcome = applyEdit(*command, source); // WS-056: SetParam llega al plugin sin recompilar
                if (outcome.ok())
                {
                    markDirty();
                    control_->setActionError({});
                    return;
                }
                // El texto de otra orden (sus formas viven en `engine.error.*`): sin forma aquí.
                problem = engine_texts::causeText(outcome.error->message);
            }
            catch (const std::exception& error)
            {
                eventException(*command, source == ChangeSource::Osc ? "osc" : "midi", error.what());
                return;
            }
            catch (...)
            {
                eventException(*command, source == ChangeSource::Osc ? "osc" : "midi", "excepción desconocida");
                return;
            }
        }
        if (const auto problemText = engine_texts::causeMessage(problem); !problemText.empty())
            control_->setActionError(problemText, engine_texts::causeToText(problem));
    }

    /// Siguiente o anterior snapshot según el orden de la sesión, dando la vuelta en los extremos (WS-025); nullopt si
    /// no hay a dónde ir (un solo snapshot, ya activo).
    std::optional<Command> stepCommand(int step, engine_texts::Cause& problem) const
    {
        const auto& list = session_.snapshots;
        if (list.empty())
        {
            problem = engine_texts::causeControlNoSnapshots();
            return std::nullopt;
        }
        const auto current = std::find_if(list.begin(), list.end(), [&](const Snapshot& sn)
                                          { return session_.activeSnapshot && sn.id == *session_.activeSnapshot; });
        const auto count = static_cast<long long>(list.size());
        long long index = current == list.end() ? (step > 0 ? 0 : count - 1) : (current - list.begin()) + step;
        index = ((index % count) + count) % count; // envoltura: tras el último va el primero y al revés
        if (current != list.end() && list.begin() + index == current)
            return std::nullopt; // un solo snapshot: no hay a dónde ir
        return SnapshotRecall{list[static_cast<std::size_t>(index)].id};
    }

    /// Compara el estado actual con el último publicado; si cambió, sube la revisión y emite un delta (JSON Patch).
    /// WS-107: incremental (StatePublisher); antes reconstruía y comparaba el documento entero en cada orden.
    bool publishChanges(std::optional<DeltaCause> cause)
    {
        const auto patch = withStateInputs([this](const StateInputs& inputs) { return publisher_.update(inputs); });
        if (patch.empty())
            return false;
        Delta delta;
        delta.revision = ++revision_;
        delta.cause = cause;
        for (const auto& op : patch)
        {
            DeltaOp out;
            out.op = opKind(op.at("op").get<std::string>());
            out.path = op.at("path").get<std::string>();
            if (out.op != DeltaOpKind::Remove)
                out.value = op.at("value").dump(-1, ' ', false, json::error_handler_t::replace);
            delta.ops.push_back(std::move(out));
        }
        if (server_)
            server_->broadcast(delta);
        return true;
    }

    // --- comandos que no editan el modelo -------------------------------------------------------------------

    static EditOutcome failWith(ErrorCode code, std::string message)
    {
        EditOutcome outcome;
        outcome.error = makeError(code, std::move(message));
        return outcome;
    }

    /// WS-334 (2a2): el error con el texto y los `args` de una forma de EngineTexts.
    static EditOutcome failWith(ErrorCode code, const engine_texts::EngineText& text)
    {
        EditOutcome outcome;
        outcome.error = makeError(code, text);
        return outcome;
    }

    // --- WS-264 (a, capa 2): barrera por orden ---
    /// Una orden síncrona de un cliente lanzó en la fase de aplicar algo que la barrera de cada llamada al plugin no
    /// contiene (un fallo del host, std::bad_alloc). El motor sigue: `internal` con `details {command, detail}`,
    /// anotado en el informe. Si la orden pasó por applyEdit el modelo pudo cambiar (el AudioHost ya igualó el audio a
    /// él): sesión marcada como modificada. Lo que vuelva a lanzar aquí no impide el `result` (salvo memoria agotada de
    /// forma persistente, que no se puede garantizar). @thread main
    EditOutcome commandException(const Command& command, bool edited, const char* what)
    {
        EditOutcome outcome;
        try
        {
            const auto type = commandType(command);
            outcome = failWith(ErrorCode::Internal, engine_texts::internalCommandError(type));
            outcome.error->details =
                json{{"command", type}, {"detail", what}}.dump(-1, ' ', false, json::error_handler_t::replace);
        }
        catch (...)
        {
            if (!outcome.error)
                outcome.error = ErrorInfo{};
        }
        // WS-264 (b; hallazgo 4 de la primera QA): cada paso por separado; lo que lance deja rastro en el informe.
        afterStep(command, "afterException", [&] { afterException(command, edited); });
        afterStep(
            command, "recordDiagnostics",
            [&] { recordDiagnostics("command", NoticeLevel::Error, "internal", commandType(command) + ": " + what); });
        return outcome;
    }

    /// Lo mismo para lo que no tiene `result`: MIDI y OSC (`control.lastError`) o la barra del editor. El resto de la
    /// tanda sigue. @thread main
    void eventException(const Command& command, const char* origin, const char* what)
    {
        // WS-264 (b): cada paso por separado; lo que lance deja rastro en el informe (afterStep).
        afterStep(command, "afterException", [&] { afterException(command, true); });
        if (control_ && std::string_view(origin) != "editor")
            afterStep(command, "control.lastError",
                      [&]
                      {
                          const auto cause = engine_texts::causeControlInternal(commandType(command), origin, what);
                          control_->setActionError(engine_texts::causeMessage(cause), engine_texts::causeToText(cause));
                      });
        afterStep(command, "recordDiagnostics",
                  [&]
                  {
                      recordDiagnostics("command", NoticeLevel::Error, "internal",
                                        commandType(command) + " (" + origin + "): " + what);
                  });
    }

    /// Tras una excepción dentro de applyEdit: sesión sucia y, en un recall, las carátulas abiertas vuelven a esperar a
    /// que su estado se estabilice (como applyEditToModel con un recall que sale bien).
    void afterException(const Command& command, bool edited)
    {
        if (!edited)
            return;
        markDirty();
        if (audioHost_ && std::holds_alternative<SnapshotRecall>(command))
            liveDirty_.resettle();
    }

    /// WS-264 (a, ronda 2, H3): un paso de después de decidir una orden (podas, informe, publicar) o de anotar una
    /// excepción (parte b). Si lanza, va al informe y el resto de pasos y el `result` siguen igual. @thread main
    template <typename Fn> void afterStep(const Command& command, const char* step, Fn&& fn)
    {
        try
        {
            fn();
        }
        catch (const std::exception& error)
        {
            noteAfterStep(command, step, error.what());
        }
        catch (...)
        {
            noteAfterStep(command, step, "excepción desconocida");
        }
    }

    void noteAfterStep(const Command& command, const char* step, const char* what)
    {
        try
        {
            recordDiagnostics("command", NoticeLevel::Error, "internal",
                              commandType(command) + ": " + step + " lanzó (" + what + "); el `result` no cambia");
        }
        catch (...)
        {
        }
    }

    /// WS-264 (a, ronda 2): `session.load`, `session.new` y `session.revert` terminan hacia delante (decisión del
    /// proyecto): la sesión nueva ya es la del modelo y AudioHost::replaceSession, si algo lanza, lo retira todo y deja
    /// la reconciliación para la vuelta siguiente. La carga sigue (escucha, avisos de carga, recientes, observadores) y
    /// contesta `ok`; queda `internal` en el informe. @thread main
    void replaceAudioSession(const char* type)
    {
        if (!audioHost_)
            return;
        try
        {
            audioHost_->replaceSession(session_, soloed_);
        }
        catch (const std::exception& error)
        {
            noteLoadException(type, error.what());
        }
        catch (...)
        {
            noteLoadException(type, "excepción desconocida");
        }
    }

    void noteLoadException(const char* type, const char* what)
    {
        try
        {
            recordDiagnostics("command", NoticeLevel::Error, "internal",
                              std::string(type) + ": " + what +
                                  " (la sesión se cargó; el audio se reconcilia en la vuelta siguiente)");
        }
        catch (...)
        {
        }
    }
    // --- fin WS-264 (a, capa 2) ---

    const PluginModel* findPlugin(PluginId id) const
    {
        const auto it = std::find_if(session_.plugins.begin(), session_.plugins.end(),
                                     [&](const PluginModel& p) { return p.id == id; });
        return it == session_.plugins.end() ? nullptr : &*it;
    }

    EditOutcome editorUnavailable(PluginId id) const
    {
        if (!findPlugin(id))
            return failWith(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(id)));
        return failWith(ErrorCode::PluginNoEditor, engine_texts::pluginNoEditorNoWindows());
    }

    EditOutcome handleEngineCommand(const ClientInfo& client, const Command& command)
    {
        EditOutcome ok;
        return std::visit(
            [&](const auto& c) -> EditOutcome
            {
                using T = std::decay_t<decltype(c)>;
                if constexpr (std::is_same_v<T, ParamGesture>)
                {
                    const auto* plugin = findPlugin(c.nodeId);
                    if (!plugin)
                        return failWith(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(c.nodeId)));
                    const bool hasParam = std::any_of(plugin->params.begin(), plugin->params.end(),
                                                      [&](const ParamProjection& p) { return p.id == c.paramId; });
                    if (!hasParam)
                        return failWith(ErrorCode::NotFoundParam,
                                        engine_texts::notFoundParam(toString(c.nodeId), toString(c.paramId)));
                    const auto key = std::make_pair(c.nodeId.value, c.paramId.value);
                    if (c.phase == GesturePhase::Begin)
                        gestures_[key] = client.clientId;
                    else
                        gestures_.erase(key);
                    if (audioHost_) // WS-056: el editor del plugin ve el gesto
                        audioHost_->gesture(c.nodeId, c.paramId, c.phase);
                    return ok;
                }
                else if constexpr (std::is_same_v<T, EditorOpen> || std::is_same_v<T, EditorShow> ||
                                   std::is_same_v<T, EditorHide> || std::is_same_v<T, EditorClose>)
                    return audioHost_ ? audioHost_->editorCommand(c, session_, client.localUi) // WS-056; WS-086 (b)
                                      : editorUnavailable(c.nodeId);
                else if constexpr (std::is_same_v<T, SessionNew>)
                {
                    dropRecovery();                         // WS-249 (a): una sesión nueva abandona lo recuperado
                    startNewSession("session.new", c.name); // WS-348
                    return ok;
                }
                else if constexpr (std::is_same_v<T, SessionLoad>)
                {
                    auto outcome = loadSession(RecentSessions::fromUtf8(c.path));
                    if (outcome.ok())
                        dropRecovery(); // WS-249 (a)
                    return outcome;
                }
                else if constexpr (std::is_same_v<T, SessionSave>)
                    return saveSession(c.path ? std::optional<fs::path>(RecentSessions::fromUtf8(*c.path))
                                              : std::nullopt);
                else if constexpr (std::is_same_v<T, SessionRevert>) // WS-249 (a)
                    return revertSession();
                else if constexpr (std::is_same_v<T, SessionRecentRemove>) // WS-249 (a)
                {
                    if (recent_ && recent_->remove(RecentSessions::fromUtf8(c.path)))
                        refreshRecentView();
                    return ok;
                }
                else if constexpr (std::is_same_v<T, SessionRecentClear>) // WS-249 (a)
                {
                    if (recent_)
                        recent_->clear();
                    refreshRecentView();
                    return ok;
                }
                // audio.listDevices y audio.describeDevice: AudioCommands, antes de llegar aquí (WS-022).
                else if constexpr (std::is_same_v<T, AudioSetDevice>)
                    return failWith(ErrorCode::AudioDeviceFailed, engine_texts::errorAudioDeviceFailedNoRole());
                else if constexpr (std::is_same_v<T, PluginsList> || std::is_same_v<T, PluginsCatalog>)
                {
                    ok.data = catalogJson(client.localUi);
                    return ok;
                }
                else if constexpr (std::is_same_v<T, PluginsScan>)
                    return startScan(ScanRequest{{}, {}, {}, c.rescanAll});
                else if constexpr (std::is_same_v<T, ScannerStart>)
                {
                    ScanRequest request;
                    request.formats = c.formats;
                    for (const auto& path : c.extraPaths)
                        request.extraPaths.emplace_back(std::u8string(path.begin(), path.end()));
                    request.rescanAll = c.rescanAll;
                    return startScan(request);
                }
                else if constexpr (std::is_same_v<T, ScannerCancel>)
                {
                    scanner_->cancel();
                    return ok;
                }
                else if constexpr (std::is_same_v<T, ScannerBlacklist>)
                {
                    json files = json::array();
                    if (catalog_)
                        for (const auto& entry : catalog_->blacklisted())
                            files.push_back({{"path", entry.path}, {"reason", entry.reason}, {"when", entry.when}});
                    ok.data = json{{"files", files}}.dump(-1, ' ', false, json::error_handler_t::replace);
                    return ok;
                }
                else if constexpr (std::is_same_v<T, ScannerUnblacklist>)
                {
                    const fs::path file{std::u8string(c.path.begin(), c.path.end())};
                    // --- WS-025 (b) --- un archivo que no está en la lista es un error explícito, no `removed: false`
                    if (!catalog_ || !catalog_->isBlacklisted(file))
                        return failWith(ErrorCode::NotFoundBlacklist, engine_texts::notFoundBlacklist(c.path));
                    catalog_->unblacklist(file);
                    ok.data = json{{"removed", true}}.dump();
                    return ok;
                    // --- fin WS-025 (b) ---
                }
                // --- WS-025 (b) ---
                else if constexpr (std::is_same_v<T, ChannelSolo>)
                {
                    const bool exists = std::any_of(session_.channels.begin(), session_.channels.end(),
                                                    [&](const ChannelModel& ch) { return ch.id == c.channelId; });
                    if (!exists)
                        return failWith(ErrorCode::NotFoundChannel,
                                        engine_texts::notFoundChannel(toString(c.channelId)));
                    const auto it = std::find(soloed_.begin(), soloed_.end(), c.channelId);
                    if (c.solo && it == soloed_.end())
                        soloed_.push_back(c.channelId);
                    else if (!c.solo && it != soloed_.end())
                        soloed_.erase(it);
                    return ok; // el solo no es parte de la sesión: no ensucia el documento
                }
                // --- WS-219 (b2, ADR-0018): «Escuchar entrada» ---
                else if constexpr (std::is_same_v<T, ChannelListenInput>)
                    return listenInput(client, c);
                // --- fin WS-219 (b2) ---
                else if constexpr (std::is_same_v<T, PluginListenBypass>) // WS-220 (a)
                    return listenBypass(client, c);
                else if constexpr (std::is_same_v<T, AudioResetXruns>)
                {
                    // Sin motor de audio abierto (hasta WS-056) no hay contadores que poner a cero: ok sin efecto.
                    ok.data = json{{"applied", audioHost_ ? audioHost_->resetXruns() // WS-056
                                                          : audioCommands_.resetCounters()}}
                                  .dump();
                    return ok;
                }
                // --- fin WS-025 (b) ---
                // --- WS-038 ---
                else if constexpr (std::is_same_v<T, ChainExportRfx>)
                    return runChainExportRfxLive(session_, audioHost_.get(), catalog_.get(), c); // WS-099: estado vivo
                else if constexpr (std::is_same_v<T, ChainImportRfx>)
                {
                    // WS-056: con audio real, sobre copia y commit al grafo
                    auto outcome =
                        audioHost_
                            ? audioHost_->applyStructural(
                                  session_, [&](SessionModel& copy)
                                  { return runChainImportRfx(copy, catalog_.get(), options_.limits, c); }, soloed_)
                            : runChainImportRfx(session_, catalog_.get(), options_.limits, c);
                    if (outcome.ok())
                        markDirty();
                    return outcome;
                }
                // --- fin WS-038 ---
                // --- WS-051 (a) ---
                else if constexpr (std::is_same_v<T, DiagnosticsReport>)
                {
                    ok.data = json{{"format", c.format}, {"text", composeDiagnostics(c.format, c.includeNotices)}}.dump(
                        -1, ' ', false, json::error_handler_t::replace);
                    return ok;
                }
                else if constexpr (std::is_same_v<T, DiagnosticsSave>)
                    return saveDiagnostics(c);
                // --- fin WS-051 (a) ---
                // --- WS-050 (a) ---
                else if constexpr (std::is_same_v<T, PanicSet>)
                {
                    setPanic(c.on); // permitido en SHOW: no está en isLockedByShowMode
                    return ok;      // un control del motor: no ensucia la sesión
                }
                // --- fin WS-050 (a) ---
                // --- WS-054 ---
                else if constexpr (std::is_same_v<T, AudioLoopbackStart>)
                {
                    if (!audioHost_)
                        return failWith(ErrorCode::AudioDeviceFailed, engine_texts::errorAudioDeviceFailedNoAudio());
                    return audioHost_->startLoopback(c); // bloqueado en SHOW por isLockedByShowMode
                }
                else if constexpr (std::is_same_v<T, AudioLoopbackCancel>)
                {
                    ok.data = json{{"cancelled", audioHost_ != nullptr && audioHost_->cancelLoopback()}}.dump();
                    return ok;
                }
                // --- fin WS-054 ---
                // --- WS-153: historial de cortes de audio (sólo lectura, también en SHOW) ---
                else if constexpr (std::is_same_v<T, AudioXrunLog>)
                {
                    json entries = json::array();
                    json since = nullptr;
                    std::uint64_t lastSeq = 0;
                    std::uint64_t dropped = 0;
                    std::uint64_t droppedEvents = 0;
                    if (audioHost_) // sin audio (--audio=off) el historial está vacío
                    {
                        const auto slice = audioHost_->xrunLog(c.sinceSeq);
                        for (const auto& entry : slice.entries)
                            entries.push_back(xrunEntryJson(entry));
                        lastSeq = slice.lastSeq;
                        dropped = slice.dropped;
                        if (const auto from = audioHost_->xrunSince())
                            since = xrunSinceJson(*from);
                        droppedEvents = audioHost_->xrunLostEvents(); // cortes que no llegaron al historial
                    }
                    ok.data = json{{"entries", entries}, {"lastSeq", lastSeq},
                                   {"dropped", dropped}, {"droppedEvents", droppedEvents},
                                   {"since", since},     {"capacity", kXrunHistoryCapacity}}
                                  .dump(-1, ' ', false, json::error_handler_t::replace);
                    return ok;
                }
                // --- fin WS-153 ---
                // --- WS-159: procesos del sistema por CPU (sólo lectura, también en SHOW) ---
                else if constexpr (std::is_same_v<T, SystemProcesses>)
                {
                    const auto sort = c.sort == "memory" ? procmon::ProcessSort::Memory : procmon::ProcessSort::Cpu;
                    const auto snapshot = processSampler_->request(static_cast<std::size_t>(c.top), sort);
                    auto data = procmon::processSnapshotJson(snapshot);
                    data["sort"] = c.sort;
                    // Sin soporte o calentando no hay hora de muestra: null, nunca 1970.
                    data["wallTime"] = snapshot.supported && !snapshot.warmingUp
                                           ? json(formatLocalWallTime(snapshot.wallTimeMs))
                                           : json(nullptr);
                    ok.data = data.dump(-1, ' ', false, json::error_handler_t::replace);
                    return ok;
                }
                // --- fin WS-159 ---
                else if constexpr (std::is_same_v<T, ShowSet>)
                {
                    const bool changed = showMode_ != c.on; // WS-260 (e4)
                    showMode_ = c.on;
                    if (c.on && control_ && control_->learn().armed()) // WS-062: nada se aprende durante un show
                        control_->learn().cancel();
                    if (c.on && audioHost_) // WS-054: ninguna señal de prueba durante un show
                        audioHost_->cancelLoopback();
                    if (changed) // WS-260 (e4): sólo si cambia
                        notifyObservers("onShowMode",
                                        [on = c.on](EngineObserver& observer) { observer.onShowMode(on); });
                    return ok;
                }
                // --- WS-037 ---
                else if constexpr (std::is_same_v<T, NetworkSet>)
                {
                    // El cambio se publica ya (el cliente ve `network.lan` y su `result`) y se aplica en pump(),
                    // después de que las colas de salida se vacíen; ver applyPendingLan().
                    pendingLan_ = c.lan;
                    if (c.lan != network_.lan)
                    {
                        network_.lan = c.lan;
                        network_.addresses = listLanAddresses();
                    }
                    return ok;
                }
                // --- fin WS-037 ---
                else if constexpr (std::is_same_v<T, ControlDevices>)
                {
                    json devices = json::array();
                    for (const auto& device : midiDevices())
                        devices.push_back({{"id", device.id}, {"name", device.name}});
                    ok.data = json{{"devices", devices}}.dump(-1, ' ', false, json::error_handler_t::replace);
                    return ok;
                }
                else if constexpr (std::is_same_v<T, ControlSetDevice>)
                    return setControlDevice(c.device);
                else if constexpr (std::is_same_v<T, ControlSetOsc>)
                    return setControlOsc(c.osc);
                else if constexpr (std::is_same_v<T, ControlLearnStart>)
                {
                    if (const auto error = validateControlAction(session_, c.action))
                    {
                        EditOutcome outcome;
                        outcome.error = *error;
                        return outcome;
                    }
                    control_->learn().arm(c.action, c.label, Learn::Clock::now());
                    return ok;
                }
                else if constexpr (std::is_same_v<T, ControlLearnCancel>)
                {
                    control_->learn().cancel();
                    return ok;
                }
                else if constexpr (std::is_same_v<T, EngineShutdown>)
                    return shutdown(c.save, c.onlyIfLastUi, client);
                else
                    return ok; // los que atiende el servidor (meters.*, state.get)
            },
            command);
    }

    // --- informe de diagnóstico (WS-051 a) ----------------------------------------------------------------------

    static constexpr std::size_t kDiagnosticsNoticeCapacity = 50;

    /// Aviso a los clientes y, a la vez, al anillo de los últimos avisos del informe de diagnóstico.
    void notify(const Notice& notice)
    {
        recordDiagnostics("notice", notice.level, notice.code, notice.message, notice.reason, notice.nodeId,
                          notice.channelId);
        if (server_)
            server_->sendNotice(notice);
    }

    /// Anota una entrada en el anillo (50 como máximo; al llenarse cae la más antigua). Todo ocurre en main.
    void recordDiagnostics(const char* source, NoticeLevel level, std::string code, std::string message,
                           std::string reason = {}, PluginId nodeId = {}, ChannelId channelId = {})
    {
        const char* levelName = level == NoticeLevel::Error     ? "error"
                                : level == NoticeLevel::Warning ? "warning"
                                                                : "info";
        diagnosticsNotices_.push_back({engineClockMs(), source, levelName, std::move(code), std::move(message),
                                       std::move(reason), nodeId, channelId});
        while (diagnosticsNotices_.size() > kDiagnosticsNoticeCapacity)
            diagnosticsNotices_.pop_front();
    }

    static bool isDiagnosticsCommand(const Command& command)
    {
        return std::holds_alternative<DiagnosticsReport>(command) || std::holds_alternative<DiagnosticsSave>(command);
    }

    static std::string commandType(const Command& command)
    {
        return std::string(backlinedsp::commandType(command)); // WS-260 (e1): ExtensionCommand::type es un marcador
    }

    static std::string utcNow()
    {
        const auto now = std::time(nullptr);
        std::tm utc{};
#if defined(_WIN32)
        gmtime_s(&utc, &now);
#else
        gmtime_r(&now, &utc);
#endif
        char buffer[32];
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
        return buffer;
    }

    static std::string localStamp()
    {
        const auto now = std::time(nullptr);
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char buffer[32];
        std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
        return buffer;
    }

    DiagnosticsHost diagnosticsHost() const
    {
        DiagnosticsHost host;
        host.product = options_.product;
        host.appVersion = options_.appVersion;
        host.protocolVersion =
            std::to_string(kProtocolVersion.majorVersion) + "." + std::to_string(kProtocolVersion.minorVersion);
        host.generatedAt = utcNow();
        host.os = juce::SystemStats::getOperatingSystemName().toStdString();
        host.cpu = juce::SystemStats::getCpuModel().toStdString();
        host.cpuCores = juce::SystemStats::getNumCpus();
        host.memoryMb = static_cast<std::int64_t>(juce::SystemStats::getMemorySizeInMegabytes());
        host.hostName = juce::SystemStats::getComputerName().toStdString();
        {
            const auto dir = userDataDirectory().generic_u8string();
            host.dataDirectory.assign(dir.begin(), dir.end());
        }
        host.engineUptimeMs = engineClockMs();
        if (!sessionPath_.empty())
        {
            std::error_code ec;
            const auto size = fs::file_size(sessionPath_, ec);
            if (!ec)
                host.sessionBytes = static_cast<std::uint64_t>(size);
        }
        if (catalog_)
            for (const auto& entry : catalog_->blacklisted())
                host.blacklist.push_back({{"path", entry.path}, {"reason", entry.reason}, {"when", entry.when}});
        host.notices.assign(diagnosticsNotices_.begin(), diagnosticsNotices_.end());
        if (audioHost_) // WS-112
        {
            const auto r = audioHost_->recallStats();
            host.recall = {{"recalls", r.recalls},
                           {"fullRecalls", r.fullRecalls},
                           {"paramsSent", r.paramsSent},
                           {"paramsSkipped", r.paramsSkipped}};
            host.xrunHistory = json::array(); // WS-153: las últimas entradas del historial de cortes
            for (const auto& entry : audioHost_->recentXruns(kDiagnosticsXrunEntries))
                host.xrunHistory.push_back(xrunEntryJson(entry, false)); // WS-159: el informe no lleva procesos
            host.xrunLost = audioHost_->xrunLostEvents(); // WS-153 (QA): los que no llegaron al historial
            host.xrunLogNotWritten = audioHost_->xrunLogLinesNotWritten(); // WS-153 (QA): fallos del disco
        }
        if (server_) // WS-112
        {
            const auto q = server_->commandQueueStats();
            host.commandQueue = {
                {"pending", q.pending},     {"peakPending", q.peakPending},       {"limitPerClient", q.limitPerClient},
                {"limit", q.limit},         {"rejectedClient", q.rejectedClient}, {"rejectedEngine", q.rejectedEngine},
                {"maxWaitMs", q.maxWaitMs}, {"dispatched", q.dispatched},         {"busyPongs", q.busyPongs}};
        }
        return host;
    }

    /// El informe en el formato pedido ("markdown" o "json"). @thread main
    std::string composeDiagnostics(const std::string& format, bool includeNotices) const
    {
        const auto report = buildDiagnosticsReport(buildState(), diagnosticsHost(), includeNotices);
        if (format == "json")
            return report.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
        return renderDiagnosticsMarkdown(report);
    }

    /// `diagnostics.save`: ruta explícita (absoluta) o `<datos>/diagnostics/backlinedsp-<fecha>-<hora>.md|json`.
    EditOutcome saveDiagnostics(const DiagnosticsSave& c)
    {
        const bool asJson = c.format == "json";
        fs::path target;
        if (c.path)
        {
            if (c.path->empty())
                return failWith(ErrorCode::ProtocolBadMessage, "diagnostics.save: la ruta está vacía");
            target = fs::path(std::u8string(c.path->begin(), c.path->end()));
            if (!target.is_absolute())
                return failWith(ErrorCode::ProtocolBadMessage,
                                "diagnostics.save: la ruta debe ser absoluta: " + *c.path);
            std::error_code ec;
            if (fs::is_directory(target, ec))
                return failWith(ErrorCode::ProtocolBadMessage,
                                "diagnostics.save: la ruta es una carpeta, no un archivo: " + *c.path);
        }
        else
        {
            const auto directory = userDataDirectory() / "diagnostics";
            const auto stem = "backlinedsp-" + localStamp(); // WS-230 (b)
            const auto extension = asJson ? ".json" : ".md";
            target = directory / (stem + extension);
            std::error_code ec;
            for (int n = 2; fs::exists(target, ec) && n < 1000; ++n) // dos informes en el mismo segundo
                target = directory / (stem + "-" + std::to_string(n) + extension);
        }
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        if (ec)
            return failWith(ErrorCode::SessionIo, engine_texts::sessionIoReportFolder(ec.message()));
        const auto text = composeDiagnostics(c.format, c.includeNotices);
        const auto written = session_detail::writeFileAtomic(target, text, false);
        if (!written.ok)
            return failWith(ErrorCode::SessionIo, engine_texts::sessionIoReportWrite(engine_texts::causeIo(
                                                      written.causeCode, written.causeDetail, written.error)));
        const auto utf8 = target.generic_u8string();
        EditOutcome ok;
        ok.data =
            json{{"path", std::string(utf8.begin(), utf8.end())}, {"bytes", text.size()}, {"format", c.format}}.dump(
                -1, ' ', false, json::error_handler_t::replace);
        return ok;
    }
    // --- fin WS-051 (a) ------------------------------------------------------------------------------------------

    // --- botón de pánico (WS-050 a) ----------------------------------------------------------------------------

    /// Reloj monótono del motor en ms desde que se creó: `engine.panic.since` y `pong.clockMs`.
    std::uint64_t engineClockMs() const
    {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - clockStart_)
                .count());
    }

    /// Activa o desactiva el pánico (comando, CLI o MIDI). Sin cambio no hace nada (ni aviso). Con audio real lo
    /// aplica el grafo al instante (AudioHost::setPanic); sin él sólo se publica. Lo publica quien llama.
    void setPanic(bool on)
    {
        if (on == panic_)
            return;
        panic_ = on;
        panicSinceMs_ = on ? std::optional<std::uint64_t>(engineClockMs()) : std::nullopt;
        if (audioHost_)
            audioHost_->setPanic(on);
        urgentPanic_->setApplied(on); // WS-179 (c): el pedal que alterna (PC) sabe si pulsar es activar
        if (server_)
            notify(on ? noticeOf(NoticeLevel::Warning, "panic.on", engine_texts::panicOn())
                      : noticeOf(NoticeLevel::Info, "panic.off", engine_texts::panicOff()));
    }

    // --- remoto web (WS-037) ----------------------------------------------------------------------------------

    /// Aplica `network.set` al socket tras el pump del servidor: cierra y reata el puerto (corta a todos los clientes),
    /// guarda la preferencia y, si no se pudo, restaura el valor anterior y avisa.
    void applyPendingLan()
    {
        if (!pendingLan_)
            return;
        const bool wanted = *pendingLan_;
        pendingLan_.reset();
        if (server_->allowLan() == wanted)
        {
            writeLanPreference(wanted);
            return;
        }
        const auto outcome = server_->setAllowLan(wanted);
        if (outcome.ok)
        {
            writeLanPreference(wanted);
            return;
        }
        network_.lan = server_->allowLan();
        publishChanges(std::nullopt);
        Notice failed{NoticeLevel::Error, "network.lanFailed", outcome.error};
        failed.args = outcome.errorArgs; // WS-334 (fase 4)
        notify(std::move(failed));
    }

    // --- control externo: comandos de la entrega (b) de WS-018 -----------------------------------------------

    std::vector<MidiDeviceInfo> midiDevices() const
    {
        return options_.midiDeviceLister ? options_.midiDeviceLister() : listMidiInputs();
    }

    EditOutcome setControlDevice(const std::string& requested)
    {
        std::string id;
        if (!requested.empty())
        {
            const auto devices = midiDevices();
            auto found = std::find_if(devices.begin(), devices.end(),
                                      [&](const MidiDeviceInfo& d) { return d.id == requested; });
            if (found == devices.end())
                found = std::find_if(devices.begin(), devices.end(),
                                     [&](const MidiDeviceInfo& d) { return d.name == requested; });
            if (found == devices.end())
                return failWith(ErrorCode::ControlDeviceNotFound, engine_texts::controlDeviceNotFound(requested));
            id = found->id;
        }
        session_.control.midiDevice = id;
        markDirty();
        return {};
    }

    /// Aplica la configuración OSC; si el puerto no abre, restaura la anterior y responde `control.oscPortBusy`.
    EditOutcome setControlOsc(const OscSettings& osc)
    {
        const auto previous = session_.control.osc;
        session_.control.osc = osc;
        control_->configure(session_.control);
        if (osc.enabled && !control_->oscOpen())
        {
            const auto reason = control_->oscError();
            const auto failure = control_->oscFailure(); // antes de restaurar: `configure` lo borra
            session_.control.osc = previous;
            control_->configure(session_.control);
            // WS-334 (2a3): el motivo lo escribe el motor (`Osc.cpp`, en español, para el registro); aquí sale con la
            // forma que dice cuál de las tres cosas falló. Sin motivo, la forma base.
            switch (failure.kind)
            {
            case OscOpenFailure::Kind::InPortBusy:
                return failWith(ErrorCode::ControlOscPortBusy, engine_texts::controlOscInPortBusy(failure.inPort));
            case OscOpenFailure::Kind::ReceiveFailed:
                return failWith(ErrorCode::ControlOscPortBusy, engine_texts::controlOscReceiveFailed(failure.inPort));
            case OscOpenFailure::Kind::OutputFailed:
                return failWith(ErrorCode::ControlOscPortBusy,
                                engine_texts::controlOscOutputFailed(failure.outHost, failure.outPort, failure.inPort));
            case OscOpenFailure::Kind::None:
                break;
            }
            if (reason.empty())
                return failWith(ErrorCode::ControlOscPortBusy, engine_texts::controlOscPortBusy(osc.inPort));
            return failWith(ErrorCode::ControlOscPortBusy, reason);
        }
        markDirty();
        return {};
    }

    /// WS-249 (a): `session.new`. Sesión vacía «Sin título», sin ruta, limpia y sin avisos de carga.
    void startNewSession(const char* type = "session.new", const std::string& requestedName = {})
    {
        const std::string name = requestedName.empty() ? std::string() : sanitizedSessionName(requestedName);
        ++loadId_; // WS-195 (f): una sesión nueva no tiene avisos de carga: se vacía la lista de la anterior
        loadNotices_.clear();
        session_ = newSession(name);
        unsavedName_ = name == "Sin título" ? std::string() : name; // WS-348
        takeBaseline();                                             // WS-233
        liveDirty_.clear();                                         // WS-249 (a): replaceSession() cierra las carátulas
        liveDirtyOpen_.clear();                                     // WS-254
        preserveOriginal_ = false;                                  // WS-233
        sessionPath_.clear();
        importedFrom_.clear(); // WS-230 (b)
        readOnly_ = false;
        readOnlySchema_ = 0; // WS-236
        dirty_ = false;
        gestures_.clear();
        soloed_.clear();      // WS-025 (b)
        listenHolds_.clear(); // WS-219 (b2)
        pluginHolds_.clear(); // WS-220 (a): AudioHost::replaceSession() vacía su copia
        appliedPluginListen_.clear();
        autosave_->setOriginalFile({});
        syncListenToAudio();       // WS-252 (b): antes de replaceSession; los solos ya están vacíos (sin aviso)
        replaceAudioSession(type); // WS-056; WS-264 (a, ronda 2): termina hacia delante
        syncInputListen();
        notifyObservers("onSessionLoaded", [](EngineObserver& observer) { observer.onSessionLoaded(); }); // WS-260 (e4)
    }

    EditOutcome loadSession(const fs::path& file, const char* type = "session.load")
    {
        auto loaded = loadSessionFile(file);
        if (!loaded.session)
            return failWith(ErrorCode::SessionIo, engine_texts::sessionIoOpenFailed(firstIssueCause(loaded)));
        loadChangesFile_ = rewriteWouldChange(file, *loaded.session); // WS-233
        session_ = std::move(*loaded.session);
        unsavedName_.clear(); // WS-348
        readOnly_ = loaded.readOnly;
        adoptSessionPath(file, loaded.importedLegacyFormat);  // WS-230 (b)
        eraseReadOnlyMark(session_.unknown);                  // WS-236 (H5)
        takeBaseline();                                       // WS-233
        liveDirty_.clear();                                   // WS-249 (a): replaceSession() cierra las carátulas
        liveDirtyOpen_.clear();                               // WS-254
        readOnlySchema_ = readOnly_ ? schemaOfFile(file) : 0; // WS-236
        dirty_ = false;
        gestures_.clear();
        soloed_.clear();      // WS-025 (b)
        listenHolds_.clear(); // WS-219 (b2)
        pluginHolds_.clear(); // WS-220 (a)
        appliedPluginListen_.clear();
        autosave_->setOriginalFile(sessionPath_);
        resolveMissingPlugins();
        noticeOverEdition();       // WS-025 (b)
        syncListenToAudio();       // WS-252 (b): antes de replaceSession; los solos ya están vacíos (sin aviso)
        replaceAudioSession(type); // WS-056; WS-264 (a, ronda 2): termina hacia delante
        syncInputListen();
        reportLoadIssues(loaded);
        recordRecent(); // WS-249 (a)
        // WS-260 (e4): sólo una carga correcta (las que fallan salen antes, sin tocar la sesión)
        notifyObservers("onSessionLoaded", [](EngineObserver& observer) { observer.onSessionLoaded(); });
        return {};
    }

    // --- WS-249 (a): sesiones recientes, recuperación y nombre ------------------------------------------------------

    /// Anota en las recientes la sesión abierta o guardada. Una importada de un `.wstage` cuenta con su ruta de origen
    /// (la `.backline` que se escribirá al guardar aún no existe).
    void recordRecent()
    {
        if (!recent_)
            return;
        recent_->add(importedFrom_.empty() ? sessionPath_ : importedFrom_);
        refreshRecentView();
    }

    /// Reconstruye `session.recent` (con «existe» mirado ahora en el disco) y devuelve si cambió.
    bool refreshRecentView()
    {
        std::vector<RecentView> view;
        if (recent_)
            for (std::size_t i = 0; i < recent_->paths().size(); ++i)
            {
                const auto& text = recent_->paths()[i];
                const auto file = RecentSessions::fromUtf8(text);
                std::error_code ec;
                view.push_back({text, RecentSessions::toUtf8(file.stem()), fs::is_regular_file(file, ec),
                                i < recent_->usedAt().size() ? recent_->usedAt()[i] : std::string()});
            }
        const auto same = [](const RecentView& a, const RecentView& b)
        { return a.path == b.path && a.name == b.name && a.exists == b.exists && a.usedAt == b.usedAt; };
        const bool changed =
            view.size() != recentView_.size() || !std::equal(view.begin(), view.end(), recentView_.begin(), same);
        recentView_ = std::move(view);
        return changed;
    }

    /// Cada pocos segundos: ¿apareció o desapareció algún archivo de la lista? (el disco cambia sin avisar). También
    /// detecta cambios hechos sólo dentro de la carátula de un plugin que nadie notificó (WS-249 a, CA-a5).
    void pumpSessionHousekeeping()
    {
        const auto now = std::chrono::steady_clock::now();
        bool changed = false;
        if (now - lastRecentCheck_ >= std::chrono::seconds(2))
        {
            lastRecentCheck_ = now;
            changed = refreshRecentView();
        }
        changed = pumpLiveDirty(now) || changed;
        if (changed)
            publishChanges(std::nullopt);
    }

    /// WS-249 (a, CA-a5): sólo los plugins con la carátula abierta (sin ninguna, el usuario no puede estar cambiando el
    /// estado interno de un plugin) y como mucho UNA pasada por vuelta de main: el getState() de un plugin comparado
    /// con su referencia, sin serializar la sesión (LiveDirtyWatch). true si la sesión acaba de pasar a `dirty`.
    /// WS-254: también con la sesión ya modificada (mismo coste por pasada: sólo deja de pararse), para que lo
    /// cambiado sólo en la carátula llegue al autoguardado, que pide getState() sólo a los plugins marcados. Con la
    /// sesión modificada se marcan además la carátula que fija su referencia (lo tocado mientras se estabilizaba) y la
    /// que se cierra (lo último tocado en ella); al pasar de limpia a modificada, todas las abiertas (markDirty).
    bool pumpLiveDirty(std::chrono::steady_clock::time_point now)
    {
        if (!audioHost_)
            return false;
        if (now - lastOpenEditorsCheck_ >= kLiveDirtyEditorsInterval)
        {
            lastOpenEditorsCheck_ = now;
            auto open = options_.liveDirtyOpenEditors ? options_.liveDirtyOpenEditors() : audioHost_->openEditors();
            if (dirty_ && options_.autosave) // WS-254: las carátulas que se acaban de cerrar
                for (const auto id : liveDirtyOpen_)
                    if (std::find(open.begin(), open.end(), id) == open.end())
                        autosave_->markPluginStateDirty(id);
            liveDirty_.setOpenEditors(open);
            liveDirtyOpen_ = std::move(open);
        }
        const auto pass = liveDirty_.pump([this](PluginId id) { return audioHost_->probeState(id); });
        if (!pass)
            return false;
        if (options_.liveDirtyObserver)
            options_.liveDirtyObserver(*pass);
        if (pass->armed && pass->changed)
        {
            const bool wasDirty = dirty_;
            markDirty();
            if (options_.autosave) // como un cambio de estado que el plugin sí notifica (pumpAudio): el autoguardado lo
                autosave_->markPluginStateDirty(pass->plugin); // captura
            return !wasDirty;
        }
        if (pass->armedNow && dirty_ && options_.autosave) // WS-254: lo tocado mientras la carátula se estabilizaba
            autosave_->markPluginStateDirty(pass->plugin);
        return false;
    }

    /// La sesión en curso se abandona por orden del usuario (`session.new`, `session.load`, `session.revert`): se
    /// descarta lo que la acompaña en el disco SIN perderlo (WS-249 a, ronda 4).
    ///  1. Su autoguardado (el último que escribió el servicio) se aparta a `.descartado` (R5): ni el cierre limpio ni
    ///  el
    ///     siguiente arranque lo ofrecen como recuperación.
    ///  2. Si la sesión venía de un autoguardado recuperado (`recovered_`), ese también se aparta (R1). Se aparta con
    ///  un
    ///     nombre alternativo único si el habitual no sirve.
    /// La sesión que sustituye a esta NUNCA figura como recuperada, ocurra lo que ocurra con el disco (R2):
    /// `recovered_` se suelta siempre. Si algún autoguardado no se pudo apartar de ninguna forma, se queda intacto en
    /// su carpeta (el servicio lo da por conservado y no lo sobrescribe, ni con el mismo id), se avisa con
    /// `session.recoveryKept` y el siguiente arranque lo ofrece otra vez. Devuelve false en ese caso. Cuando lo
    /// recuperado se GUARDA (más abajo) sí se borra: ya está a salvo en su archivo.
    bool dropRecovery()
    {
        bool ok = autosave_->setAsideAbandoned(); // antes que lo recuperado: espera a las escrituras en curso
        if (recovered_)
        {
            const auto candidate = *recovered_;
            recovered_.reset();
            if (!autosave_->setAsideRecovery(candidate))
                ok = false;
        }
        if (!ok)
            notify(noticeOf(NoticeLevel::Warning, "session.recoveryKept", engine_texts::sessionRecoveryKept()));
        return ok;
    }

    /// `session.revert` (S5): vuelve a la versión guardada de una sesión recuperada de un autoguardado.
    EditOutcome revertSession()
    {
        if (!recovered_)
            return failWith(ErrorCode::SessionNothingToRevert, engine_texts::sessionNothingToRevert());
        const auto original = recovered_->originalFile;
        if (original.empty())
        {
            dropRecovery();
            startNewSession("session.revert"); // nunca se guardó: sólo se puede volver a una sesión vacía
            return {};
        }
        auto outcome = loadSession(original, "session.revert");
        if (outcome.ok())
            dropRecovery();
        return outcome;
    }

    /// Nombre de la sesión: el del archivo sin extensión; «Sin título» mientras no tenga ruta.
    std::string publishedSessionName() const
    {
        if (sessionPath_.empty())
            return unsavedName_.empty() ? std::string("Sin título") : unsavedName_; // WS-348
        return RecentSessions::toUtf8(sessionPath_.stem());
    }

    static RecoveredView toRecoveredView(const RecoveryCandidate& candidate)
    {
        return {candidate.autosavedUnixMs,
                candidate.originalFile.empty() ? std::string() : RecentSessions::toUtf8(candidate.originalFile)};
    }

    /// WS-215: un `channel.set` con `chainOutGainDb` (un cliente de la beta.17 o la beta.18) no falla: la ganancia de
    /// salida de la cadena ya no existe, se ignora y se avisa a los clientes con `channel.chainOutGainRetired`.
    void noticeRetiredChainOutGain(const Command& command)
    {
        const auto* set = std::get_if<ChannelSet>(&command);
        if (set == nullptr || !set->retiredChainOutGainDb)
            return;
        Notice retired = noticeOf(
            NoticeLevel::Warning, "channel.chainOutGainRetired",
            engine_texts::channelChainOutGainRetired(ownChannelName(set->channelId), channelName(set->channelId)));
        retired.channelId = set->channelId; // WS-257
        notify(std::move(retired));
    }

    /// Avisos de carga de una sesión (los Warning y Error) a los clientes y al registro de avisos del informe de
    /// diagnóstico. WS-188: también los de la sesión de arranque (sin clientes aún: sólo al registro), donde antes se
    /// perdían; p. ej. `session.gainOutOfRange` de una ganancia saturada al cargar.
    ///
    /// WS-195 (f): los avisos de la ÚLTIMA carga se guardan con un `loadId` creciente y se entregan a cada cliente que
    /// se conecta después (CommandHandler::noticesForNewClient): la sesión de arranque (`--session`) se carga antes de
    /// que haya clientes y sus avisos se perdían. Una carga nueva (o una sesión nueva) sustituye la lista, vacía si no
    /// hay avisos.
    void reportLoadIssues(const SessionParseResult& loaded)
    {
        ++loadId_;
        loadNotices_.clear();
        bool anyWarning = false; // WS-233
        for (const auto& issue : loaded.issues)
            if (issue.severity != IssueSeverity::Info)
            {
                Notice notice{issue.severity == IssueSeverity::Error ? NoticeLevel::Error : NoticeLevel::Warning,
                              issue.code, issue.message, loadId_};
                // WS-334 (fase 4ab, C3): sólo un AVISO lleva `args` (su plantilla está en `engine.notice.*`); un error
                // es un motivo (`engine.cause.*`, va en `firstIssueCause`). R4: pasados de dos niveles, el texto.
                if (issue.severity == IssueSeverity::Warning && !issue.args.empty() &&
                    engine_texts::argsDepth(nlohmann::json::parse(issue.args, nullptr, false)) <= 2)
                    notice.args = issue.args;
                loadNotices_.push_back(notice);
                anyWarning = true; // WS-233
                notify(notice);
            }
        // WS-233: la copia del original sólo si hubo avisos Y guardar cambiaría el archivo: los avisos de «se conserva»
        // (datos ajenos, claves desconocidas) no cambian nada y no acumulan copias en cada ciclo editar-cerrar.
        preserveOriginal_ = anyWarning && loadChangesFile_;
    }

    /// WS-195 (f): CommandHandler. Los avisos de la última carga, sólo para el cliente que acaba de conectarse.
    std::vector<Notice> noticesForNewClient(const ClientInfo&) override
    {
        auto notices = dataNotices_; // WS-230 (b): migración de la carpeta de datos, antes que los de la sesión
        // WS-260 (e2): módulos que no arrancaron, tras los de datos y antes de los de la sesión
        notices.insert(notices.end(), moduleNotices_.begin(), moduleNotices_.end());
        notices.insert(notices.end(), loadNotices_.begin(), loadNotices_.end());
        return notices;
    }

    EditOutcome saveSession(const std::optional<fs::path>& path)
    {
        // WS-236: una sesión de sólo lectura nunca se guarda sobre su archivo original, ni sin ruta ni con la ruta
        // explícita (mayúsculas, `..`, barra final, relativa o enlace incluidos): sólo «Guardar como» a otro archivo.
        if (readOnly_ && (!path || sameFile(*path, sessionPath_)))
            return failWith(ErrorCode::SessionReadOnly, engine_texts::sessionReadOnly());
        const fs::path target = path ? *path : sessionPath_;
        if (target.empty())
            return failWith(ErrorCode::SessionIo, engine_texts::sessionIoNoPath());
        // WS-236 (H4): ningún guardado (de cualquier sesión, «Guardar como» incluido) escribe sobre un archivo que YA
        // existe y es una sesión de un esquema más nuevo que el que esta versión entiende. Lectura mínima del destino;
        // si no se puede leer o no es una sesión, se permite como siempre.
        if (schemaOfFile(target) > kSessionSchemaVersion)
            return failWith(ErrorCode::SessionReadOnly, engine_texts::sessionReadOnlyTargetNewer());
        session_.savedWith = {options_.product, options_.appVersion, osName()};
        // WS-249 (a): «Guardar como» con otra ruta: el nombre guardado dentro del archivo es el del archivo nuevo. Con
        // la misma ruta no se toca (la sesión se reescribe byte a byte igual si no cambió nada).
        if (!sameFile(target, sessionPath_))
            session_.name = RecentSessions::toUtf8(target.stem());
        StateCaptureResult captured;
        if (audioHost_) // WS-056: el estado actual de cada plugin, no el que tenía al cargar
        {
            audioHost_->flushParamUpdates(session_);
            captured = audioHost_->captureAllStates(session_);
        }
        // WS-233: la primera vez que se sobrescribe un archivo que al cargarse dio avisos, su contenido original se
        // copia aparte (el `.bak` de siempre lo pisaría en el segundo guardado).
        // Guardar la sesión manda: si la copia falla se guarda igualmente y se avisa (`session.originalCopyFailed`).
        bool originalCopyFailed = false;
        if (preserveOriginal_ && !sessionPath_.empty() && target == sessionPath_)
        {
            const auto copy = preserveOriginalFile(target);
            originalCopyFailed = !copy.empty() && copy != "ok";
        }
        const auto written = saveSessionFile(target, session_, true);
        if (!written.ok)
            return failWith(ErrorCode::SessionIo, engine_texts::sessionIoSaveFailed(engine_texts::causeIo(
                                                      written.causeCode, written.causeDetail, written.error)));
        sessionPath_ = target;
        importedFrom_.clear(); // WS-230 (b): ya hay un archivo nuevo; el original antiguo sigue como estaba
        readOnly_ = false;
        dirty_ = false;
        preserveOriginal_ = false; // WS-233: el archivo ya se sobrescribió: no queda original que copiar
        takeBaseline();            // WS-233
        // WS-249 (a, CA-a5): con la carátula abierta, la referencia de cada plugin pasa a ser lo que se acaba de
        // guardar (salvo si su getState falló: vuelve a esperar a que su estado se estabilice).
        liveDirty_.rearm(
            [&](PluginId id) -> const PluginState*
            {
                if (std::find(captured.failed.begin(), captured.failed.end(), id) != captured.failed.end())
                    return nullptr;
                const PluginModel* model = findPlugin(id);
                return model != nullptr && model->state ? &*model->state : nullptr;
            });
        readOnlySchema_ = 0; // WS-236: ya no es de sólo lectura
        if (recovered_) // WS-236: lo recuperado ya está guardado (p. ej. con «Guardar como» si era de sólo lectura)
        {
            autosave_->discardRecovery(*recovered_);
            recovered_.reset();
        }
        autosave_->setOriginalFile(sessionPath_);
        recordRecent(); // WS-249 (a)
        if (originalCopyFailed)
            notify(noticeOf(NoticeLevel::Warning, "session.originalCopyFailed",
                            engine_texts::sessionOriginalCopyFailed(target.filename().string())));
        notifyObservers("onSessionSaved", // WS-260 (e4): sólo el guardado explícito (el autoguardado no pasa por aquí)
                        [&target](EngineObserver& observer) { observer.onSessionSaved(target); });
        return {};
    }

    /// WS-233: línea base de «sin cambios»: la serialización de la sesión tal como quedó al cargarla (ya corregida), al
    /// crear una sesión nueva y tras cada guardado correcto.
    void takeBaseline()
    {
        baseline_ = serializeSession(session_);
    }

    // --- WS-236: sesión de sólo lectura (esquema más nuevo), autoguardado y rutas
    // ---------------------------------------

    /// Esquema declarado por el archivo SI es una sesión de BacklineDSP (raíz con `format` == `kSessionFormat` y
    /// `schemaVersion` entero); 0 si no se puede leer o no es una sesión (WS-238).
    /// Un archivo que cabe en 64 KiB se lee y analiza entero; uno mayor se sondea con un analizador SAX sobre sus
    /// primeros 64 KiB, que no construye el documento. Si ahí no aparecen las dos claves de la raíz (nuestro
    /// serializador las escribe al principio, pero otro escritor podría no hacerlo) se recurre a la lectura entera.
    static int schemaOfFile(const fs::path& file)
    {
        constexpr std::size_t kProbeBytes = 64 * 1024;
        try
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return 0;
            std::string head(kProbeBytes, '\0');
            in.read(head.data(), static_cast<std::streamsize>(head.size()));
            head.resize(static_cast<std::size_t>(in.gcount()));
            if (head.size() < kProbeBytes) // el archivo entero ya está leído
                return sessionSchemaOf(nlohmann::json::parse(head, nullptr, false));

            SessionProbe probe;
            nlohmann::json::sax_parse(head, &probe, nlohmann::json::input_format_t::json, false);
            if (probe.decided)
                return probe.result;

            in.clear();
            in.seekg(0);
            std::ostringstream bytes;
            bytes << in.rdbuf();
            return sessionSchemaOf(nlohmann::json::parse(bytes.str(), nullptr, false));
        }
        catch (const std::exception&)
        {
            return 0;
        }
    }

    /// WS-236 (H5): la clave reservada la escribe SÓLO este motor, en el autoguardado de una sesión de sólo lectura.
    /// Una que llegue en un archivo de sesión (de fábrica, o copiada) no vale nada: se quita al cargar y nunca se
    /// vuelve a escribir.
    static void eraseReadOnlyMark(std::string& unknown)
    {
        if (unknown.empty())
            return;
        auto doc = nlohmann::json::parse(unknown, nullptr, false);
        if (!doc.is_object() || doc.erase(kReadOnlyKey) + doc.erase(kLegacyReadOnlyKey) == 0)
            return;
        unknown = doc.empty() ? std::string() : doc.dump();
    }

    /// `unknown` de la raíz con la marca de sólo lectura añadida ({schemaVersion, original}).
    std::string withReadOnlyMark(const std::string& unknown) const
    {
        auto doc = unknown.empty() ? nlohmann::json::object() : nlohmann::json::parse(unknown, nullptr, false);
        if (!doc.is_object())
            doc = nlohmann::json::object();
        doc[kReadOnlyKey] = {{"schemaVersion", readOnlySchema_ > 0 ? readOnlySchema_ : schemaOfFile(sessionPath_)},
                             {"original", sessionPath_.generic_string()}};
        return doc.dump();
    }

    /// ¿Son la misma ruta? Normalizada (`..`, `.`, barra final, relativa) y, en Windows, sin distinguir mayúsculas; y
    /// `fs::equivalent` cuando ambas existen (enlaces, 8.3, mayúsculas del disco).
    static bool sameFile(const fs::path& a, const fs::path& b)
    {
        if (a.empty() || b.empty())
            return false;
        std::error_code ec;
        if (fs::exists(a, ec) && fs::exists(b, ec) && fs::equivalent(a, b, ec))
            return true;
        auto normal = [](const fs::path& p)
        {
            std::error_code e;
            auto text = fs::weakly_canonical(fs::absolute(p, e), e).lexically_normal().generic_string();
            while (text.size() > 1 && text.back() == '/')
                text.pop_back();
#ifdef _WIN32
            for (auto& c : text)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#endif
            return text;
        };
        return normal(a) == normal(b);
    }

    /// Aviso de esquema más nuevo igual que el de la carga normal (SessionIo.cpp, `session.newerSchema`).
    static std::string newerSchemaText(int schema)
    {
        return engine_texts::sessionNewerSchema(schema, kSessionSchemaVersion).message;
    }

    /// WS-233: ¿la sesión viva difiere de la línea base? Hace lo mismo que el guardado (`flushParamUpdates` +
    /// `captureAllStates`) y compara la serialización con la línea base, no con sí misma: así ve también lo que cambió
    /// en memoria sin `markDirty()` (p. ej. los parámetros que un plugin re-declara, `AudioHost` `layoutChanged`) y lo
    /// que ningún plugin notificó (su estado interno). En la duda (sin línea base, o un plugin no entregó su estado)
    /// devuelve true: se guarda, como antes de WS-233. Sólo al cerrar: la comprobación periódica de `dirty` con la
    /// carátula abierta (WS-249 a) NO usa esto, que serializa la sesión entera (ver pumpLiveDirty).
    bool liveStateDiffers()
    {
        bool failed = false;
        if (audioHost_)
        {
            audioHost_->flushParamUpdates(session_);
            failed = !audioHost_->captureAllStates(session_).failed.empty();
        }
        return failed || baseline_.empty() || serializeSession(session_) != baseline_;
    }

    /// WS-233: ¿guardar esta sesión cargada de `file` cambiaría su contenido (no es idéntica byte a byte)?
    static bool rewriteWouldChange(const fs::path& file, const SessionModel& session)
    {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream bytes;
        bytes << in.rdbuf();
        return bytes.str() != serializeSession(session);
    }

    /// WS-233: copia `file` a `<nombre>.original-AAAAMMDD-HHMMSS.bak` (con `-2`, `-3`… si ya existe: nunca pisa).
    /// Devuelve "" si no había archivo que copiar, "ok" si lo copió o el motivo del error.
    static std::string preserveOriginalFile(const fs::path& file)
    {
        std::error_code ec;
        if (!fs::exists(file, ec))
            return {};
        const auto now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
        fs::path copy;
        bool found = false;
        for (int n = 1; n <= 9 && !found; ++n) // acotado: nunca se pisa una copia, pero tampoco se busca sin fin
        {
            copy = file;
            copy += std::string(".original-") + stamp + (n == 1 ? "" : "-" + std::to_string(n)) + ".bak";
            found = !fs::exists(copy, ec);
        }
        if (!found)
            return "ya hay demasiadas copias con ese nombre";
        fs::copy_file(file, copy, fs::copy_options::none, ec);
        return ec ? ec.message() : "ok";
    }

    EditOutcome shutdown(bool save, bool onlyIfLastUi, const ClientInfo& client)
    {
        // --- WS-198: con otra interfaz de escritorio conectada, cerrar una ventana no apaga el motor de la otra ---
        if (onlyIfLastUi)
        {
            const bool otherUi = std::any_of(clients_.begin(), clients_.end(), [&](const ClientInfo& other)
                                             { return other.clientId != client.clientId && isDesktopUi(other); });
            if (otherUi)
            {
                EditOutcome kept;
                kept.data = R"({"kept":true})";
                return kept;
            }
        }
        // --- fin WS-198 ---
        // WS-233: se guarda al cerrar sólo si hay cambios; una sesión abierta y cerrada sin tocar deja su archivo
        // intacto. «Cambios» incluye los que no notificó nadie (el estado interno de un plugin tras elegir un preset en
        // su carátula, parámetros pendientes): se captura el estado vivo y se compara con el de la sesión.
        // Si el archivo de la sesión ya no es un archivo (se borró, o es una carpeta) tampoco se confía en que «no hay
        // nada que guardar»: se intenta guardar, y si no se puede, el cierre se rechaza (protección de WS-198 c2).
        if (save && !dirty_ && !readOnly_ && !sessionPath_.empty() && !fs::is_regular_file(sessionPath_))
            dirty_ = true;
        if (save && !dirty_ && liveStateDiffers()) // WS-236: también en sólo lectura
            dirty_ = true;
        if (save && dirty_)
        {
            if (!sessionPath_.empty() && !readOnly_)
            {
                if (auto outcome = saveSession(std::nullopt); !outcome.ok())
                    return outcome;
            }
            else if (options_.autosave)
            {
                autosave_->saveNow();
                // WS-236: una sesión de sólo lectura no se puede guardar sobre su archivo: su cambio vive en el
                // autoguardado final, que NO se descarta al parar; el siguiente arranque lo recupera (también como sólo
                // lectura).
                if (readOnly_)
                    keepAutosave_ = true;
            }
        }
        shutdownRequested_ = true;
        return {};
    }

    // --- WS-056: audio real ---------------------------------------------------------------------------------------

    void createAudioHost()
    {
        AudioHostOptions audio;
        audio.limits = options_.limits;
        audio.engineFactory = options_.audioEngineFactory;
        audio.formatsFactory = options_.pluginFormats;
        audio.displayProvider = options_.editorDisplayProvider;        // WS-068 (a)
        audio.coldEditorMeasure = options_.coldEditorMeasure;          // WS-115
        audio.foregroundGuardian = options_.foregroundGuardian;        // WS-125
        audio.thumbnailDirectory = userDataDirectory() / "thumbnails"; // WS-086 (b): la última vista de cada tipo
        // WS-112: mientras main instancia un plugin, el latido lo contesta el hilo de red (como mucho
        // kMainBusyPongMaxMs)
        audio.longOperation = [this](bool busy)
        {
            if (server_)
                server_->setMainBusy(busy);
        };
        // WS-153: registro de cortes de audio en disco y `atMs` del historial con el reloj de `pong.clockMs`
        audio.xrunLogDirectory = userDataDirectory() / "logs";
        audio.engineClockMs = [this] { return engineClockMs(); };
        // WS-159: los 3 procesos con más CPU de la última muestra acompañan a cada corte nuevo (sólo con el
        // muestreador activo; coincidencia en el tiempo, no causa demostrada)
        audio.topProcesses = [this] { return processSampler_->peekTop(3); };
        audio.urgentPanic = urgentPanic_; // WS-179 (c): el grafo lo lee una vez por bloque
        // WS-260 (e4): sólo con observadores (la Free, ninguno: vacía). Main: se encola y pumpAudio() lo entrega al
        // final, fuera del AudioHost.
        if (!observers_.empty())
            audio.cutAdded = [this](const XrunEntry& entry)
            {
                if (!observers_.empty()) // tras stopModules() ya no hay a quién entregarlo
                    pendingCuts_.push_back(xrunEntryJson(entry).dump(-1, ' ', false, json::error_handler_t::replace));
            };
        audioHost_ = std::make_unique<AudioHost>(std::move(audio), *catalog_);
        syncListenToAudio(); // WS-252 (b): la escucha de la sesión de arranque, antes de cargarla
        audioHost_->begin(session_);
    }

    /// Aplica un comando que edita el modelo: con audio real, sobre copia y commit al grafo (AudioHost); si no, el
    /// procesador nulo de WS-017. WS-260 (e4): un `snapshot.recall` pasa antes por los RecallShaper (sobre una copia;
    /// el snapshot guardado no cambia) y, si sale bien, se avisa a los EngineObserver.
    EditOutcome applyEdit(const Command& command, ChangeSource source)
    {
        const auto* recall = std::get_if<SnapshotRecall>(&command);
        std::optional<Snapshot> shaped;
        if (recall != nullptr && !shapers_.empty())
            shaped = shapedRecall(recall->snapshotId);
        EditOutcome outcome;
        {
            const ShapedRecallSwap swap(session_.snapshots, shaped); // el original vuelve al salir del bloque
            outcome = applyEditToModel(command, source);
        }
        if (recall != nullptr && outcome.ok())
            notifyObservers("onSnapshotRecalled",
                            [id = recall->snapshotId](EngineObserver& observer) { observer.onSnapshotRecalled(id); });
        return outcome;
    }

    /// applyEdit() sin módulos: el camino de siempre.
    EditOutcome applyEditToModel(const Command& command, ChangeSource source)
    {
        if (audioHost_)
        {
            auto outcome = audioHost_->applyEdit(session_, command, source, soloed_);
            // WS-249 (a, CA-a5): un cue cambia el estado de los plugins (sus parámetros llegan por el audio poco
            // después): las carátulas abiertas vuelven a esperar a que su estado se estabilice antes de comparar.
            if (outcome.ok() && std::holds_alternative<SnapshotRecall>(command))
                liveDirty_.resettle();
            return outcome;
        }
        SessionEditor editor(session_, options_.limits);
        return editor.apply(command);
    }

    /// Carga diferida, dispositivo, mantenimiento, medidores y avisos del audio; publica lo que cambió.
    void pumpAudio()
    {
        if (!audioHost_)
            return;
        // WS-211: los medidores de etapa se miden sólo mientras algún cliente los pide (apagado = «sin dato»)
        const bool wantStageMeters = server_->stageMetersRequested();
        if (wantStageMeters != audioHost_->stageMeters())
            audioHost_->setStageMeters(wantStageMeters);
        auto pumped = audioHost_->pump(session_, soloed_);
        for (const auto& notice : pumped.notices)
            notify(notice);
        // WS-252 (a2, T6): el destino de los solos cambió (salida de escucha designada, quitada, disponible o no, u
        // otro dispositivo de salida). Se quitan todos en el acto (contrato de AudioPumpResult::soloCleared) y se
        // avisa: un solo nunca cambia de destino por sorpresa.
        if (pumped.soloCleared && !soloed_.empty())
        {
            soloed_.clear();
            pumped.stateChanged = true;
            // WS-257: el texto dice la causa; sin causa conocida, el genérico de WS-253.
            const std::string& cause = *pumped.soloCleared;
            Notice notice = noticeOf(NoticeLevel::Warning, "solo.cleared", engine_texts::soloCleared(cause));
            notice.reason = cause; // WS-252 (b) y WS-257: "listenOutputsChanged" o "deviceChanged"
            notify(std::move(notice));
        }
        noticeListenAvailability();          // WS-252 (b)
        for (const auto& entry : pumped.log) // WS-125: al registro del informe, sin difundir
            recordDiagnostics("engine", entry.level, entry.code, entry.message,
                              entry.reason,                   // WS-264 (c1): con `reason`
                              entry.nodeId, entry.channelId); // WS-257: y con su sujeto
        if (pumped.meters)
            server_->sendMeters(*pumped.meters);
        for (const auto id : pumped.pluginStateDirty)
        {
            markDirty();
            if (options_.autosave)
                autosave_->markPluginStateDirty(id);
        }
        bool commands = false;
        for (const auto& command : pumped.commands) // barra del editor (bypass): mismo camino que un comando
        {
            try // WS-264 (a, capa 2): una que lanza no corta las demás ni el resto de la vuelta
            {
                if (applyEdit(command, ChangeSource::Client).ok())
                {
                    markDirty();
                    commands = true;
                }
            }
            catch (const std::exception& error)
            {
                eventException(command, "editor", error.what());
                commands = true;
            }
            catch (...)
            {
                eventException(command, "editor", "excepción desconocida");
                commands = true;
            }
        }
        if (pumped.stateChanged || pumped.sessionChanged || commands || !pumped.pluginStateDirty.empty())
            publishChanges(std::nullopt);
        // WS-086 (b): las miniaturas nuevas, después del resto y en su propio delta
        if (pumped.thumbnailsChanged)
        {
            audioHost_->commitThumbnails();
            publishChanges(DeltaCause{0, 0, "thumbnail"});
        }
        deliverCuts(); // WS-260 (e4): al final, fuera del AudioHost
    }

    /// `plugin.thumbnail` (WS-086 b, ADR-0009 anexo B): con audio real lo resuelve el AudioHost, quizá en un pump()
    /// posterior; sin él no hay miniaturas. No deja avisos en el diagnóstico: es una consulta que la UI repite por cada
    /// tarjeta y `plugin.noThumbnail` es lo normal en un plugin que nunca se abrió.
    void requestThumbnail(const PluginThumbnail& request, std::uint64_t requestId, ReplyFn reply)
    {
        auto respond = [this, requestId, reply](EditOutcome outcome)
        {
            Result result;
            result.requestId = requestId;
            result.ok = outcome.ok();
            result.revision = revision_;
            result.error = outcome.error;
            result.data = outcome.data;
            reply(std::move(result));
        };
        if (audioHost_)
        {
            audioHost_->requestThumbnail(request, session_, std::move(respond));
            return;
        }
        if (request.nodeId && !findPlugin(*request.nodeId))
            respond(failWith(ErrorCode::NotFoundNode, engine_texts::notFoundNode(toString(*request.nodeId))));
        else if (request.ref && !(catalog_ && catalog_->find(request.ref->format, request.ref->uid)))
            respond(failWith(ErrorCode::NotFoundPlugin, engine_texts::notFoundPlugin(request.ref->uid)));
        else
            respond(failWith(ErrorCode::PluginNoThumbnail, engine_texts::pluginNoThumbnailNoRole()));
    }

    /// `audio.setDevice`: la preferencia de la sesión cambia sólo si el dispositivo abre; si falla, el motor queda sin
    /// audio con `engine.audio.lastError` y el `result` lleva `audio.deviceFailed`.
    void setAudioDevice(const ClientInfo& client, const CommandEnvelope& envelope, ReplyFn reply)
    {
        const AudioDeviceSetup setup = std::get<AudioSetDevice>(envelope.command).setup;
        const DeltaCause cause{client.clientId, envelope.requestId, {}};
        const auto requestId = envelope.requestId;
        publishChanges(cause); // `starting`
        audioHost_->requestDevice(setup,
                                  [this, setup, cause, requestId, reply](std::optional<ErrorInfo> error)
                                  {
                                      if (!error)
                                      {
                                          applyAudioDeviceSetup(session_.audio, setup); // WS-195 (SessionEditor.cpp)
                                          markDirty();
                                      }
                                      if (error) // WS-051
                                          recordDiagnostics("command", NoticeLevel::Error,
                                                            std::string(toString(error->code)),
                                                            "audio.setDevice: " + error->message);
                                      publishChanges(cause);
                                      Result result;
                                      result.requestId = requestId;
                                      result.ok = !error.has_value();
                                      result.revision = revision_;
                                      result.error = error;
                                      reply(std::move(result));
                                  });
    }
    // --- fin WS-056 --------------------------------------------------------------------------------------------------

    void releaseResources()
    {
        releaseModules(); // WS-260 (e2): los módulos paran antes que el audio, el servidor y la sesión que usan
        // --- WS-056: el proxy de AudioCommands antes que el AudioHost, y éste antes que el catálogo que usa ---
        audioCommands_.reset();
        audioHost_.reset();
        // --- fin WS-056 ---
        scanner_.reset(); // antes que el catálogo y que `this` como listener
        catalog_.reset();
        control_.reset();
        autosave_.reset();
        audioCommands_.reset(); // WS-022: sin respuestas de sondas con el servidor ya cerrado
        server_.reset();
        watch_.reset();    // WS-198
        launcher_.reset(); // WS-198
        lock_.reset();
    }

    // --- módulos del motor (WS-260 e2, ADR-0015 I4) -------------------------------------------------------------

    /// El anfitrión de UN módulo, atado a su id: un módulo no puede escribir en `modules.<otro>` ni avisar con el
    /// prefijo de otro. Todo lo que toca el estado ocurre en main; `postToMain` se puede llamar desde otro hilo.
    class ModuleHostImpl final : public EngineModuleHost
    {
    public:
        ModuleHostImpl(EngineImpl& engine, std::string id) : engine_(engine), id_(std::move(id))
        {
            dataDirectory_ = backlinedsp::userDataDirectory(); // fijada al arrancar: se lee desde cualquier hilo
        }

        std::string_view moduleId() const noexcept override
        {
            return id_;
        }

        const SessionModel& session() const override
        {
            return engine_.session_;
        }

        bool publishState(JsonText text) override
        {
            if (stopped_)
                return false;
            if (text.empty())
            {
                engine_.moduleStates_.erase(id_);
                engine_.modulesPublished_ = true;
                return true;
            }
            if (text.size() > kMaxModuleStateBytes)
                return false;
            auto value = json::parse(text, nullptr, false);
            if (value.is_discarded())
                return false;
            engine_.moduleStates_[id_] = std::move(value);
            engine_.modulesPublished_ = true;
            return true;
        }

        bool notice(ModuleNotice notice) override
        {
            if (stopped_ || notice.message.empty() || notice.code.size() <= id_.size() + 1 ||
                notice.code.compare(0, id_.size(), id_) != 0 || notice.code[id_.size()] != '.')
                return false;
            Notice out;
            out.level = notice.level;
            out.code = std::move(notice.code);
            out.message = std::move(notice.message);
            // WS-334: sólo se difunde un objeto JSON válido; otra cosa se descarta y los clientes muestran `message`.
            if (const auto args = json::parse(notice.args, nullptr, false); args.is_object())
                out.args = std::move(notice.args);
            engine_.notify(out);
            return true;
        }

        bool showMode() const override
        {
            return engine_.showMode_;
        }

        fs::path userDataDirectory() const override
        {
            return dataDirectory_;
        }

        std::uint64_t engineClockMs() const override
        {
            return engine_.engineClockMs();
        }

        void postToMain(std::function<void()> task) override
        {
            if (!task)
                return;
            {
                const std::lock_guard lock(engine_.moduleTaskMutex_);
                if (stopped_)
                    return;
                engine_.moduleTasks_.push_back({this, std::move(task)});
            }
            if (engine_.options_.wakeMain)
                engine_.options_.wakeMain();
        }

        /// Tras stop() o si el módulo no arrancó: todo se rechaza o se descarta. @thread main
        void markStopped()
        {
            stopped_ = true;
        }

        bool stopped() const
        {
            return stopped_;
        }

    private:
        EngineImpl& engine_;
        std::string id_;
        fs::path dataDirectory_;
        std::atomic<bool> stopped_{false};
    };

    struct ModuleTask
    {
        ModuleHostImpl* host;
        std::function<void()> task;
    };

    /// WS-260 (e3): un módulo que atiende órdenes y su prefijo.
    struct ExtensionRoute
    {
        std::string prefix; ///< "<id>."
        std::string id;
        ProtocolExtension* extension; ///< prestado: vive lo que el registro
    };

    /// `data`/`details` vacíos o un objeto JSON. @thread any
    static bool isEmptyOrJsonObject(const JsonText& text)
    {
        if (text.empty())
            return true;
        const auto value = json::parse(text, nullptr, false);
        return !value.is_discarded() && value.is_object();
    }

    /// WS-260 (e4): el único código de error de módulo sin el prefijo del módulo (ADR-0015; su primer uso, WS-190 h).
    static constexpr std::string_view kLicenseRequiredCode = "license.required";

    /// ¿`code` es "<id>." seguido de algo? (el mismo criterio que los avisos de ModuleHostImpl::notice) @thread any
    static bool isOwnModuleCode(std::string_view code, std::string_view id) noexcept
    {
        return code.size() > id.size() + 1 && code.compare(0, id.size(), id) == 0 && code[id.size()] == '.';
    }

    /// Reparte una orden de módulo (T10: contesta en la misma vuelta de main). 1) módulo por prefijo; 2) SHOW lo decide
    /// el módulo; 3) handle() por callModule (una excepción da `internal`); 4) se validan `data` y `details`; 5) los
    /// errores van al registro del informe; 6) delta con la causa y después el `result`. No marca la sesión como
    /// modificada. @thread main @blocking no
    void dispatchExtension(const ClientInfo& client, const CommandEnvelope& envelope, const ExtensionCommand& command,
                           ReplyFn reply)
    {
        const std::string& name = command.name;
        std::optional<ErrorInfo> error;
        JsonText data;

        const auto route = std::find_if(extensionRoutes_.begin(), extensionRoutes_.end(), [&](const ExtensionRoute& r)
                                        { return name.compare(0, r.prefix.size(), r.prefix) == 0; });
        if (route == extensionRoutes_.end()) // defensa: el hilo de red ya filtra por prefijo
            error = ErrorInfo{ErrorCode::ProtocolUnknownType, "tipo de mensaje desconocido: " + name, {}, {}};
        else
        {
            const auto internalError = [&]
            {
                return ErrorInfo{
                    ErrorCode::Internal, "El módulo «" + route->id + "» falló al atender «" + name + "»", {}, {}};
            };
            bool allowed = true;
            bool threw = false;
            if (showMode_)
            {
                allowed = false;
                threw =
                    !callModule(route->id, "allowedInShow", [&] { allowed = route->extension->allowedInShow(name); });
            }
            if (threw)
                error = internalError();
            else if (!allowed)
                error = makeError(ErrorCode::ShowLocked, engine_texts::showLockedModule(name));
            else
            {
                ExtensionResult response;
                const bool handled = callModule(route->id, "handle",
                                                [&]
                                                {
                                                    response = route->extension->handle(
                                                        name, command.data,
                                                        ExtensionCaller{client.clientId, client.kind, client.localUi});
                                                });
                if (!handled || !isEmptyOrJsonObject(response.data) || !isEmptyOrJsonObject(response.errorDetails))
                {
                    if (handled)
                        recordDiagnostics("module", NoticeLevel::Warning, "module.badResult",
                                          "El módulo «" + route->id +
                                              "» devolvió un data o unos details que no son un objeto JSON en «" +
                                              name + "».");
                    error = internalError();
                }
                else if (!response.ok)
                {
                    ErrorInfo info{ErrorCode::Internal, response.message, response.errorDetails, {}};
                    bool foreign = false;
                    if (!response.errorCode.empty() && response.errorCode != toString(ErrorCode::Internal))
                    {
                        if (const auto core = parseErrorCode(response.errorCode))
                            info.code = *core;
                        // WS-260 (e4): sólo un código propio ("<id>.<algo>") o "license.required"; otro, `internal`
                        else if (isOwnModuleCode(response.errorCode, route->id) ||
                                 response.errorCode == kLicenseRequiredCode)
                            info.moduleCode = response.errorCode;
                        else
                            foreign = true;
                    }
                    if (foreign)
                    {
                        recordDiagnostics("module", NoticeLevel::Warning, "module.badResult",
                                          "El módulo «" + route->id + "» devolvió el código de error ajeno «" +
                                              response.errorCode + "» en «" + name + "».");
                        error = internalError();
                    }
                    else
                    {
                        if (info.message.empty())
                            info.message = "El módulo «" + route->id + "» no pudo atender «" + name + "»";
                        error = std::move(info);
                    }
                }
                else
                    data = std::move(response.data);
            }
        }

        if (error)
            recordDiagnostics("command", NoticeLevel::Error,
                              error->moduleCode.empty() ? std::string(toString(error->code)) : error->moduleCode,
                              name + ": " + error->message);
        publishChanges(DeltaCause{client.clientId, envelope.requestId, {}});
        modulesPublished_ = false; // lo que el módulo publicó ya salió en este delta

        Result result;
        result.requestId = envelope.requestId;
        result.ok = !error.has_value();
        result.revision = revision_;
        result.error = std::move(error);
        result.data = std::move(data);
        reply(std::move(result));
    }

    /// Todo lo que el motor llama de un módulo pasa por aquí: una excepción se captura (queda `module.failed` en el
    /// registro del informe) y un enganche de más de kModuleHookSlowMs se anota (`module.slow`). Nunca avisa a los
    /// clientes. Devuelve false si lanzó. @thread main
    template <typename Fn> bool callModule(std::string_view id, const char* hook, Fn&& fn)
    {
        const auto begin = std::chrono::steady_clock::now();
        bool ok = true;
        std::string what;
        try
        {
            fn();
        }
        catch (const std::exception& error)
        {
            ok = false;
            what = error.what();
        }
        catch (...)
        {
            ok = false;
            what = "excepción desconocida";
        }
        if (!ok)
            recordDiagnostics("module", NoticeLevel::Warning, "module.failed",
                              "El módulo «" + std::string(id) + "» lanzó una excepción en «" + hook + "».", what);
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        if (ms > kModuleHookSlowMs)
            recordDiagnostics("module", NoticeLevel::Info, "module.slow",
                              "El módulo «" + std::string(id) + "» tardó " + std::to_string(static_cast<int>(ms)) +
                                  " ms en «" + hook + "».",
                              hook);
        return ok;
    }

    /// `engine.moduleUnavailable`: al registro del informe y a cada cliente que conecte (noticesForNewClient).
    void reportModuleUnavailable(const std::string& id, const std::string& reason)
    {
        Notice notice;
        notice.level = NoticeLevel::Warning;
        notice.code = "engine.moduleUnavailable";
        const auto text = engine_texts::moduleUnavailable(id);
        notice.message = text.message;
        notice.args = text.args;
        notice.reason = reason;
        moduleNotices_.push_back(notice);
        notify(notice);
    }

    /// Pide los módulos a la fábrica, descarta los que no valen y arranca el resto en orden. Sin fábrica (la Free) no
    /// hace nada. @thread main @blocking sí (start() de cada módulo)
    void startModules()
    {
        moduleNotices_.clear();
        if (!options_.modules)
            return;
        std::vector<std::unique_ptr<EngineModule>> candidates;
        try
        {
            candidates = options_.modules();
        }
        catch (const std::exception& error)
        {
            recordDiagnostics("module", NoticeLevel::Warning, "module.failed",
                              "La fábrica de módulos lanzó una excepción.", error.what());
            return;
        }
        catch (...) // WS-260 (e3): T9, cualquier otro tipo de excepción recibe el mismo tratamiento
        {
            recordDiagnostics("module", NoticeLevel::Warning, "module.failed",
                              "La fábrica de módulos lanzó una excepción.", "excepción desconocida");
            return;
        }
        for (auto& candidate : candidates)
        {
            if (!candidate)
                continue;
            const std::string id(candidate->id());
            std::string reason;
            if (!isValidModuleId(id))
                reason = "id de módulo no válido";
            else if (isReservedModuleNamespace(std::string_view(id).substr(0, id.find('.'))))
                reason = "el id usa un espacio de nombres de core";
            else if (!modules_.add(std::move(candidate)))
                reason = "id repetido o prefijo de otro módulo";
            if (!reason.empty())
                reportModuleUnavailable(id, reason);
        }
        const auto failed = modules_.startAll(
            [this](std::string_view id) -> EngineModuleHost&
            {
                moduleHosts_.push_back(std::make_unique<ModuleHostImpl>(*this, std::string(id)));
                return *moduleHosts_.back();
            });
        for (const auto& id : failed)
        {
            for (const auto& host : moduleHosts_)
                if (host->moduleId() == id)
                    host->markStopped(); // un módulo que no arrancó ya no publica, avisa ni encola
            moduleStates_.erase(id);
            reportModuleUnavailable(id, modules_.failureReason(id));
        }
        modulesPublished_ = false; // lo publicado durante start() ya entra en el estado inicial
        // WS-260 (e3): sólo los que arrancaron y atienden órdenes tienen ruta (prefijo "<id>.")
        for (const auto& id : modules_.ids())
            if (auto* extension = dynamic_cast<ProtocolExtension*>(modules_.find(id)))
                extensionRoutes_.push_back({id + ".", id, extension});
        // WS-260 (e4): observadores y ajustes del recall de los que arrancaron, en orden de registro
        for (const auto& id : modules_.ids())
        {
            auto* module = modules_.find(id);
            if (auto* observer = dynamic_cast<EngineObserver*>(module))
                observers_.push_back({id, observer});
            if (auto* shaper = dynamic_cast<RecallShaper*>(module))
                shapers_.push_back({id, shaper});
        }
    }

    /// Para los módulos (una sola vez), deja sus anfitriones parados y vacía la cola de tareas. Idempotente.
    /// @thread main @blocking sí (stop() de cada módulo)
    void stopModules()
    {
        // WS-260 (e4): un módulo parado ya no observa ni ajusta nada; los cortes sin entregar se descartan
        observers_.clear();
        shapers_.clear();
        pendingCuts_.clear();
        for (const auto& id : modules_.stopAll())
            recordDiagnostics("module", NoticeLevel::Warning, "module.failed",
                              "El módulo «" + id + "» lanzó una excepción en «stop».");
        for (const auto& host : moduleHosts_)
            host->markStopped();
        const std::lock_guard lock(moduleTaskMutex_);
        moduleTasks_.clear();
    }

    /// Para los módulos y suelta registro y anfitriones: un start() posterior pide módulos nuevos a la fábrica.
    void releaseModules()
    {
        stopModules();
        modules_ = ModuleRegistry{};
        moduleHosts_.clear();
        moduleStates_ = json::object();
        moduleNotices_.clear();
        extensionRoutes_.clear(); // WS-260 (e3)
        modulesPublished_ = false;
    }

    /// Ejecuta en main lo que los módulos encolaron (lo que se encole mientras, en el pump() siguiente) y publica lo
    /// que hayan cambiado en su estado. @thread main
    void pumpModuleTasks()
    {
        std::vector<ModuleTask> tasks;
        {
            const std::lock_guard lock(moduleTaskMutex_);
            tasks.swap(moduleTasks_);
        }
        for (auto& entry : tasks)
            if (!entry.host->stopped())
                callModule(entry.host->moduleId(), "postToMain", entry.task);
        if (modulesPublished_)
        {
            modulesPublished_ = false;
            publishChanges(std::nullopt);
        }
    }

    // --- WS-260 (e4): observadores y ajuste del recall ------------------------------------------------------------

    /// Un módulo arrancado que observa el motor.
    struct ObserverRoute
    {
        std::string id;
        EngineObserver* observer; ///< prestado: vive lo que el registro
    };

    /// Un módulo arrancado que ajusta los recalls.
    struct ShaperRoute
    {
        std::string id;
        RecallShaper* shaper; ///< prestado: vive lo que el registro
    };

    /// Llama a `fn` con cada observador, en orden de registro y por callModule (una excepción no corta al resto). Sin
    /// observadores (la Free) no hace nada. @thread main @blocking no (lo que tarde cada módulo; > 5 ms se anota)
    /// WS-273: no es plantilla. Con `template <typename Fn>`, clang (Xcode 16.4) no emitía la instancia que pide la
    /// lambda genérica del `std::visit` de handleEngineCommand (`onShowMode`) y la Free no enlazaba en macOS.
    void notifyObservers(const char* hook, const std::function<void(EngineObserver&)>& fn)
    {
        for (const auto& route : observers_)
            callModule(route.id, hook, [&] { fn(*route.observer); });
    }

    /// Entrega a los observadores los cortes que encoló `cutAdded` y publica lo que hayan cambiado en su estado.
    /// @thread main
    void deliverCuts()
    {
        if (pendingCuts_.empty())
            return;
        std::vector<std::string> cuts;
        cuts.swap(pendingCuts_);
        for (const auto& text : cuts)
            notifyObservers("onCut", [&text](EngineObserver& observer) { observer.onCut(text); });
        if (modulesPublished_)
        {
            modulesPublished_ = false;
            publishChanges(std::nullopt);
        }
    }

    /// Dos float con los mismos bits (un ajuste no puede «cambiar» un valor, ni siquiera a otro equivalente).
    static bool sameBits(float a, float b) noexcept
    {
        return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
    }

    /// ¿`part` es `whole` con entradas quitadas (mismo orden; cada una igual a la suya según `same`)?
    template <typename T, typename Same>
    static bool isSubsequence(const std::vector<T>& part, const std::vector<T>& whole, Same same)
    {
        std::size_t next = 0;
        for (const auto& item : part)
        {
            while (next < whole.size() && !same(item, whole[next]))
                ++next;
            if (next == whole.size())
                return false;
            ++next;
        }
        return true;
    }

    /// T7: ¿`shaped` es `original` con canales, envíos, plugins o parámetros quitados y nada más? Mismo id y mismos
    /// campos propios (nombre, alcance, disparos, color, tecla y claves desconocidas); cada lista, una subsecuencia de
    /// la original con entradas idénticas; los parámetros de cada plugin, una subsecuencia con los mismos valores.
    /// Conservador: cualquier campo de Snapshot que no sea una de esas listas tiene que quedar igual. @thread any
    static bool isRecallSubset(const Snapshot& shaped, const Snapshot& original)
    {
        if (shaped.id != original.id || shaped.name != original.name || shaped.scope != original.scope ||
            shaped.trigger != original.trigger || shaped.color != original.color ||
            shaped.keyTrigger != original.keyTrigger || shaped.unknown != original.unknown ||
            shaped.unknownScope != original.unknownScope || shaped.triggerUnknown != original.triggerUnknown ||
            shaped.triggerMidiUnknown != original.triggerMidiUnknown ||
            shaped.triggerForeignMidi != original.triggerForeignMidi)
            return false;
        const auto sameChannel = [](const SnapshotChannel& a, const SnapshotChannel& b)
        {
            return a.channel == b.channel && sameBits(a.gainDb, b.gainDb) && a.mute == b.mute && a.unknown == b.unknown;
        };
        const auto sameSend = [](const SnapshotSend& a, const SnapshotSend& b)
        { return a.node == b.node && sameBits(a.gainDb, b.gainDb) && a.mute == b.mute && a.unknown == b.unknown; };
        const auto sameParam = [](const SnapshotParam& a, const SnapshotParam& b)
        { return a.id == b.id && sameBits(a.value, b.value); };
        const auto samePlugin = [&](const SnapshotPlugin& a, const SnapshotPlugin& b)
        {
            return a.plugin == b.plugin && a.bypass == b.bypass && a.unknown == b.unknown &&
                   isSubsequence(a.params, b.params, sameParam);
        };
        return isSubsequence(shaped.channels, original.channels, sameChannel) &&
               isSubsequence(shaped.sends, original.sends, sameSend) &&
               isSubsequence(shaped.plugins, original.plugins, samePlugin);
    }

    /// ¿Un subconjunto (isRecallSubset) al que no se le quitó nada?
    static bool removesNothing(const Snapshot& shaped, const Snapshot& original)
    {
        if (shaped.channels.size() != original.channels.size() || shaped.sends.size() != original.sends.size() ||
            shaped.plugins.size() != original.plugins.size())
            return false;
        for (std::size_t i = 0; i < shaped.plugins.size(); ++i)
            if (shaped.plugins[i].params.size() != original.plugins[i].params.size())
                return false;
        return true;
    }

    /// T7: la copia del snapshot `id` que dejan los RecallShaper, en orden de registro y cada uno sobre lo que dejó el
    /// anterior. nullopt = recall completo: el snapshot no existe (el recall fallará igual), nadie quitó nada, un
    /// ajuste lanzó (`module.failed`) o no es un subconjunto (`module.recallShapeRejected`). Nunca toca el original.
    /// @thread main @blocking no (lo que tarde cada módulo)
    std::optional<Snapshot> shapedRecall(SnapshotId id)
    {
        const auto found = std::find_if(session_.snapshots.begin(), session_.snapshots.end(),
                                        [&](const Snapshot& snapshot) { return snapshot.id == id; });
        if (found == session_.snapshots.end())
            return std::nullopt;
        const Snapshot& original = *found; // nadie edita la sesión mientras se ajusta (los módulos la ven const)
        Snapshot copy = original;
        for (const auto& route : shapers_)
        {
            if (!callModule(route.id, "shape", [&] { route.shaper->shape(session_, copy); }))
                return std::nullopt;
            if (!isRecallSubset(copy, original))
            {
                recordDiagnostics("module", NoticeLevel::Warning, "module.recallShapeRejected",
                                  "El módulo «" + route.id + "» añadió o cambió algo al ajustar el recall de «" +
                                      toString(id) + "»: se recalla completo.");
                return std::nullopt;
            }
        }
        if (removesNothing(copy, original))
            return std::nullopt;
        return copy;
    }

    /// T7 (R7): mientras vive, el snapshot de `list` con el id de `shaped` es la copia ajustada; al salir del ámbito
    /// (también con una excepción) vuelve el original. Busca por id al entrar y al salir: no guarda iteradores de la
    /// lista. Sin copia (nullopt) no hace nada. @thread main @owner presta `list` y `shaped` @blocking no
    class ShapedRecallSwap
    {
    public:
        ShapedRecallSwap(std::vector<Snapshot>& list, std::optional<Snapshot>& shaped) noexcept
            : list_(list), shaped_(shaped)
        {
            if (shaped_)
                if (Snapshot* slot = find(shaped_->id))
                {
                    std::swap(*slot, *shaped_); // `shaped_` guarda ahora el original
                    active_ = true;
                }
        }

        ~ShapedRecallSwap()
        {
            if (active_)
                if (Snapshot* slot = find(shaped_->id))
                    std::swap(*slot, *shaped_);
        }

        ShapedRecallSwap(const ShapedRecallSwap&) = delete;
        ShapedRecallSwap& operator=(const ShapedRecallSwap&) = delete;

    private:
        Snapshot* find(SnapshotId id) const noexcept
        {
            for (auto& snapshot : list_)
                if (snapshot.id == id)
                    return &snapshot;
            return nullptr;
        }

        std::vector<Snapshot>& list_;
        std::optional<Snapshot>& shaped_;
        bool active_ = false;
    };

    // --- supervisión de la interfaz (WS-198 a) ------------------------------------------------------------------

    /// `engine.json` y `engine.role`: sólo el motor de la aplicación (`--engine`) es "engine"; el resto es
    /// independiente.
    std::string roleText() const
    {
        return options_.role == EngineRole::Engine ? "engine" : "headless";
    }

    /// Un cliente que cuenta como «interfaz de escritorio»: kind desktop con el token de engine.json desde loopback. El
    /// remoto web y la CLI no cuentan.
    static bool isDesktopUi(const ClientInfo& client)
    {
        return client.localUi && client.kind == ClientKind::DesktopUi;
    }

    /// Modo efectivo: sólo un motor `--engine` relanza; los demás roles como mucho anotan la decisión (modo Log).
    UiRelaunchMode effectiveUiMode() const
    {
        if (options_.role == EngineRole::Engine)
            return options_.uiRelaunch;
        return options_.uiRelaunch == UiRelaunchMode::Log ? UiRelaunchMode::Log : UiRelaunchMode::Off;
    }

    /// Crea el vigilante y el lanzador (si las fábricas existen) y empieza a vigilar `--ui-pid`.
    void startUiSupervision()
    {
        supervisor_ = UiSupervisor(effectiveUiMode());
        watch_ = options_.processWatchFactory ? options_.processWatchFactory() : nullptr;
        launcher_ = options_.uiLauncherFactory ? options_.uiLauncherFactory() : nullptr;
        publishedUiVersion_ = supervisor_.version();
        nextUiPollMs_ = 0;
        if (options_.uiPid > 0 && watch_ && watch_->watch(options_.uiPid))
            supervisor_.watchProcess(options_.uiPid, static_cast<std::int64_t>(engineClockMs()));
    }

    /// Cada ~250 ms: lee las muertes del vigilante, decide si relanzar y publica `engine.uiLoss` si cambió. main.
    void pumpUiSupervision()
    {
        if (!watch_ || stopping_)
            return;
        const auto now = static_cast<std::int64_t>(engineClockMs());
        if (now < nextUiPollMs_)
            return;
        nextUiPollMs_ = now + kUiPollIntervalMs;

        const auto wall =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        for (const auto& exited : watch_->poll())
            supervisor_.onProcessExited(exited.pid, exited.exitCode, now, static_cast<std::int64_t>(wall));

        if (supervisor_.shouldRelaunch(now))
        {
            if (effectiveUiMode() == UiRelaunchMode::Log)
            {
                std::fputs("[motor] relanzar interfaz (modo log)\n", stderr);
                supervisor_.onRelaunched(0, now);
            }
            else if (launcher_) // modo On
            {
                const auto pid = launcher_->launch();
                supervisor_.onRelaunched(pid.value_or(0), now);
                if (pid && watch_->watch(*pid))
                    supervisor_.watchProcess(*pid, now);
            }
        }
        if (supervisor_.version() != publishedUiVersion_)
        {
            publishedUiVersion_ = supervisor_.version();
            publishChanges(std::nullopt);
        }
    }

    /// `engine.uiLoss` del estado: null si nunca se perdió la interfaz.
    json uiLossJson() const
    {
        const auto loss = supervisor_.lastLoss();
        if (!loss)
            return nullptr;
        return {{"id", loss->id},
                {"at", loss->atMs},
                {"wallTime", loss->wallTimeMs},
                {"cause", toString(loss->cause)},
                {"relaunches", loss->relaunches},
                {"gaveUp", loss->gaveUp}};
    }

    EngineOptions options_;
    SessionModel session_;
    fs::path sessionPath_;
    std::string unsavedName_; ///< WS-348: nombre pedido por `session.new` mientras la sesión no tiene ruta; vacío =
                              ///< «Sin título»
    std::unique_ptr<RecentSessions> recent_; ///< WS-249 (a): `<datos>/recent-sessions.json`
    std::vector<RecentView> recentView_;     ///< WS-249 (a): lo publicado en `session.recent`
    std::chrono::steady_clock::time_point lastRecentCheck_{};
    /// WS-249 (a, CA-a5): `dirty` por lo que se cambia sólo dentro de una carátula abierta (coste acotado: una pasada
    /// = el getState() de UN plugin con la carátula abierta; ver LiveDirtyWatch.h).
    engine_detail::LiveDirtyWatch liveDirty_;
    std::vector<PluginId> liveDirtyOpen_; ///< WS-254: carátulas abiertas en la última lectura (cada 200 ms)
    std::chrono::steady_clock::time_point lastOpenEditorsCheck_{};
    static constexpr std::chrono::milliseconds kLiveDirtyEditorsInterval{200}; ///< relectura de las carátulas abiertas
    bool dirty_ = false;
    bool readOnly_ = false;
    /// WS-233: el archivo cargado dio avisos de carga (Warning o más): al sobrescribirlo la primera vez se guarda antes
    /// una copia de su contenido original con nombre propio (`<nombre>.original-<fecha>.bak`) que ningún guardado pisa.
    bool preserveOriginal_ = false;
    std::optional<RecoveryCandidate>
        recovered_;                ///< WS-236: autoguardado recuperado al arrancar (se descarta al guardar)
    int readOnlySchema_ = 0;       ///< WS-236: esquema declarado por la sesión de sólo lectura recuperada
    bool keepAutosave_ = false;    ///< WS-236: no descartar el autoguardado final al parar (sólo lectura con cambios)
    std::string baseline_;         ///< WS-233: serialización de la sesión «sin cambios» (ver takeBaseline)
    bool loadChangesFile_ = false; ///< WS-233: reescribir la sesión cargada no la dejaría igual (se corrigió algo)
    std::uint64_t revision_ = 1;
    // WS-022; WS-056: con audio real, AudioCommands usa el AudioEngine del AudioHost (un solo driver por proceso).
    AudioCommands audioCommands_{[this]() -> std::unique_ptr<AudioEngine>
                                 {
                                     if (audioHost_)
                                         return audioHost_->borrowEngine();
                                     return options_.audioEngineFactory ? options_.audioEngineFactory()
                                                                        : createAudioEngine();
                                 },
                                 [this] { return revision_; },
                                 [this]() -> AudioCommands::WarmUp // WS-241: CoreMIDI y HAL fuera del hilo de órdenes
                                 {
                                     if (audioHost_)
                                         return {};
                                     if (options_.audioWarmUp)
                                         return options_.audioWarmUp;
                                     if (options_.audioEngineFactory || !audio_detail::systemAudioNeedsWarmUp())
                                         return {};
                                     return [] { audio_detail::warmUpSystemAudio(); };
                                 }};
    StatePublisher publisher_; // WS-107: último documento publicado (state.full) y deltas incrementales
    std::vector<ClientInfo> clients_;
    GestureMap gestures_;
    // WS-260 (e2): los anfitriones se declaran ANTES que el registro: se destruyen después que los módulos
    std::vector<std::unique_ptr<ModuleHostImpl>> moduleHosts_;
    ModuleRegistry modules_;
    json moduleStates_ = json::object();          ///< WS-260 (e2): `modules.<id>`; vacío = sin la clave
    bool modulesPublished_ = false;               ///< algún módulo cambió su estado desde el último publishChanges
    std::vector<Notice> moduleNotices_;           ///< `engine.moduleUnavailable`, para cada cliente que conecte
    std::vector<ExtensionRoute> extensionRoutes_; ///< WS-260 (e3): módulos que atienden órdenes
    std::vector<ObserverRoute> observers_;        ///< WS-260 (e4): vacío en la Free (sin coste)
    std::vector<ShaperRoute> shapers_;            ///< WS-260 (e4): vacío en la Free (sin coste)
    /// WS-260 (e4): cortes nuevos (JSON de audio.xrunLog) para EngineObserver::onCut; los llena `cutAdded` en main y
    /// los entrega pumpAudio(). Declarado antes que audioHost_, que lo usa hasta destruirse.
    std::vector<std::string> pendingCuts_;
    std::mutex moduleTaskMutex_;          ///< sólo protege moduleTasks_ (candado breve, nunca en el hilo de audio)
    std::vector<ModuleTask> moduleTasks_; ///< lo encolado con postToMain()
    std::string token_;
    std::string instanceId_;
    bool started_ = false;
    bool shutdownRequested_ = false;
    bool stopping_ = false; ///< WS-179 (c): dentro de stop()
    bool showMode_ = false; ///< modo SHOW (WS-025): no se guarda en la sesión
    // WS-050 (a): botón de pánico; estado de ejecución del motor (no se guarda, no entra en snapshots)
    bool panic_ = false;
    std::deque<DiagnosticsNotice> diagnosticsNotices_; ///< WS-051: últimos 50 avisos y errores
    std::vector<Notice>
        loadNotices_; ///< WS-195 (f): avisos de la última carga de sesión, para los clientes que lleguen después
    /// WS-230 (b): avisos de la migración de la carpeta de datos (`data.*`), los mismos para cada cliente que conecta
    std::vector<Notice> dataNotices_;
    fs::path importedFrom_;    ///< WS-230 (b): archivo antiguo (`.wstage`) de donde viene la sesión; vacío = ninguno
    std::uint64_t loadId_ = 0; ///< WS-195 (f): número de la última carga (crece con cada sesión cargada o nueva)
    std::optional<std::uint64_t> panicSinceMs_; ///< engineClockMs() al activarlo
    std::chrono::steady_clock::time_point clockStart_ = std::chrono::steady_clock::now();
    InputListenHolds listenHolds_;              ///< WS-219 (b2): retenciones de «Escuchar entrada» por cliente
    std::vector<ChannelId> appliedListen_;      ///< WS-219 (b2): canales ya puestos en escucha en el grafo
    PluginListenHolds pluginHolds_;             ///< WS-220 (a): retenciones de «Escuchar sin plugin» por cliente
    std::vector<PluginId> appliedPluginListen_; ///< WS-220 (a): plugins ya empujados al grafo como escuchados
    std::vector<ChannelId> soloed_;  ///< WS-025 (b): canales en solo; estado de ejecución, no se guarda en la sesión
    NetworkRuntime network_;         ///< WS-037
    std::optional<bool> pendingLan_; ///< WS-037: `network.set` recibido y aún no aplicado al socket
    ListenStatus lastListenStatus_;  ///< WS-252 (b): última disponibilidad de la escucha revisada

    std::unique_ptr<ControlService> control_;
    std::optional<SnapshotId> lastNotifiedSnapshot_;
    std::uint64_t lastDropped_ = 0;
    std::string lastControlError_;
    // WS-062: último mensaje MIDI y su ventana de coalescencia (main)
    std::optional<MidiMessage> pendingMidi_;
    Learn::Clock::time_point pendingMidiAt_{};
    std::optional<Learn::Clock::time_point> lastMidiPublishedAt_;
    std::optional<ControlRuntime::LastMessage> publishedLastMessage_;

    std::unique_ptr<PluginCatalog> catalog_;
    /// WS-159: muestreador de procesos del sistema (sin hilo hasta la primera petición). Se declara antes que el
    /// AudioHost, que lo consulta al registrar un corte, para que se destruya después.
    std::unique_ptr<procmon::ProcessSampler> processSampler_ = std::make_unique<procmon::ProcessSampler>(
        procmon::createSystemProcessSource(),
        procmon::ProcessSamplerOptions{.clockMs = [this] { return engineClockMs(); }});
    /// WS-179 (c): pánico urgente compartido con el grafo, el servidor (hilo de red) y la bandeja MIDI (hilo *midi*).
    std::shared_ptr<UrgentPanic> urgentPanic_ = std::make_shared<UrgentPanic>();
    /// WS-264 (b): fallos de cada etapa de pump() en la ventana de su aviso (stageFailed). @thread main
    struct StageFailures
    {
        std::uint64_t windowStartMs = 0;
        bool active = false;
        int recorded = 0;
        std::uint64_t suppressed = 0;
    };
    std::map<std::string, StageFailures, std::less<>> stageFailures_;
    std::unique_ptr<AudioHost> audioHost_; ///< WS-056: sólo con EngineOptions::audio = Device
    std::unique_ptr<PluginScanner> scanner_;
    ScannerRuntime scannerState_;
    bool scannerDirty_ = false;
    std::chrono::steady_clock::time_point lastScannerPublish_{};

    // --- WS-198 ---
    UiSupervisor supervisor_{UiRelaunchMode::Off};
    std::unique_ptr<ProcessWatch> watch_;
    std::unique_ptr<UiLauncher> launcher_;
    std::uint64_t publishedUiVersion_ = 0;
    std::int64_t nextUiPollMs_ = 0;
    // --- fin WS-198 ---
    std::unique_ptr<EngineInstanceLock> lock_;
    std::unique_ptr<AutosaveService> autosave_;
    std::unique_ptr<ProtocolServer> server_;
};
} // namespace

std::unique_ptr<Engine> createEngine(EngineOptions options)
{
    // WS-198 (b): con las fábricas vacías, el vigilante y el lanzador del sistema, sólo si hay algo que vigilar o
    // relanzar (`--headless` sin `--ui-pid` no crea nada; el lanzador, sólo `--engine` con modo On).
    applyUiSupervisionDefaults(options);
    return std::make_unique<EngineImpl>(std::move(options));
}
} // namespace backlinedsp
