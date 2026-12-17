#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/MappingLogic.h"

#include "backlinedsp/edition/EditionLimits.h"
#include "backlinedsp/graph/Rack.h" // WS-252 (c): kListenChannelId
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/ProtocolServer.h"
#include "backlinedsp/session/StripBridge.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h" // WS-196: newChannelPatch
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h" // WS-253 (b)
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h" // WS-252 (c)
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"
#include "protocol/EngineClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <tuple>

namespace backlinedsp::ui
{
namespace
{
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kPollInterval = 5ms;      // espera máxima de receive() en el hilo de red
constexpr auto kConnectTimeout = 1500ms; // acota también lo que tarda disconnect()
constexpr auto kPingEvery = std::chrono::milliseconds(kPingIntervalMs);
// El protocolo da el motor por colgado a los 3 latidos (1 s). Aquí sólo cambia el aviso de la UI y reconecta, así que
// se tolera el triple: un session.load largo en el hilo principal del motor no debe provocar reconexiones en cadena.
constexpr auto kHungAfter = std::chrono::milliseconds(kPingIntervalMs * kMissedPingsBeforeDrop * 3);
constexpr std::size_t kMaxQueuedOutcomes = 256;
constexpr float kMeterFallDbPerSecond = 20.0f;

// WS-334 (2b): textos propios de la interfaz que nacen en el hilo de red. Éste sólo deja un discriminante en
// `CommandOutcome::reason` (sin texto); `update()`, en el hilo de mensajes, lo traduce con el catálogo de la app.
constexpr std::string_view kReasonLostBeforeReply = "lostBeforeReply";
constexpr std::string_view kReasonLostBeforeSend = "lostBeforeSend";
constexpr std::string_view kReasonBlacklistNotListed = "blacklistNotListed";

/// WS-334 (2b): hilo de mensajes. Pone el texto de los resultados que el hilo de red dejó sin él (`message` vacío y un
/// discriminante en `reason`). Los demás no se tocan.
void fillInterfaceText(CommandOutcome& outcome)
{
    // Un aviso del motor (`notice`) lleva su propio `reason` (p. ej. «listenChanged») y nunca es uno de estos
    // discriminantes: no se toca (R3 de la revisión de la 2b).
    if (outcome.type == "notice" || !outcome.message.empty())
        return;
    if (outcome.reason == kReasonLostBeforeReply)
        outcome.message = i18n::tr("app.shell.link.lostBeforeReply");
    else if (outcome.reason == kReasonLostBeforeSend)
        outcome.message = i18n::tr("app.shell.link.lostBeforeSend");
    else if (outcome.reason == kReasonBlacklistNotListed)
        outcome.message = i18n::tr("app.library.blacklist.notListed");
}

/// WS-334 (2b): el texto de un error para mostrarlo (compuesto si hay `args`) o, si no hay ninguno, su código.
std::string errorDisplayText(const CommandOutcome& outcome)
{
    auto text = errorTextOf(outcome);
    return text.empty() ? outcome.errorCode : text;
}

/// WS-347: el código del error con su forma (`plugin.noEditor.createFailed`): `errorCode` + «.» + `args.form`. Sin
/// `args` o sin `form`, sólo `errorCode`. Es identidad del error, no texto: sirve para decidir sin mirar el idioma del
/// mensaje.
std::string errorFullCode(const CommandOutcome& outcome)
{
    if (outcome.errorCode.empty() || outcome.args.empty())
        return outcome.errorCode;
    const auto doc = nlohmann::json::parse(outcome.args, nullptr, false);
    if (doc.is_object())
        if (const auto form = doc.find("form");
            form != doc.end() && form->is_string() && !form->get<std::string>().empty())
            return outcome.errorCode + "." + form->get<std::string>();
    return outcome.errorCode;
}

std::int64_t ownPid(); // definido más abajo (pantalla del plugin); WS-198: también va en `hello.pid`

struct Target
{
    std::string host;
    std::uint16_t port = 0;
    std::string token;
};
using TargetProvider = std::function<std::optional<Target>()>;

/// Lo que el hilo de red entrega a la UI: el estado ya proyectado. Se sustituye entero (sólo importa el último).
struct Frame
{
    ProjectedState projected;
    RackState rack;
    std::vector<AudioDeviceInfo> devices;
    std::vector<AudioBackendDevices> backends; ///< WS-034 (b): la misma respuesta de audio.listDevices, por tipo
    float cpuPercent = 0.0f;
    std::string product;
    std::string engineVersion;              ///< WS-061: `welcome.engineVersion`
    std::vector<std::string> modulesActive; ///< WS-260 (e5): `welcome.modules` de la conexión
};

/// WS-225 (b): `incoming` conserva, por medidor, el mayor pico entre el suyo y el de `pending` (un cuadro que la
/// interfaz no llegó a consumir). Sólo cuentan lecturas con dato (un pico negativo es «sin dato»). El RMS no se toca.
void mergePendingPeaks(MetersFrame& incoming, const MetersFrame& pending)
{
    const auto keyOf = [](const MeterKey& key)
    {
        return (static_cast<std::uint64_t>(key.point) << 48) | (static_cast<std::uint64_t>(key.lane) << 32) | key.owner;
    };
    std::unordered_map<std::uint64_t, float> peaks;
    peaks.reserve(pending.readings.size());
    for (const auto& reading : pending.readings)
        if (hasMeterData(reading))
            peaks[keyOf(reading.key)] = reading.peak;
    for (auto& reading : incoming.readings)
    {
        if (!hasMeterData(reading))
            continue;
        if (const auto it = peaks.find(keyOf(reading.key)); it != peaks.end())
            reading.peak = std::max(reading.peak, it->second);
    }
}

/// Hilo de red -> hilo de UI. Todo bajo `mutex`; la UI sólo lo toca en update().
struct Mailbox
{
    std::mutex mutex;
    std::optional<Frame> frame;
    std::deque<CommandOutcome> outcomes;
    std::optional<MetersFrame> meters;
    std::optional<std::vector<PluginDescription>> catalog; ///< WS-039 (c): `plugins.catalog`, sólo si cambió
    std::optional<std::unordered_map<std::string, std::uint64_t>> catalogThumbs; ///< WS-093: revisiones del catálogo
    std::optional<std::vector<BlacklistEntry>> blacklist;   ///< WS-039 (c): `scanner.blacklist`, sólo si cambió
    std::optional<std::vector<MidiDeviceInfo>> midiDevices; ///< WS-061: respuesta de `control.devices`
    std::uint64_t pongClockMs = 0;                          ///< WS-050 (b): `pong.clockMs` más reciente (0 = ninguno)
    std::int64_t pongLocalMs = 0;                           ///< reloj local (steady, ms) en el que llegó
    std::uint64_t linkPongCount = 0;  ///< WS-123 (UI): `pong` recibidos desde que se creó la fuente
    bool linkPongBusy = false;        ///< WS-123 (UI): el último `pong` era `busy`
    std::int64_t linkPongLocalMs = 0; ///< WS-123 (UI): reloj local (steady, ms) del último `pong`
    ConnectionStatus connection = ConnectionStatus::Reconnecting;
    /// WS-260 (e5): `welcome.modules` de la conexión VIVA. Lo pone el hilo de red junto con `connected_` (mismo
    /// candado) y lo vacía al acabar la sesión; sendExtensionCommand lo lee aquí y no de lo que update() ya consumió,
    /// así que nunca usa la lista de la conexión anterior.
    std::vector<std::string> liveModules;
};

/// WS-260 (e5): una orden en la salida. `ticket` != 0 = la de sendExtensionCommand: su respuesta sale con ese ticket.
struct OutCommand
{
    Command command;
    std::uint64_t ticket = 0;
};

/// Hilo de UI -> hilo de red.
struct Outbox
{
    std::mutex mutex;
    std::deque<OutCommand> commands;
    /// WS-211 (c): la vista pide los medidores de etapa (sólo `channelIn` desde WS-214). Lo lee el hilo de red al
    /// suscribirse (también tras reconectar) para pedirlos o no en el `meters.subscribe` inicial.
    std::atomic<bool> stageMeters{false};
};

/// Los puntos que se piden: los cuatro clásicos y, mientras una vista los pinta, los de etapa (el motor sólo los mide
/// bajo demanda: ≈ 5 % de proceso).
MetersSubscribe metersSubscription(bool stage)
{
    MetersSubscribe subscribe{
        kMeterRateHz,
        {MeterPoint::PhysicalInput, MeterPoint::ChannelPost, MeterPoint::PluginOutput, MeterPoint::PhysicalOutput}};
    if (stage)
    {
        subscribe.points.push_back(MeterPoint::ChannelInput); // WS-214: la entrada tras su ganancia (WS-215: la única)
    }
    return subscribe;
}

enum class PendingKind : std::uint8_t
{
    User,
    ListDevices,
    Catalog,     ///< WS-039 (c)
    Blacklist,   ///< WS-039 (c)
    MidiDevices, ///< WS-061: `control.devices` (la lista no sale como aviso)
    Internal
};

/// WS-195 (f): los avisos de carga que la interfaz ya reenvió al aviso flotante, para no repetirlos cuando el motor se
/// los vuelve a mandar al reconectar. Vive en Impl (no en el Worker: `disconnect()` + `connect()` crea otro Worker) y
/// se olvida al cambiar de motor (otro `instanceId`: su numeración de cargas empieza de nuevo). Sólo lo toca el hilo de
/// red, y los Workers se suceden (stopWorker() espera al anterior).
struct LoadNoticeMemory
{
    std::string instance;
    std::set<std::tuple<std::uint64_t, std::string, std::string>> shown; ///< (loadId, código, texto)
};

/// El hilo de red: conecta, mantiene el documento de estado y reenvía. Posee el EngineClient (uno por conexión).
class Worker
{
public:
    Worker(Mailbox& mailbox, Outbox& outbox, TargetProvider provider, std::atomic<bool>& stop,
           std::atomic<bool>& connected, LoadNoticeMemory& loadNotices)
        : mail_(mailbox), out_(outbox), provider_(std::move(provider)), stop_(stop), connected_(connected),
          loadNotices_(loadNotices)
    {
    }

    void run()
    {
        int backoffMs = kReconnectBackoffMinMs;
        auto downSince = Clock::now();
        while (!stop_)
        {
            std::unique_ptr<EngineClient> client;
            if (const auto target = provider_())
            {
                EngineClient::Options options;
                options.host = target->host;
                options.port = target->port;
                options.token = target->token;
                options.kind = ClientKind::DesktopUi;
                options.name = "BacklineDSP UI"; // WS-230 (b)
                options.processId = ownPid();    // WS-198 (c1): el motor vigila este proceso para relanzar la interfaz
                client = std::make_unique<EngineClient>();
                if (!client->connect(options, kConnectTimeout))
                    client.reset();
            }
            if (!client)
            {
                const bool lost = Clock::now() - downSince > std::chrono::milliseconds(kEngineStartTimeoutMs);
                setConnection(lost ? ConnectionStatus::Lost : ConnectionStatus::Reconnecting);
                sleepInterruptible(std::chrono::milliseconds(backoffMs));
                backoffMs = std::min(backoffMs * 2, kReconnectBackoffMaxMs);
                continue;
            }
            backoffMs = kReconnectBackoffMinMs;
            session(*client);
            connected_ = false;
            {
                std::lock_guard lock(mail_.mutex);
                mail_.liveModules.clear(); // WS-260 (e5)
            }
            failPending();
            downSince = Clock::now();
            if (!stop_)
            {
                setConnection(ConnectionStatus::Reconnecting);
                sleepInterruptible(
                    std::chrono::milliseconds(backoffMs)); // sin esto, un motor que nos echa haría un bucle
            }
        }
    }

private:
    void sleepInterruptible(std::chrono::milliseconds total)
    {
        const auto end = Clock::now() + total;
        while (!stop_ && Clock::now() < end)
            std::this_thread::sleep_for(10ms);
    }

    void setConnection(ConnectionStatus status)
    {
        std::lock_guard lock(mail_.mutex);
        mail_.connection = status;
    }

    void session(EngineClient& client)
    {
        mirror_ = std::make_unique<StateMirror>();
        pending_.clear();
        awaitingFull_ = false;
        devices_.clear();
        backends_.clear();
        scanner_ = {};
        // WS-195 (f): otro motor (otro instanceId) reinicia la numeración de cargas: se olvida lo ya enseñado.
        if (const auto instance = client.welcome() ? client.welcome()->instanceId : std::string{};
            instance != loadNotices_.instance)
        {
            loadNotices_.instance = instance;
            loadNotices_.shown.clear();
        }
        product_ = client.welcome() ? client.welcome()->product : std::string{};
        engineVersion_ = client.welcome() ? client.welcome()->engineVersion : std::string{};
        modulesActive_ = client.welcome() ? client.welcome()->modules : std::vector<std::string>{}; // WS-260 (e5)
        fallbackLimits_ = client.welcome() ? client.welcome()->limits : kFreeEditionLimits;
        if (!client.lastStateFull() || !mirror_->applyFull(*client.lastStateFull()))
            return;

        issue(client, metersSubscription(out_.stageMeters.load()), PendingKind::Internal, "meters.subscribe");
        issue(client, AudioListDevices{}, PendingKind::ListDevices, "audio.listDevices");
        issue(client, ControlDevices{}, PendingKind::MidiDevices, "control.devices"); // WS-061
        refreshLibrary(client); // catálogo y lista negra: una vez al conectar y luego sólo cuando acaba un escaneo
        scanner_ = mirror_->scanner();
        {
            // El estado y la conexión se publican juntos: la UI nunca ve "conectado" sin estado.
            std::lock_guard lock(mail_.mutex);
            mail_.frame = makeFrame();
            mail_.connection = ConnectionStatus::Connected;
            mail_.liveModules = modulesActive_; // WS-260 (e5)
            // WS-240: dentro del candado. Fuera, la UI podía leer «Connected» del buzón antes de que esta marca
            // cambiara, y el primer comando se rechazaba como Invalid («sin motor») con el motor ya conectado.
            connected_ = true;
        }

        auto lastPing = Clock::now();
        auto lastPong = Clock::now();
        std::uint64_t pingSeq = 0;
        while (!stop_)
        {
            drainOutbox(client);
            if (Clock::now() - lastPing >= kPingEvery)
            {
                client.send(ClientMessage{Ping{++pingSeq}});
                lastPing = Clock::now();
            }
            if (auto message = client.receive(kPollInterval))
                handle(client, *message, lastPong);
            if (!client.isOpen())
                break;
            if (Clock::now() - lastPong > kHungAfter)
                break;
        }
        if (stop_ && client.isOpen())
            client.send(ClientMessage{Bye{"ui-closed"}});
        client.close();
    }

    void drainOutbox(EngineClient& client)
    {
        std::deque<OutCommand> batch;
        {
            std::lock_guard lock(out_.mutex);
            batch.swap(out_.commands);
        }
        for (auto& out : batch)
        {
            const auto& command = out.command;
            issue(client, command,
                  std::holds_alternative<ControlDevices>(command)
                      ? PendingKind::MidiDevices
                      : (std::holds_alternative<MetersSubscribe>(command) ? PendingKind::Internal
                                                                          : PendingKind::User), // WS-211 (c)
                  std::string(commandType(command)), out.ticket);
        }
    }

    void issue(EngineClient& client, const Command& command, PendingKind kind, std::string type,
               std::uint64_t ticket = 0)
    {
        const auto id = client.sendCommand(command);
        PendingInfo info{kind, std::move(type), editorTarget(command), catalogTarget(command), {}, 0, ticket};
        if (const auto* set = std::get_if<ChannelSet>(&command); set != nullptr && (set->in || set->out))
        {
            info.patchChannel = set->channelId; // WS-148: un rechazo tardío debe saber de qué canal y lado era
            info.patchSide = set->in ? 1 : 2;
        }
        pending_[id] = std::move(info);
    }

    void handle(EngineClient& client, const ServerMessage& message, Clock::time_point& lastPong)
    {
        if (const auto* pong = std::get_if<Pong>(&message))
        {
            lastPong = Clock::now();
            {
                std::lock_guard lock(mail_.mutex); // WS-123 (UI): el latido, para soltar y recuperar los dueños
                ++mail_.linkPongCount;
                mail_.linkPongBusy = pong->busy;
                mail_.linkPongLocalMs = steadyNowMs();
            }
            if (pong->clockMs != 0) // WS-050 (b): reloj del motor para "pánico activo desde hace N s"
            {
                std::lock_guard lock(mail_.mutex);
                mail_.pongClockMs = pong->clockMs;
                mail_.pongLocalMs = steadyNowMs();
            }
        }
        else if (const auto* full = std::get_if<StateFull>(&message))
        {
            if (mirror_->applyFull(*full))
            {
                awaitingFull_ = false;
                publish();
                onScannerChanged(client);
            }
        }
        else if (const auto* delta = std::get_if<Delta>(&message))
        {
            if (awaitingFull_)
                return;
            const auto applied = mirror_->applyDelta(*delta);
            if (applied.kind == DeltaApplied::Kind::Gap || applied.kind == DeltaApplied::Kind::Invalid)
            {
                awaitingFull_ = true;
                issue(client, StateGet{}, PendingKind::Internal, "state.get");
            }
            else if (applied.kind == DeltaApplied::Kind::Applied)
            {
                if (applied.relevant || applied.details || applied.scanner || applied.control || applied.modules)
                    publish();
                if (applied.scanner)
                    onScannerChanged(client);
            }
        }
        else if (const auto* result = std::get_if<Result>(&message))
            onResult(client, *result);
        else if (const auto* notice = std::get_if<Notice>(&message))
            onNotice(*notice);
        else if (const auto* meters = std::get_if<MetersFrame>(&message))
        {
            std::lock_guard lock(mail_.mutex);
            // WS-225 (b): si la interfaz aún no ha consumido el cuadro anterior, el pico más alto de cada medidor no se
            // pierde (la luz de pico de la vista general depende de ello); el nivel mostrado sigue siendo el último.
            auto merged = *meters;
            if (mail_.meters)
                mergePendingPeaks(merged, *mail_.meters);
            mail_.meters = std::move(merged);
        }
    }

    /// WS-048 (b): el motor avisa de que la latencia real de un plugin recién cargado difiere de la del catálogo. Es
    /// uno de los `notice` que la fuente reenvía (como un CommandOutcome de tipo "notice"); el resto se sigue
    /// ignorando. WS-215: también el de una sesión de la beta.17 o la beta.18 con ganancia de salida de la cadena, que
    /// ya no se aplica (`session.chainOutGainRetired`, uno por canal al cargarla).
    void onNotice(const Notice& notice)
    {
        // WS-223 (b): TODOS los avisos de carga de sesión (con `loadId`, de nivel Warning o Error; los Info no se
        // cuentan ni se listan) van a la interfaz: ella los agrupa en el resumen de la carga («Al abrir «X» se
        // corrigieron N cosas…») y en la lista de detalles. Fuera de las cargas, los avisos que `planEngineAlert`
        // enseña (WS-253 b: antes sólo `plugin.latencyDiffers`) salen como aviso propio.
        const bool load = notice.loadId != 0 && notice.level != NoticeLevel::Info;
        // WS-230 (d): los avisos de la migración de datos (`data.migrated`, `data.migrationPartial`,
        // `data.migrationPostponed`) también llegan a la interfaz: ella decide cuándo y cómo se enseñan.
        const bool dataMigration = notice.code.rfind("data.migrat", 0) == 0;
        // WS-252 (c): `solo.cleared` (se quitaron los solos al cambiar por dónde suenan) y `listen.unavailable` (la
        // escucha dejó de estar disponible) también: la interfaz los enseña con su acceso a Canales › Dispositivo.
        const bool listenNotice = listen::isListenNoticeCode(notice.code);
        // WS-253 (b), CA-b4: los fallos del motor que antes no se veían (dispositivo perdido, plugin que no carga,
        // canal rechazado…) también llegan: `planEngineAlert` decide qué se enseña y qué se deja fuera.
        if (!isForwardedEngineCode(notice.code) && !load && !dataMigration && !listenNotice)
            return;
        // WS-195 (f): un aviso de carga ya enseñado (mismo motor, misma carga, mismo código y mismo texto) no se vuelve
        // a reenviar: al reconectar, el motor se lo manda otra vez a la conexión nueva.
        if (notice.loadId != 0 && !loadNotices_.shown.insert({notice.loadId, notice.code, notice.message}).second)
            return;
        CommandOutcome outcome;
        outcome.type = "notice";
        outcome.result = CommandResult::NoChange;
        outcome.errorCode = notice.code;
        outcome.message = notice.message;
        outcome.loadId = notice.loadId;
        outcome.reason = notice.reason;
        outcome.args = notice.args; // WS-334 (1b): sólo se copia (el hilo de red no compone: ADR-0019 §2, WS-317)
        // WS-257 (b): el sujeto del aviso (plugin o canal). En un `notice` estos campos no sirven a nada más: el
        // seguimiento de editores exige el prefijo `editor.` y el del patch `patchSide != 0`.
        outcome.plugin = notice.nodeId;
        outcome.channel = notice.channelId;
        outcome.level =
            notice.level == NoticeLevel::Error ? "error" : (notice.level == NoticeLevel::Warning ? "warning" : "info");
        postOutcome(std::move(outcome));
    }

    /// Pide de nuevo el catálogo y la lista negra: acaba de terminar un escaneo (o se acaba de conectar).
    void refreshLibrary(EngineClient& client)
    {
        issue(client, PluginsCatalog{}, PendingKind::Catalog, "plugins.catalog");
        refreshBlacklist(client);
    }
    void refreshBlacklist(EngineClient& client)
    {
        issue(client, ScannerBlacklist{}, PendingKind::Blacklist, "scanner.blacklist");
    }

    /// El escáner cambió: si un escaneo terminó (o su resumen es otro), el catálogo y la lista negra también.
    void onScannerChanged(EngineClient& client)
    {
        const auto now = mirror_->scanner();
        if ((scanner_.running && !now.running) || now.lastSummary != scanner_.lastSummary)
            refreshLibrary(client);
        scanner_ = now;
    }

    void onResult(EngineClient& client, const Result& result)
    {
        const auto it = pending_.find(result.requestId);
        if (it == pending_.end())
            return;
        const auto info = it->second;
        pending_.erase(it);
        if (info.kind == PendingKind::ListDevices)
        {
            if (result.ok)
            {
                devices_ = parseAudioDevices(result.data);
                backends_ = parseAudioBackends(result.data);
                publish();
            }
            return;
        }
        if (info.kind == PendingKind::MidiDevices)
        {
            if (!result.ok)
                return; // se conserva la lista anterior
            std::lock_guard lock(mail_.mutex);
            mail_.midiDevices = parseMidiDevices(result.data);
            return;
        }
        if (info.kind == PendingKind::Catalog || info.kind == PendingKind::Blacklist)
        {
            if (!result.ok)
                return; // se conserva lo que había; el próximo fin de escaneo lo vuelve a pedir
            std::lock_guard lock(mail_.mutex);
            if (info.kind == PendingKind::Catalog)
            {
                mail_.catalog = parsePluginCatalog(result.data);
                mail_.catalogThumbs = parseCatalogThumbnailRevisions(result.data); // WS-093
            }
            else
                mail_.blacklist = parseBlacklist(result.data);
            return;
        }
        if (info.kind == PendingKind::Internal)
            return;
        CommandOutcome outcome;
        outcome.requestId = result.requestId;
        outcome.type = info.type;
        outcome.data = result.data;
        outcome.plugin = PluginId{info.editorPlugin};
        outcome.catalogKey = info.catalogKey; // WS-093
        outcome.channel = info.patchChannel;  // WS-148
        outcome.patchSide = info.patchSide;
        outcome.ticket = info.ticket; // WS-260 (e5)
        if (!result.ok)
        {
            outcome.result = result.error ? commandResultFor(result.error->code) : CommandResult::Invalid;
            if (result.error)
            {
                // WS-260 (e5): el código de un módulo (`license.required`) manda sobre el de core (siempre `internal`)
                outcome.errorCode = result.error->moduleCode.empty() ? std::string(toString(result.error->code))
                                                                     : result.error->moduleCode;
                outcome.message = result.error->message;
                // WS-334 (2b): `error.args` sólo se COPIA (el hilo de red no compone: ADR-0019 §2). El error de un
                // módulo conserva su texto: no hay clave `engine.error.<moduleCode>`.
                if (result.error->moduleCode.empty())
                    outcome.args = result.error->args;
            }
            if (info.type == "scanner.unblacklist") // WS-025 (b): `notFound.blacklist`; la lista se relee igual
                refreshBlacklist(client);
        }
        else if (info.type == "scanner.unblacklist")
        {
            // `removed: false` = el archivo no estaba en la lista negra (WS-039 c); la lista se relee en los dos casos.
            if (!parseRemovedFlag(result.data, true))
            {
                outcome.result = CommandResult::NotFound;
                // WS-334 (2b): hilo de red, sólo datos: el texto lo pone `update()` desde el catálogo de la app.
                outcome.errorCode = "notFound.blacklist";
                outcome.reason = kReasonBlacklistNotListed;
            }
            refreshBlacklist(client);
        }
        postOutcome(std::move(outcome));
    }

    void postOutcome(CommandOutcome outcome)
    {
        std::lock_guard lock(mail_.mutex);
        if (mail_.outcomes.size() >= kMaxQueuedOutcomes)
        {
            // WS-260 (e5): la respuesta de una orden de módulo (ticket) se promete una vez y no se descarta nunca; se
            // pierde la más antigua que no la lleve y, si no hay ninguna, la cola crece (no pasa de las órdenes en
            // vuelo).
            const auto victim = std::find_if(mail_.outcomes.begin(), mail_.outcomes.end(),
                                             [](const CommandOutcome& queued) { return queued.ticket == 0; });
            if (victim != mail_.outcomes.end())
                mail_.outcomes.erase(victim);
            else if (outcome.ticket == 0)
                return;
        }
        mail_.outcomes.push_back(std::move(outcome));
    }

    /// Los comandos sin respuesta cuando cae la conexión: la UI los verá fallar en lugar de esperar para siempre.
    void failPending()
    {
        for (auto& [id, info] : pending_)
            if (info.kind == PendingKind::User)
            {
                CommandOutcome outcome;
                outcome.requestId = id;
                outcome.type = info.type;
                outcome.result = CommandResult::Invalid;
                outcome.errorCode = "connection.lost";
                outcome.reason = kReasonLostBeforeReply; // WS-334 (2b): el texto lo pone `update()`
                outcome.ticket = info.ticket;            // WS-260 (e5)
                postOutcome(std::move(outcome));
            }
        pending_.clear();
        std::deque<OutCommand> unsent;
        {
            std::lock_guard lock(out_.mutex);
            unsent.swap(out_.commands);
        }
        // WS-260 (e5): una orden de módulo que no llegó a salir también recibe su `connection.lost` (su respuesta se
        // promete una vez). Fuera del candado de la salida: postOutcome toma el del buzón.
        for (auto& out : unsent)
            if (out.ticket != 0)
            {
                CommandOutcome outcome;
                outcome.type = std::string(commandType(out.command));
                outcome.result = CommandResult::Invalid;
                outcome.errorCode = "connection.lost";
                outcome.reason = kReasonLostBeforeSend; // WS-334 (2b): el texto lo pone `update()`
                outcome.ticket = out.ticket;
                postOutcome(std::move(outcome));
            }
    }

    /// WS-317: HILO DE RED. Sólo datos: nada de esto llama a la biblioteca de textos (`StateMirror::project`,
    /// `projectRackState` = `buildRackData`). El texto lo compone `update()` con `composeRackTexts`.
    Frame makeFrame() const
    {
        Frame frame;
        frame.projected = mirror_->project(fallbackLimits_);
        frame.rack = projectRackState(frame.projected, devices_);
        frame.devices = devices_;
        frame.backends = backends_;
        frame.cpuPercent = frame.projected.audio.cpuLoad * 100.0f;
        frame.product = product_;
        frame.engineVersion = engineVersion_;
        frame.modulesActive = modulesActive_; // WS-260 (e5)
        return frame;
    }

    void publish()
    {
        auto frame = makeFrame();
        std::lock_guard lock(mail_.mutex);
        mail_.frame = std::move(frame);
    }

    struct PendingInfo
    {
        PendingKind kind = PendingKind::User;
        std::string type;
        std::uint32_t editorPlugin = 0; ///< WS-032 (b): plugin de un editor.*; 0 = otro comando
        std::string catalogKey;         ///< WS-093: `plugin.thumbnail {ref}`; vacío = otro comando
        ChannelId patchChannel;         ///< WS-148: canal de un `channel.set {in|out}`
        int patchSide = 0;              ///< WS-148: 1 = in, 2 = out, 0 = otro comando
        std::uint64_t ticket = 0;       ///< WS-260 (e5): orden de sendExtensionCommand; 0 = otra
    };

    static std::string catalogTarget(const Command& command)
    {
        if (const auto* thumbnail = std::get_if<PluginThumbnail>(&command); thumbnail != nullptr && thumbnail->ref)
            return catalogThumbnailKey(*thumbnail->ref);
        return {};
    }

    static std::uint32_t editorTarget(const Command& command)
    {
        if (const auto* open = std::get_if<EditorOpen>(&command))
            return open->nodeId.value;
        if (const auto* show = std::get_if<EditorShow>(&command))
            return show->nodeId.value;
        if (const auto* hide = std::get_if<EditorHide>(&command))
            return hide->nodeId.value;
        if (const auto* close = std::get_if<EditorClose>(&command))
            return close->nodeId.value;
        if (const auto* thumbnail = std::get_if<PluginThumbnail>(&command); thumbnail != nullptr && thumbnail->nodeId)
            return thumbnail->nodeId->value; // WS-073: la respuesta de plugin.thumbnail sabe de qué plugin es
        return 0;
    }

    Mailbox& mail_;
    Outbox& out_;
    TargetProvider provider_;
    std::atomic<bool>& stop_;
    std::atomic<bool>& connected_;
    std::unique_ptr<StateMirror> mirror_;
    ScannerState scanner_; ///< el último estado del escáner visto, para saber cuándo acaba un escaneo
    std::unordered_map<std::uint64_t, PendingInfo> pending_;
    std::vector<AudioDeviceInfo> devices_;
    std::vector<AudioBackendDevices> backends_;
    EditionLimits fallbackLimits_ = kFreeEditionLimits;
    std::string product_;
    LoadNoticeMemory& loadNotices_; ///< WS-195 (f)
    std::string engineVersion_;
    std::vector<std::string> modulesActive_; ///< WS-260 (e5): `welcome.modules` de la conexión en curso
    bool awaitingFull_ = false;
};

// ---- Búsquedas en el modelo proyectado (sólo lectura) ---------------------------------------------------------------

const PluginModel* findPluginConst(const SessionModel& session, PluginId id)
{
    const auto it =
        std::find_if(session.plugins.begin(), session.plugins.end(), [id](const PluginModel& p) { return p.id == id; });
    return it == session.plugins.end() ? nullptr : &*it;
}

const ChannelModel* channelOfPlugin(const SessionModel& session, PluginId id)
{
    for (const auto& c : session.channels)
        if (std::find(c.chain.begin(), c.chain.end(), id) != c.chain.end())
            return &c;
    return nullptr;
}

const Snapshot* findSnapshotConst(const SessionModel& session, SnapshotId id)
{
    const auto it = std::find_if(session.snapshots.begin(), session.snapshots.end(),
                                 [id](const Snapshot& s) { return s.id == id; });
    return it == session.snapshots.end() ? nullptr : &*it;
}

bool endpointExists(const SessionModel& session, const ChannelModel& ch, const Endpoint& e)
{
    switch (e.kind)
    {
    case EndpointKind::In:
    case EndpointKind::Pre:
    case EndpointKind::Trim:
        return true;
    case EndpointKind::OtherIn:
        return e.number != ch.id.value && findChannel(session, ChannelId{e.number}) != nullptr;
    case EndpointKind::Plugin:
        return std::find(ch.chain.begin(), ch.chain.end(), PluginId{e.number}) != ch.chain.end();
    case EndpointKind::Node:
        return std::any_of(ch.nodes.begin(), ch.nodes.end(),
                           [&](const HostNodeModel& n) { return nodeNumber(n.id) == e.number; });
    }
    return false;
}

bool isSource(const Endpoint& e) noexcept
{
    return e.kind != EndpointKind::Pre && e.kind != EndpointKind::Trim;
}

bool isSink(const Endpoint& e) noexcept
{
    return e.kind == EndpointKind::Pre || e.kind == EndpointKind::Plugin || e.kind == EndpointKind::Node;
}

bool samePlugin(const PluginModel& a, const PluginModel& b)
{
    return a.label == b.label && a.bypass == b.bypass && a.missing == b.missing && a.ref.format == b.ref.format &&
           a.ref.uid == b.ref.uid && a.ref.name == b.ref.name;
}

int latencyOf(const std::unordered_map<std::uint32_t, int>& map, std::uint32_t id)
{
    const auto it = map.find(id);
    return it == map.end() ? 0 : it->second;
}

/// WS-220 (b): ¿algún cliente mantiene «Escuchar sin plugin» en este plugin (según el documento)?
bool listensNow(const ProjectedState& p, PluginId id)
{
    const auto it = p.pluginStatus.find(id.value);
    return it != p.pluginStatus.end() && it->second.listenBypassKnown && it->second.listenBypass;
}

/// ¿Cambió lo que dibuja la vista Cadena de este canal (su modelo, sus plugins o sus latencias)?
bool chainChanged(const ProjectedState& before, const ProjectedState& after, const ChannelModel& next)
{
    const auto* previous = findChannel(before.session, next.id);
    if (previous == nullptr || !(*previous == next))
        return true;
    if (latencyOf(before.channelLatencySamples, next.id.value) != latencyOf(after.channelLatencySamples, next.id.value))
        return true;
    // WS-060 (a): el informe de latencia por nodo (generación nueva = grafo recompilado) y el PDC del canal.
    if (latencyOf(before.channelCompensationSamples, next.id.value) !=
            latencyOf(after.channelCompensationSamples, next.id.value) ||
        before.latency.known != after.latency.known || before.latency.generation != after.latency.generation ||
        before.latency.nodes != after.latency.nodes || before.latency.delays != after.latency.delays)
        return true;
    for (const auto pid : next.chain)
    {
        const auto* a = findPluginConst(before.session, pid);
        const auto* b = findPluginConst(after.session, pid);
        if (a == nullptr || b == nullptr || !samePlugin(*a, *b) ||
            latencyOf(before.pluginLatencySamples, pid.value) != latencyOf(after.pluginLatencySamples, pid.value))
            return true;
        if (listensNow(before, pid) !=
            listensNow(after, pid)) // WS-220 (b): el nodo se pinta en BYP mientras se escucha
            return true;
    }
    return false;
}

bool samePluginDescription(const PluginDescription& a, const PluginDescription& b)
{
    return a.ref.format == b.ref.format && a.ref.uid == b.ref.uid && a.ref.name == b.ref.name &&
           a.ref.vendor == b.ref.vendor && a.ref.version == b.ref.version && a.ref.path == b.ref.path &&
           a.category == b.category && a.numInputs == b.numInputs && a.numOutputs == b.numOutputs &&
           a.hasEditor == b.hasEditor && a.isInstrument == b.isInstrument && a.acceptsMidi == b.acceptsMidi &&
           a.sidechainChannels == b.sidechainChannels && a.latencySamples48k == b.latencySamples48k &&
           a.latencyVariesWithBuffer == b.latencyVariesWithBuffer; // WS-048 (b)
}

bool sameCatalog(const std::vector<PluginDescription>& a, const std::vector<PluginDescription>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), samePluginDescription);
}

bool sameDevices(const std::vector<MidiDeviceInfo>& a, const std::vector<MidiDeviceInfo>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const MidiDeviceInfo& x, const MidiDeviceInfo& y)
                      { return x.id == y.id && x.name == y.name; });
}

void addUnique(std::vector<ChannelId>& list, ChannelId id)
{
    if (id.isValid() && std::find(list.begin(), list.end(), id) == list.end())
        list.push_back(id);
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------

struct ProtocolRackSource::Impl
{
    // Compartido con el hilo de red.
    Mailbox mailbox;
    Outbox outbox;
    LoadNoticeMemory loadNotices; // WS-195 (f): avisos de carga ya reenviados (sobrevive a disconnect() + connect())
    std::atomic<bool> stop{false};
    std::atomic<bool> connected{false};
    std::thread thread;

    // Sólo hilo de UI.
    RackState state;
    ProjectedState projected;
    std::vector<AudioDeviceInfo> devices;
    std::vector<AudioBackendDevices> backends;
    std::string product;
    std::string engineVersion; ///< WS-061
    EngineModules modules;     ///< WS-260 (e5): `welcome.modules` y `modules.<id>`
    /// WS-260 (e5): respuestas pendientes de sendExtensionCommand, por ticket. Sólo hilo de UI; al destruir la fuente
    /// se descartan sin llamarse.
    std::map<std::uint64_t, std::function<void(const ExtensionReply&)>> extensionReplies;
    std::uint64_t nextTicket = 1;
    std::vector<MidiDeviceInfo> midiDevices; ///< WS-061: última `control.devices`
    /// WS-061: "Aprender" sobre un snapshot que ya tenía Program Change. Cuando llega el binding nuevo se quitan los
    /// viejos y el trigger; si el learn termina sin binding, no se toca nada.
    struct ReplaceOnLearn
    {
        SnapshotId snapshot;
        std::vector<std::uint32_t> oldBindings;
        bool hadTrigger = false;
        bool seenArmed = false;
        bool panic = false; ///< WS-050 (b): es el "Aprender" del pánico (`snapshot` no se usa)
        /// WS-114 (d): "Aprender" genérico del modo Mapping. `known` = ids de binding que ya existían al empezar; el
        /// binding nuevo es cualquiera que no esté ahí, y entonces se quita `oldBindings` (el re-aprendido).
        bool generic = false;
        std::vector<std::uint32_t> known;
    };
    std::optional<ReplaceOnLearn> replaceOnLearn;
    bool everHadState = false;
    float cpu = 0.0f;
    std::optional<FrozenLevels> frozen; ///< WS-302: sólo capturas de test
    ConnectionStatus connection = ConnectionStatus::Reconnecting;
    std::function<void(const RackChange&)> listener;
    std::function<void(const CommandOutcome&)> outcomeListener;
    std::function<void(const PatchRejection&)> patchRejectedListener; ///< WS-148
    std::map<std::pair<std::uint32_t, int>, int> patchInFlight;       ///< WS-148: órdenes de patch sin respuesta
    std::function<void(const LinkEvent&)> linkObserver; ///< WS-123 (UI): órdenes y latido, para soltar y recuperar
    std::uint64_t seenPongCount = 0;                    ///< WS-123 (UI): `linkPongCount` ya entregado al observador
    bool localEngine = false; ///< WS-123 (UI): conexión local (sólo ella aplica `ownerWindow`)
    std::unordered_map<std::uint32_t, std::shared_ptr<const ThumbnailPayload>> thumbnails; // WS-073
    std::unordered_map<std::uint32_t, int> thumbnailWidth; // WS-073: maxWidth de la última petición por plugin
    // WS-093: miniaturas de catálogo por tipo de plugin (catalogThumbnailKey).
    std::unordered_map<std::string, std::uint64_t> catalogThumbRevisions;
    std::unordered_map<std::string, std::shared_ptr<const ThumbnailPayload>> catalogThumbPayloads;
    std::unordered_map<std::string, int> catalogThumbWidth;
    std::unordered_map<std::uint32_t, ChannelMeters> meters;
    std::vector<float> physicalInPeak, physicalInRms;   ///< lineales, índice 0 = canal físico 1
    std::vector<float> physicalOutPeak, physicalOutRms; ///< WS-075: lineales, índice 0 = salida física 1
    std::vector<MeterLevels> outputMeters;              ///< WS-075: en dB con caída
    std::unordered_map<std::uint32_t, std::pair<float, float>>
        channelPost; ///< ChannelId::value -> (pico, rms) lineales
    std::unordered_map<std::uint32_t, std::pair<float, float>>
        pluginPost; ///< WS-080: PluginId::value -> (pico, rms) lineales del último cuadro
    // WS-211 (c): medidores de etapa. Un canal que falta en el cuadro es «sin dato» (no se dibuja, nunca 0).
    std::unordered_map<std::uint32_t, std::pair<float, float>> stageIn; ///< `channelsIn`: ChannelId -> (pico, rms)
    bool stageWanted = false;                                           ///< la vista los pide ahora (main)
    int stageSubscriptions = 0;
    int stageReleases = 0;
    std::unordered_map<std::uint32_t, MeterLevels> pluginMeters; ///< WS-080: en dB con caída
    // WS-252 (c): nivel del bus de escucha (lecturas de `ChannelPost` con el id reservado del bus; no es un canal).
    std::pair<float, float> listenPost{0.0f, 0.0f}; ///< (pico, rms) lineales del último cuadro
    bool listenInFrame = false;                     ///< el último cuadro traía `meters.listen`
    std::optional<MeterLevels> listenLevels;        ///< en dB con caída; nullopt = no se publica
    double lastSeconds = 0.0;
    // WS-039 (c): biblioteca de plugins (IPluginLibrarySource). El escáner sale del documento de estado; el catálogo y
    // la lista negra llegan por sus comandos y se cachean hasta que acaba un escaneo.
    std::vector<PluginDescription> catalog;
    std::vector<BlacklistEntry> blacklist;
    bool catalogKnown = false;
    bool blacklistKnown = false;
    std::vector<std::string> extraScanPaths; ///< WS-087: carpetas del usuario para cada scanner.start
    bool scanStartPending = false;           ///< scanner.start enviado y sin respuesta: no se envía otro
    std::function<void()> libraryListener;
    DiagnosticsState diagnosticsState;      ///< WS-051 (b): último `diagnostics.save` / `diagnostics.report`
    CutsLog cutsLogState;                   ///< WS-153: historial de cortes acumulado (`audio.xrunLog`)
    ProcessesSnapshot processesState;       ///< WS-159: última respuesta de `system.processes`
    ChainTransferResult chainTransferState; ///< WS-083: último `chain.exportRfx` / `chain.importRfx`
    std::deque<std::pair<ChannelId, std::string>> transferQueue; ///< WS-083: canal y ruta de cada transferencia enviada
    /// WS-032 (b): último rechazo del motor a un `editor.*`, por plugin; se borra con la siguiente orden que sale bien.
    /// WS-334 (2b): `identity` = errorCode + message + args (la identidad, nunca el texto mostrado); `text` = lo que se
    /// ve.
    struct EditorError
    {
        std::string identity;
        std::string text;
        std::string code; ///< WS-347: `errorCode` + «.» + `args.form` (vacío si no se sabe)
    };
    std::unordered_map<std::uint32_t, EditorError> editorErrors;
    /// WS-092: HWND de la ventana del editor por plugin (`result.window` de `editor.open`/`editor.show`, sólo UI
    /// local).
    std::unordered_map<std::uint32_t, std::int64_t> editorHandles;

    // WS-219 (b3): «Escuchar entrada». La renovación la manda el temporizador de la pantalla de plugin (hilo de
    // mensajes, nunca el de red): repetir `setInputListen(canal, true)` es renovar.
    ChannelId listenHeld;       ///< el canal cuya retención mantiene esta fuente (main)
    bool listenRefused = false; ///< el motor la rechazó (`channel.inputNotAudible`)
    int listenRenewals = 0;
    // WS-220 (b): «Escuchar sin plugin» (`plugin.listenBypass`), mismo esquema por plugin
    PluginId pluginListenHeld; ///< el plugin cuya retención mantiene esta fuente (main)
    int pluginListenRenewals = 0;
    std::uint64_t epoch = 0; ///< WS-220 (b): conexión nueva (`connect`) o recuperada tras una caída
    bool pluginListenUnknown =
        false; ///< el motor contestó que no conoce la orden: la pantalla vuelve a `plugin.bypass`

    Impl()
    {
        state.connection = ConnectionStatus::Reconnecting;
    }

    void start(TargetProvider provider)
    {
        stopWorker();
        stop = false;
        connected = false;
        pluginListenUnknown = false; // WS-220 (b): otra conexión, puede ser otro motor
        ++epoch;
        pluginListenHeld = PluginId{};
        thread = std::thread([this, provider = std::move(provider)]() mutable
                             { Worker(mailbox, outbox, std::move(provider), stop, connected, loadNotices).run(); });
    }

    void stopWorker()
    {
        if (!thread.joinable())
            return;
        stop = true;
        thread.join();
        connected = false;
    }

    ~Impl()
    {
        stopWorker();
    }

    bool locked(RackCommand command) const noexcept
    {
        return !ShowModePolicy{state.showMode}.isAllowed(command);
    }

    CommandResult submit(std::vector<Command> commands)
    {
        std::vector<OutCommand> out;
        out.reserve(commands.size());
        for (auto& c : commands)
            out.push_back(OutCommand{std::move(c), 0});
        return enqueue(std::move(out));
    }
    CommandResult submit(Command command)
    {
        std::vector<OutCommand> one;
        one.push_back(OutCommand{std::move(command), 0});
        return enqueue(std::move(one));
    }
    /// WS-260 (e5): una orden de módulo con su ticket.
    CommandResult submitTicketed(Command command, std::uint64_t ticket)
    {
        std::vector<OutCommand> one;
        one.push_back(OutCommand{std::move(command), ticket});
        return enqueue(std::move(one));
    }
    CommandResult enqueue(std::vector<OutCommand> commands)
    {
        if (!connected)
            return CommandResult::Invalid; // sin motor no hay nada que aplicar; la barra de estado ya lo avisa
        if (linkObserver)                  // WS-123 (UI): ANTES de encolar, para que soltar los dueños preceda al envío
            for (const auto& c : commands)
            {
                LinkEvent event;
                event.kind = LinkEvent::Kind::CommandSending;
                event.type = std::string(commandType(c.command));
                event.atMs = steadyNowMs();
                linkObserver(event);
            }
        std::unique_lock lock(outbox.mutex);
        // WS-260 (e5): `connected` se vuelve a mirar bajo el candado de la salida. El hilo de red pone `connected_ =
        // false` ANTES de vaciar la salida en failPending() (mismo candado): una orden entra antes de ese vaciado (y
        // recibe `connection.lost`) o encuentra `connected` ya en false y se rechaza; no queda hueco en medio.
        if (!connected)
        {
            // WS-260 (e5, ronda 3): `CommandSending` ya salió (tiene que preceder al envío, y el observador no se llama
            // con el candado de la salida tomado): se cierra cada par con su `CommandFinished` para que quien retiene
            // algo mientras la orden vuela (EditorOwnership) no espere a su plazo. Se avisa con el candado ya soltado.
            lock.unlock();
            if (linkObserver)
                for (const auto& c : commands)
                {
                    LinkEvent event;
                    event.kind = LinkEvent::Kind::CommandFinished;
                    event.type = std::string(commandType(c.command));
                    event.atMs = steadyNowMs();
                    linkObserver(event);
                }
            return CommandResult::Invalid;
        }
        for (auto& c : commands)
            outbox.commands.push_back(std::move(c));
        return CommandResult::Ok;
    }

    /// WS-260 (e5): entrega la respuesta de una orden de módulo (una vez; el callback sale del mapa antes de llamarse,
    /// así que puede mandar otra orden). Una respuesta sin callback (la orden se mandó sin él) se descarta.
    void finishExtension(const CommandOutcome& outcome)
    {
        const auto it = extensionReplies.find(outcome.ticket);
        if (it == extensionReplies.end())
            return;
        auto callback = std::move(it->second);
        extensionReplies.erase(it);
        if (!callback)
            return;
        ExtensionReply reply;
        reply.ok = outcome.result == CommandResult::Ok;
        reply.errorCode = outcome.errorCode;
        reply.message = outcome.message;
        reply.data = outcome.data;
        callback(reply);
    }

    const SessionModel& session() const noexcept
    {
        return projected.session;
    }

    // ---- update() ---------------------------------------------------------------------------------------------------

    RackChange diff(const RackState& prev, const RackState& next, const ProjectedState& before,
                    const ProjectedState& after, bool first, const EngineModules& incoming) const
    {
        RackChange change;
        change.top = first || prev.showName != next.showName || prev.sampleRate != next.sampleRate ||
                     prev.bufferSize != next.bufferSize || prev.showMode != next.showMode ||
                     prev.activeSnapshotIndex != next.activeSnapshotIndex || prev.connection != next.connection ||
                     prev.limits != next.limits;
        change.snapshots =
            first || prev.snapshots != next.snapshots || prev.activeSnapshotIndex != next.activeSnapshotIndex;
        change.io = first || prev.io != next.io;
        change.control = first || prev.control != next.control; // WS-061
        change.listen = first || prev.listen != next.listen;    // WS-252 (b)
        change.modules = incoming != modules;                   // WS-260 (e5): conexión nueva o `modules.<id>`
        change.session = first || prev.sessionPath != next.sessionPath || prev.showName != next.showName ||
                         prev.sessionReadOnly != next.sessionReadOnly || prev.recentSessions != next.recentSessions ||
                         prev.sessionRecovered != next.sessionRecovered ||
                         prev.sessionRecoveredAtMs != next.sessionRecoveredAtMs; // WS-249 (a)
        change.top =
            change.top || prev.panic.on != next.panic.on || prev.panic.sinceMs != next.panic.sinceMs; // WS-050 (b)
        change.usage = first || prev.usage.channels.used != next.usage.channels.used ||
                       prev.usage.pluginInstances.used != next.usage.pluginInstances.used ||
                       prev.latencyMs != next.latencyMs || prev.latencyBudgetMs != next.latencyBudgetMs;
        const bool sameShape = prev.channels.size() == next.channels.size();
        for (std::size_t i = 0; i < next.channels.size(); ++i)
            if (first || !sameShape || !(prev.channels[i] == next.channels[i]))
                change.channels.push_back(next.channels[i].id);
        change.chains = change.channels;
        for (const auto& channel : after.session.channels)
            if (first || chainChanged(before, after, channel))
            {
                addUnique(change.chains, channel.id);
                // Un envío a un bus o a una key dibuja un nodo externo en el canal de destino.
                for (const auto& send : channel.sends)
                {
                    addUnique(change.chains, send.toBus);
                    if (const auto* owner = channelOfPlugin(after.session, send.toSidechain))
                        addUnique(change.chains, owner->id);
                }
            }
        if (!first)
        {
            // WS-032: parámetros o editor de un plugin (la pantalla del plugin los pide con pluginDetail()).
            for (const auto& [id, detail] : after.details)
            {
                const auto old = before.details.find(id);
                if (old == before.details.end() || !(old->second == detail))
                    change.plugins.push_back(PluginId{id});
            }
            for (const auto& entry : before.details)
                if (after.details.find(entry.first) == after.details.end())
                    change.plugins.push_back(PluginId{entry.first});
        }
        return change;
    }

    bool any(const RackChange& c) const noexcept
    {
        return c.top || c.snapshots || c.usage || c.io || c.control || c.diagnostics || c.xrunLog || c.processes ||
               c.chainTransfer || c.session || c.modules || !c.channels.empty() || !c.chains.empty() ||
               !c.plugins.empty() || !c.thumbnails.empty();
    }

    /// WS-073: guarda la imagen de `plugin.thumbnail` (o que no hay) y avisa a la vista con RackChange::thumbnails.
    /// Convierte la respuesta de `plugin.thumbnail` en carga útil; nullptr = fallo de red o plugin desaparecido (se
    /// conserva lo que hubiera).
    static std::shared_ptr<ThumbnailPayload> payloadFrom(const CommandOutcome& outcome, int maxWidth)
    {
        auto payload = std::make_shared<ThumbnailPayload>();
        payload->maxWidth = maxWidth;
        if (outcome.result == CommandResult::Ok)
        {
            try
            {
                const auto doc = nlohmann::json::parse(outcome.data);
                payload->revision = doc.value("thumbnailRevision", std::uint64_t{0});
                payload->width = doc.value("width", 0);
                payload->height = doc.value("height", 0);
                payload->live = doc.value("source", std::string{}) == "live";
                payload->mime = doc.value("mime", std::string{});
                if (auto bytes = decodeBase64(doc.value("data", std::string{})); bytes && !bytes->empty())
                    payload->bytes = std::move(*bytes);
                else
                    payload->none = true;
            }
            catch (const nlohmann::json::exception&)
            {
                payload->none = true;
            }
        }
        else if (outcome.errorCode == "plugin.noThumbnail")
            payload->none = true;
        else
            return nullptr;
        return payload;
    }

    /// WS-093: la respuesta de `plugin.thumbnail {ref}` entra en la caché por tipo y avisa a la biblioteca.
    void takeCatalogThumbnail(const CommandOutcome& outcome)
    {
        auto payload = payloadFrom(outcome, catalogThumbWidth[outcome.catalogKey]);
        if (!payload)
            return;
        catalogThumbPayloads[outcome.catalogKey] = std::move(payload);
        if (libraryListener)
            libraryListener();
    }

    void takeThumbnail(const CommandOutcome& outcome)
    {
        if (outcome.plugin.value == 0)
            return;
        auto payload = payloadFrom(outcome, thumbnailWidth[outcome.plugin.value]);
        if (!payload)
            return;
        thumbnails[outcome.plugin.value] = std::move(payload);
        if (listener)
        {
            RackChange change;
            change.thumbnails.push_back(outcome.plugin);
            listener(change);
        }
    }

    /// WS-051 (b): guarda el resultado del informe y avisa a la vista (RackChange::diagnostics).
    void takeDiagnostics(const CommandOutcome& outcome)
    {
        DiagnosticsState next;
        next.seq = diagnosticsState.seq + 1;
        next.kind = outcome.type == "diagnostics.save" ? DiagnosticsState::Kind::Save : DiagnosticsState::Kind::Report;
        next.ok = outcome.result == CommandResult::Ok;
        if (next.ok)
        {
            next.ok = next.kind == DiagnosticsState::Kind::Save ? parseDiagnosticsSaved(outcome.data, next)
                                                                : parseDiagnosticsReport(outcome.data, next);
            if (!next.ok)
                next.error = i18n::tr("app.shell.engine.reportUnreadable");
        }
        else
        {
            next.error = errorDisplayText(outcome);
        }
        diagnosticsState = std::move(next);
        RackChange change;
        change.diagnostics = true;
        if (listener)
            listener(change);
    }

    /// WS-153: suma la respuesta de `audio.xrunLog` al historial y avisa a la vista (RackChange::xrunLog). Un fallo
    /// (motor anterior, desconexión) deja lo ya cargado y marca el error: la vista reintenta sola.
    void takeXrunLog(const CommandOutcome& outcome)
    {
        CutsLogReply reply;
        if (outcome.result == CommandResult::Ok && parseCutsLogReply(outcome.data, reply))
            cuts::mergeLog(cutsLogState, reply);
        else
            cuts::failLog(cutsLogState, errorDisplayText(outcome));
        RackChange change;
        change.xrunLog = true;
        if (listener)
            listener(change);
    }

    /// WS-159: guarda la respuesta de `system.processes` y avisa a la vista (RackChange::processes). Un fallo (motor
    /// anterior, desconexión) conserva la última lista buena y marca el error: la vista reintenta sola.
    void takeProcesses(const CommandOutcome& outcome)
    {
        ProcessesSnapshot next = processesState;
        const bool parsed = outcome.result == CommandResult::Ok && parseProcessesReply(outcome.data, next);
        if (parsed)
        {
            next.ok = true;
            next.error.clear();
        }
        else
        {
            next = processesState;
            next.ok = false;
            next.error = errorDisplayText(outcome);
        }
        next.seq = processesState.seq + 1;
        processesState = std::move(next);
        RackChange change;
        change.processes = true;
        if (listener)
            listener(change);
    }

    /// WS-083: guarda el resultado de `chain.exportRfx` / `chain.importRfx` y avisa a la vista.
    void takeChainTransfer(const CommandOutcome& outcome)
    {
        ChainTransferResult next;
        next.seq = chainTransferState.seq + 1;
        next.kind =
            outcome.type == "chain.exportRfx" ? ChainTransferResult::Kind::Export : ChainTransferResult::Kind::Import;
        if (!transferQueue.empty())
        {
            next.channel = transferQueue.front().first;
            next.path = transferQueue.front().second;
            transferQueue.pop_front();
        }
        next.ok = outcome.result == CommandResult::Ok;
        if (next.ok)
        {
            next.ok = parseChainTransfer(outcome.data, next);
            if (!next.ok)
                next.error = i18n::tr("app.shell.engine.resultUnreadable");
        }
        else
        {
            next.errorCode = outcome.errorCode;
            next.error = errorDisplayText(outcome);
        }
        chainTransferState = std::move(next);
        RackChange change;
        change.chainTransfer = true;
        if (listener)
            listener(change);
    }

    void refreshMeters(double dt)
    {
        const bool live = state.connection == ConnectionStatus::Connected;
        for (const auto& channel : state.channels)
        {
            auto& m = meters[channel.id.value];
            if (!live)
            {
                m = {};
                continue;
            }
            float inPeak = 0.0f, inRms = 0.0f;
            for (const int physical : channel.in)
                if (physical >= 1 && static_cast<std::size_t>(physical) <= physicalInPeak.size())
                {
                    inPeak = std::max(inPeak, physicalInPeak[static_cast<std::size_t>(physical) - 1]);
                    inRms = std::max(inRms, physicalInRms[static_cast<std::size_t>(physical) - 1]);
                }
            const auto post = channelPost.find(channel.id.value);
            const float outPeak = post == channelPost.end() ? 0.0f : post->second.first;
            const float outRms = post == channelPost.end() ? 0.0f : post->second.second;
            const float fall = kMeterFallDbPerSecond * static_cast<float>(dt);
            // WS-211 (c): con el punto `channelIn` en el cuadro, la entrada se mide tras la ganancia de entrada (y un
            // bus tiene medidor de entrada); sin él, las entradas físicas como siempre.
            const auto stagedIn = stageWanted ? stageIn.find(channel.id.value) : stageIn.end();
            m.inAfterGain = stagedIn != stageIn.end();
            if (m.inAfterGain)
            {
                inPeak = stagedIn->second.first;
                inRms = stagedIn->second.second;
            }
            m.in.peakDb = std::max(linearToMeterDb(inPeak), m.in.peakDb - fall);
            m.in.rmsDb = linearToMeterDb(inRms);
            m.out.peakDb = std::max(linearToMeterDb(outPeak), m.out.peakDb - fall);
            m.out.rmsDb = linearToMeterDb(outRms);
        }
        // WS-075: niveles de las salidas físicas, con la misma caída que los canales.
        if (!live)
            outputMeters.clear();
        else
        {
            const float fall = kMeterFallDbPerSecond * static_cast<float>(dt);
            outputMeters.resize(physicalOutPeak.size());
            for (std::size_t i = 0; i < outputMeters.size(); ++i)
            {
                outputMeters[i].peakDb = std::max(linearToMeterDb(physicalOutPeak[i]), outputMeters[i].peakDb - fall);
                outputMeters[i].rmsDb = linearToMeterDb(physicalOutRms[i]);
            }
            std::fill(physicalOutPeak.begin(), physicalOutPeak.end(), 0.0f);
        }
        // WS-080: niveles por plugin. Un plugin que ya no aparece en el cuadro cae y se olvida al llegar al suelo.
        if (!live)
            pluginMeters.clear();
        else
        {
            const float fall = kMeterFallDbPerSecond * static_cast<float>(dt);
            for (const auto& [id, reading] : pluginPost)
            {
                auto& level = pluginMeters[id];
                level.peakDb = std::max(linearToMeterDb(reading.first), level.peakDb - fall);
                level.rmsDb = linearToMeterDb(reading.second);
            }
            for (auto it = pluginMeters.begin(); it != pluginMeters.end();)
            {
                if (pluginPost.count(it->first) == 0)
                {
                    it->second.peakDb -= fall;
                    it->second.rmsDb = kMinDb;
                    if (it->second.peakDb <= kMinDb)
                    {
                        it = pluginMeters.erase(it);
                        continue;
                    }
                }
                ++it;
            }
            for (auto& entry : pluginPost)
                entry.second.first = 0.0f;
        }
        // WS-252 (c): el bus de escucha, con la misma caída. Sin cuadro con `listen` (escucha sin designar) no hay
        // medidor.
        if (!live || !listenInFrame)
            listenLevels.reset();
        else
        {
            const float fall = kMeterFallDbPerSecond * static_cast<float>(dt);
            auto& level = listenLevels.emplace(listenLevels.value_or(MeterLevels{}));
            level.peakDb = std::max(linearToMeterDb(listenPost.first), level.peakDb - fall);
            level.rmsDb = linearToMeterDb(listenPost.second);
            listenPost.first = 0.0f;
        }
        // Los picos ya contados no se repiten: el motor manda el máximo desde su lectura anterior.
        std::fill(physicalInPeak.begin(), physicalInPeak.end(), 0.0f);
        for (auto& entry : channelPost)
            entry.second.first = 0.0f;
        for (auto& entry : stageIn) // WS-211 (c)
            entry.second.first = 0.0f;
    }

    void takeMeters(const MetersFrame& frame)
    {
        physicalInPeak.assign(physicalInPeak.size(), 0.0f);
        physicalInRms.assign(physicalInRms.size(), 0.0f);
        physicalOutPeak.assign(physicalOutPeak.size(), 0.0f);
        physicalOutRms.assign(physicalOutRms.size(), 0.0f);
        channelPost.clear();
        pluginPost.clear();
        stageIn.clear(); // WS-211 (c): el cuadro manda sólo los canales con dato; el resto es «sin dato»
        listenInFrame = false;
        listenPost.second = 0.0f;
        for (const auto& reading : frame.readings)
        {
            if (reading.key.point == MeterPoint::ChannelPost && reading.key.owner == kListenChannelId.value)
            {
                // WS-252 (c): el bus de escucha no es un canal; sus líneas (L y R) dan un solo medidor, el máximo.
                listenInFrame = true;
                listenPost.first = std::max(listenPost.first, reading.peak);
                listenPost.second = std::max(listenPost.second, reading.rms);
                continue;
            }
            if (reading.key.point == MeterPoint::RetiredChainOutput) // WS-215: el motor ya no lo manda
                continue;
            if (reading.key.point == MeterPoint::ChannelInput)
            {
                if (hasMeterData(reading)) // un valor negativo es «sin dato», nunca un nivel
                {
                    auto& entry = stageIn[reading.key.owner];
                    entry.first = std::max(entry.first, reading.peak);
                    entry.second = std::max(entry.second, reading.rms);
                }
                continue;
            }
            if (reading.key.point == MeterPoint::PhysicalInput && reading.key.owner >= 1)
            {
                const auto index = static_cast<std::size_t>(reading.key.owner) - 1;
                if (physicalInPeak.size() <= index)
                {
                    physicalInPeak.resize(index + 1, 0.0f);
                    physicalInRms.resize(index + 1, 0.0f);
                }
                physicalInPeak[index] = std::max(physicalInPeak[index], reading.peak);
                physicalInRms[index] = std::max(physicalInRms[index], reading.rms);
            }
            else if (reading.key.point == MeterPoint::PhysicalOutput && reading.key.owner >= 1)
            {
                const auto index = static_cast<std::size_t>(reading.key.owner) - 1;
                if (physicalOutPeak.size() <= index)
                {
                    physicalOutPeak.resize(index + 1, 0.0f);
                    physicalOutRms.resize(index + 1, 0.0f);
                }
                physicalOutPeak[index] = std::max(physicalOutPeak[index], reading.peak);
                physicalOutRms[index] = std::max(physicalOutRms[index], reading.rms);
            }
            else if (reading.key.point == MeterPoint::PluginOutput)
            {
                auto& entry = pluginPost[reading.key.owner]; // varias líneas de audio: el máximo
                entry.first = std::max(entry.first, reading.peak);
                entry.second = std::max(entry.second, reading.rms);
            }
            else if (reading.key.point == MeterPoint::ChannelPost)
            {
                auto& entry = channelPost[reading.key.owner];
                entry.first = std::max(entry.first, reading.peak);
                entry.second = std::max(entry.second, reading.rms);
            }
        }
    }

    /// WS-061: cuando el learn de un snapshot con Program Change termina y trae un binding nuevo, quita los viejos.
    void finishReplaceOnLearn()
    {
        if (!replaceOnLearn)
            return;
        auto& r = *replaceOnLearn;
        const auto& control = state.control;
        if (control.learnArmed)
        {
            r.seenArmed = true;
            return;
        }
        if (!r.seenArmed)
            return; // el delta que arma el learn aún no llegó
        std::vector<std::uint32_t> now;
        if (r.generic)
        {
            for (const auto& b : control.bindings)
                if (std::find(r.known.begin(), r.known.end(), b.id) == r.known.end())
                    now.push_back(b.id);
        }
        else
        {
            now = r.panic ? panicBindingIds(control) : snapshotBindingIds(control, r.snapshot);
        }
        if (r.generic)
        {
            // Un binding nuevo (no estaba al empezar): el re-aprendido se quita; si no llegó nada, no se toca.
            if (!now.empty())
            {
                std::vector<Command> commands;
                for (const auto id : r.oldBindings)
                    if (std::any_of(control.bindings.begin(), control.bindings.end(),
                                    [&](const Binding& b) { return b.id == id; }))
                        commands.push_back(ControlBindingRemove{id});
                if (!commands.empty())
                    submit(std::move(commands));
            }
            replaceOnLearn.reset();
            return;
        }
        const bool fresh =
            std::any_of(now.begin(), now.end(), [&](std::uint32_t id)
                        { return std::find(r.oldBindings.begin(), r.oldBindings.end(), id) == r.oldBindings.end(); });
        if (fresh)
        {
            std::vector<Command> commands;
            for (const auto id : r.oldBindings)
                if (std::find(now.begin(), now.end(), id) != now.end())
                    commands.push_back(ControlBindingRemove{id});
            if (r.hadTrigger && !r.panic)
                if (const auto* sn = findSnapshotConst(session(), r.snapshot); sn != nullptr && sn->trigger)
                    commands.push_back(SnapshotSetTrigger{r.snapshot, std::nullopt});
            if (!commands.empty())
                submit(std::move(commands));
        }
        replaceOnLearn.reset();
    }

    /// WS-092: guarda el HWND que devuelve `editor.open`/`editor.show` (`window`) y lo olvida con `editor.close`.
    /// true si cambió lo que se recuerda.
    bool trackEditorHandle(const CommandOutcome& outcome, bool failed)
    {
        const auto key = outcome.plugin.value;
        if (outcome.type == "editor.close")
            return !failed && editorHandles.erase(key) > 0;
        if (failed || (outcome.type != "editor.open" && outcome.type != "editor.show") || outcome.data.empty())
            return false;
        const auto doc = nlohmann::json::parse(outcome.data, nullptr, false);
        if (!doc.is_object())
            return false;
        const auto w = doc.find("window");
        if (w == doc.end() || !w->is_number_integer())
            return false;
        const auto value = w->get<std::int64_t>();
        const auto existing = editorHandles.find(key);
        if (existing != editorHandles.end() && existing->second == value)
            return false;
        editorHandles[key] = value;
        return true;
    }

    /// WS-032 (b): recuerda el rechazo de un `editor.*` (o lo olvida si salió bien) y avisa a la pantalla del plugin.
    void trackEditorOutcome(const CommandOutcome& outcome)
    {
        const bool failed = outcome.result != CommandResult::Ok && outcome.result != CommandResult::NoChange;
        const auto it = editorErrors.find(outcome.plugin.value);
        const bool had = it != editorErrors.end();
        bool changed = trackEditorHandle(outcome, failed);
        if (failed)
        {
            // La deduplicación compara la identidad del error, no el texto mostrado (ADR-0019 §2).
            std::string identity = outcome.errorCode;
            identity += '\x1f';
            identity += outcome.message;
            identity += '\x1f';
            identity += outcome.args;
            if (!(had && it->second.identity == identity))
            {
                editorErrors[outcome.plugin.value] = {std::move(identity), errorDisplayText(outcome),
                                                      errorFullCode(outcome)};
                changed = true;
            }
        }
        else if (had)
        {
            editorErrors.erase(it);
            changed = true;
        }
        if (!changed)
            return;
        if (listener)
        {
            RackChange change;
            change.plugins.push_back(outcome.plugin);
            listener(change);
        }
    }

    void update(double seconds)
    {
        const double dt = std::clamp(seconds - lastSeconds, 0.0, 0.25);
        lastSeconds = seconds;

        std::optional<Frame> frame;
        std::deque<CommandOutcome> outcomes;
        std::optional<MetersFrame> metersFrame;
        std::optional<std::vector<PluginDescription>> newCatalog;
        std::optional<std::unordered_map<std::string, std::uint64_t>> newCatalogThumbs; // WS-093
        std::optional<std::vector<BlacklistEntry>> newBlacklist;
        std::optional<std::vector<MidiDeviceInfo>> newMidiDevices;
        ConnectionStatus link;
        std::uint64_t pongClock = 0;
        std::int64_t pongLocal = 0;
        std::uint64_t linkPongs = 0;
        bool linkPongBusy = false;
        std::int64_t linkPongLocal = 0;
        {
            std::lock_guard lock(mailbox.mutex);
            pongClock = mailbox.pongClockMs;
            pongLocal = mailbox.pongLocalMs;
            linkPongs = mailbox.linkPongCount;
            linkPongBusy = mailbox.linkPongBusy;
            linkPongLocal = mailbox.linkPongLocalMs;
            frame.swap(mailbox.frame);
            outcomes.swap(mailbox.outcomes);
            metersFrame.swap(mailbox.meters);
            newCatalog.swap(mailbox.catalog);
            newCatalogThumbs.swap(mailbox.catalogThumbs);
            newBlacklist.swap(mailbox.blacklist);
            newMidiDevices.swap(mailbox.midiDevices);
            link = mailbox.connection;
        }

        bool libraryChanged = false;
        if (newCatalog)
        {
            libraryChanged = libraryChanged || !sameCatalog(*newCatalog, catalog) || !catalogKnown;
            catalogKnown = true;
            catalog = std::move(*newCatalog);
            if (newCatalogThumbs) // WS-093
            {
                libraryChanged = libraryChanged || *newCatalogThumbs != catalogThumbRevisions;
                catalogThumbRevisions = std::move(*newCatalogThumbs);
            }
        }
        if (newBlacklist)
        {
            libraryChanged = libraryChanged || *newBlacklist != blacklist || !blacklistKnown;
            blacklist = std::move(*newBlacklist);
            blacklistKnown = true;
        }

        RackChange change;
        if (link == ConnectionStatus::Connected && state.connection != ConnectionStatus::Connected)
        {
            // WS-220 (b): conexión nueva (puede ser otro motor): vuelve a probarse `plugin.listenBypass` y la retención
            // de la conexión anterior ya no existe
            pluginListenUnknown = false;
            pluginListenHeld = PluginId{};
            ++epoch;
        }
        if (frame)
        {
            libraryChanged = libraryChanged || frame->projected.scanner != projected.scanner;
            frame->rack.connection = link;
            // WS-317: el hilo de red entrega datos; el texto traducido se compone aquí, en el hilo de la interfaz y
            // con el idioma vigente, ANTES de comparar (`diff` ve los mismos textos que ve la vista).
            composeRackTexts(frame->rack, frame->projected.session);
            EngineModules incoming{std::move(frame->modulesActive), frame->projected.modules};
            change = diff(state, frame->rack, projected, frame->projected, !everHadState, incoming);
            modules = std::move(incoming);
            state = std::move(frame->rack);
            projected = std::move(frame->projected);
            devices = std::move(frame->devices);
            backends = std::move(frame->backends);
            product = std::move(frame->product);
            engineVersion = std::move(frame->engineVersion);
            cpu = frame->cpuPercent;
            everHadState = true;
        }
        else if (link != state.connection)
        {
            state.connection = link;
            change.top = true;
        }
        // WS-260 (e5): sin conexión no hay módulos (engineModules() vacío) y los que miran lo saben.
        if ((link != ConnectionStatus::Connected || !connected) && (!modules.active.empty() || !modules.state.empty()))
        {
            modules = {};
            change.modules = true;
        }
        if (newMidiDevices && !sameDevices(*newMidiDevices, midiDevices))
        {
            midiDevices = std::move(*newMidiDevices);
            change.control = true;
        }
        // WS-050 (b): el reloj del último pong acompaña siempre al estado del pánico; no genera cambios por sí solo.
        state.panic.clockMs = pongClock;
        state.panic.clockLocalMs = pongLocal;
        if (frame)
            finishReplaceOnLearn();
        connection = link;
        if (metersFrame)
            takeMeters(*metersFrame);
        if (everHadState)
            refreshMeters(dt);

        if (any(change) && listener)
            listener(change);
        if (linkObserver && linkPongs != seenPongCount) // WS-123 (UI): un único aviso con el último pong
        {
            seenPongCount = linkPongs;
            LinkEvent event;
            event.kind = LinkEvent::Kind::Pong;
            event.busy = linkPongBusy;
            event.atMs = linkPongLocal;
            linkObserver(event);
        }
        for (auto& outcome : outcomes)
        {
            fillInterfaceText(outcome); // WS-334 (2b): textos de la interfaz que el hilo de red dejó sin componer
            if (outcome.type == "channel.listenInput" && outcome.errorCode == "channel.inputNotAudible")
                listenRefused = true; // WS-219 (b3): sin entrada que escuchar: se deja de renovar
            if (outcome.type == "plugin.listenBypass" && outcome.errorCode == "protocol.unknownType")
                pluginListenUnknown = true; // WS-220 (b): un motor anterior: la pantalla vuelve a `plugin.bypass`
            if (linkObserver && outcome.type != "plugin.thumbnail")
            {
                LinkEvent event; // WS-123 (UI): respuesta o error de una orden
                event.kind = LinkEvent::Kind::CommandFinished;
                event.type = outcome.type;
                event.atMs = steadyNowMs();
                linkObserver(event);
            }
            if (outcome.ticket != 0) // WS-260 (e5): la respuesta de una orden de módulo no sale por el camino genérico
            {
                finishExtension(outcome);
                continue;
            }
            if (outcome.type == "plugin.thumbnail") // WS-073: interno, no llega a la barra de estado
            {
                if (!outcome.catalogKey.empty()) // WS-093: pedida por `ref` desde la biblioteca
                    takeCatalogThumbnail(outcome);
                else
                    takeThumbnail(outcome);
                continue;
            }
            if (outcome.type == "diagnostics.save" || outcome.type == "diagnostics.report")
                takeDiagnostics(outcome);
            if (outcome.type == "audio.xrunLog") // WS-153: interno, no llega a la barra de estado
            {
                takeXrunLog(outcome);
                continue;
            }
            if (outcome.type == "system.processes") // WS-159: interno, no llega a la barra de estado
            {
                takeProcesses(outcome);
                continue;
            }
            if (outcome.type == "chain.exportRfx" || outcome.type == "chain.importRfx")
                takeChainTransfer(outcome); // WS-083
            if (outcome.type == "scanner.start")
                scanStartPending = false;
            if (outcome.type == "control.learn.start" && outcome.result != CommandResult::Ok)
                replaceOnLearn.reset(); // WS-061: el learn no llegó a armarse
            if (outcome.plugin.value != 0 && outcome.type.compare(0, 7, "editor.") == 0)
                trackEditorOutcome(outcome);
            if (outcome.patchSide != 0)
                if (auto it = patchInFlight.find({outcome.channel.value, outcome.patchSide}); it != patchInFlight.end())
                    it->second = std::max(0, it->second - 1);
            if (outcome.patchSide != 0 && outcome.result != CommandResult::Ok &&
                outcome.result != CommandResult::NoChange && patchRejectedListener)
            {
                // WS-148: rechazo tardío de un patch: lo oye la vista de Canales (que avisa y redibuja el patch
                // publicado) y no se repite como aviso general.
                patchRejectedListener({outcome.channel, outcome.patchSide == 1, outcome.result, errorTextOf(outcome)});
                continue;
            }
            if (outcomeListener)
                outcomeListener(outcome);
        }
        if (libraryChanged && libraryListener)
            libraryListener();
    }
};

// ---------------------------------------------------------------------------------------------------------------------

ProtocolRackSource::ProtocolRackSource() : impl_(std::make_unique<Impl>())
{
}
ProtocolRackSource::~ProtocolRackSource() = default;

void ProtocolRackSource::connect(const std::string& host, std::uint16_t port, const std::string& token)
{
    impl_->localEngine = host == "127.0.0.1" || host == "localhost" || host == "::1"; // WS-123 (UI)
    impl_->start([=]() -> std::optional<Target> { return Target{host, port, token}; });
}

void ProtocolRackSource::connectToDiscovered()
{
    impl_->localEngine = true; // WS-123 (UI): el motor descubierto por engine.json es el local
    impl_->start(
        []() -> std::optional<Target>
        {
            const auto info = readDiscoveryFile();
            if (!info)
                return std::nullopt;
            return Target{"127.0.0.1", info->port, info->token};
        });
}

void ProtocolRackSource::disconnect()
{
    impl_->stopWorker();
}

bool ProtocolRackSource::isConnected() const noexcept
{
    return impl_->connected;
}

bool ProtocolRackSource::hasState() const noexcept
{
    return impl_->everHadState;
}

const std::string& ProtocolRackSource::product() const noexcept
{
    return impl_->product;
}

const std::string& ProtocolRackSource::engineVersion() const noexcept
{
    return impl_->engineVersion;
}

std::uint64_t ProtocolRackSource::revision() const noexcept
{
    return impl_->projected.revision;
}

const std::vector<AudioDeviceInfo>& ProtocolRackSource::audioDevices() const noexcept
{
    return impl_->devices;
}

const std::vector<AudioBackendDevices>& ProtocolRackSource::audioBackends() const noexcept
{
    return impl_->backends;
}

void ProtocolRackSource::setOutcomeListener(std::function<void(const CommandOutcome&)> listener)
{
    impl_->outcomeListener = std::move(listener);
}

void ProtocolRackSource::setPatchRejectedListener(std::function<void(const PatchRejection&)> listener)
{
    impl_->patchRejectedListener = std::move(listener);
}

void ProtocolRackSource::setLinkObserver(std::function<void(const LinkEvent&)> observer)
{
    impl_->linkObserver = std::move(observer);
}

bool ProtocolRackSource::supportsEditorOwner() const noexcept
{
    return impl_->localEngine;
}

const RackState& ProtocolRackSource::state() const
{
    return impl_->state;
}

void ProtocolRackSource::setFrozenLevels(std::optional<FrozenLevels> levels)
{
    impl_->frozen = std::move(levels);
}

std::optional<MeterLevels> ProtocolRackSource::pluginMeter(PluginId plugin) const
{
    if (impl_->frozen.has_value())
        return impl_->frozen->plugin;
    const auto it = impl_->pluginMeters.find(plugin.value);
    if (it == impl_->pluginMeters.end())
        return std::nullopt;
    return it->second;
}

std::optional<MeterLevels> ProtocolRackSource::listenMeter() const
{
    return impl_->listenLevels;
}

std::vector<MeterLevels> ProtocolRackSource::outputMeters() const
{
    if (impl_->frozen.has_value())
        return impl_->frozen->outputs;
    return impl_->outputMeters;
}

ChannelMeters ProtocolRackSource::meters(ChannelId channel) const
{
    if (impl_->frozen.has_value())
        return impl_->frozen->channel ? impl_->frozen->channel(channel) : ChannelMeters{};
    const auto it = impl_->meters.find(channel.value);
    return it == impl_->meters.end() ? ChannelMeters{} : it->second;
}

float ProtocolRackSource::cpuPercent() const
{
    if (impl_->frozen.has_value())
        return impl_->frozen->cpuPercent;
    return impl_->cpu;
}

void ProtocolRackSource::update(double seconds)
{
    impl_->update(seconds);
}

void ProtocolRackSource::setListener(std::function<void(const RackChange&)> listener)
{
    impl_->listener = std::move(listener);
}

// ---- Rack
// ------------------------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::setBypass(PluginId plugin, bool bypass)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetBypass))
        return CommandResult::Locked;
    const auto* p = findPluginConst(i.session(), plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    if (p->bypass == bypass)
        return CommandResult::NoChange;
    return i.submit(PluginBypass{plugin, bypass});
}

CommandResult ProtocolRackSource::setChainBypass(ChannelId channel, bool bypass)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetChainBypass))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    std::vector<Command> commands;
    for (const auto pid : ch->chain)
        if (const auto* p = findPluginConst(i.session(), pid); p != nullptr && p->bypass != bypass)
            commands.emplace_back(PluginBypass{pid, bypass});
    if (commands.empty())
        return CommandResult::NoChange;
    return i.submit(std::move(commands));
}

CommandResult ProtocolRackSource::setMute(ChannelId channel, bool mute)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetMute))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (ch->mute == mute)
        return CommandResult::NoChange;
    ChannelSet set;
    set.channelId = channel;
    set.mute = mute;
    return i.submit(set);
}

CommandResult ProtocolRackSource::setSolo(ChannelId channel, bool solo)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSolo))
        return CommandResult::Locked;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if (view == i.state.channels.end())
        return CommandResult::NotFound;
    if (view->solo == solo)
        return CommandResult::NoChange;
    return i.submit(ChannelSolo{channel, solo}); // WS-025 (b): `channel.solo`; el audio lo aplica el grafo (WS-056)
}

// --- WS-252 (b): bus de escucha ---
CommandResult ProtocolRackSource::setListen(const ListenRequest& request)
{
    auto& i = *impl_;
    const auto& listen = i.state.listen;
    if (!listen.known)
        return CommandResult::Unsupported; // un motor anterior a WS-252 no tiene escucha
    if (request.outputs && i.locked(RackCommand::SetListenOutputs))
        return CommandResult::Locked; // E5: en SHOW las salidas de escucha no cambian; el punto y el nivel sí
    ListenSet set;
    if (request.outputs)
    {
        const auto& out = *request.outputs;
        const bool valid = !out.empty() && out.size() <= 2 &&
                           std::all_of(out.begin(), out.end(), [](int ch) { return ch >= 1; }) &&
                           (out.size() < 2 || out[0] != out[1]);
        if (!valid)
            return CommandResult::Invalid;
        set.out = out;
    }
    else if (!listen.designated)
        return CommandResult::Invalid; // punto y nivel piden una escucha ya designada
    if (request.afl)
        set.point = *request.afl ? "afl" : "pfl";
    if (request.levelDb)
        set.gainDb = *request.levelDb;
    const bool changesOutputs = set.out && *set.out != listen.outputs;
    const bool changesPoint = request.afl && *request.afl != listen.afl;
    const bool changesLevel = request.levelDb && *request.levelDb != listen.levelDb;
    if (!changesOutputs && !changesPoint && !changesLevel && listen.designated)
        return CommandResult::NoChange;
    return i.submit(set);
}

CommandResult ProtocolRackSource::clearListen()
{
    auto& i = *impl_;
    const auto& listen = i.state.listen;
    if (!listen.known)
        return CommandResult::Unsupported;
    if (i.locked(RackCommand::ClearListen))
        return CommandResult::Locked;
    if (!listen.designated)
        return CommandResult::NoChange;
    return i.submit(ListenClear{});
}
// --- fin WS-252 (b) ---

CommandResult ProtocolRackSource::setTrimDb(ChannelId channel, float gainDb)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetTrim))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    gainDb = clampDb(gainDb);
    if (ch->gainDb == gainDb)
        return CommandResult::NoChange;
    ChannelSet set;
    set.channelId = channel;
    set.gainDb = gainDb;
    return i.submit(set);
}

namespace
{
/// WS-211 (c): lo común de las dos ganancias de etapa. Son mezcla como el fader: ninguna política de SHOW las bloquea.
template <typename Impl, typename Get, typename Set>
CommandResult submitStageGain(Impl& i, ChannelId channel, float gainDb, bool published, Get current, Set assign)
{
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (!published)
        return CommandResult::Unsupported; // un motor anterior no tiene estas ganancias
    gainDb = clampStageDb(gainDb);
    if (current(*ch) == gainDb)
        return CommandResult::NoChange;
    ChannelSet set;
    set.channelId = channel;
    assign(set, gainDb);
    return i.submit(set);
}
} // namespace

CommandResult ProtocolRackSource::setInputGainDb(ChannelId channel, float gainDb)
{
    auto& i = *impl_;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    const bool published = view != i.state.channels.end() && view->stageGainsKnown;
    return submitStageGain(
        i, channel, gainDb, published, [](const ChannelModel& c) { return c.inputGainDb; },
        [](ChannelSet& set, float db) { set.inputGainDb = db; });
}

void ProtocolRackSource::setStageMetersWanted(bool wanted)
{
    auto& i = *impl_;
    if (i.stageWanted == wanted)
        return;
    i.stageWanted = wanted;
    if (wanted)
        ++i.stageSubscriptions;
    else
    {
        ++i.stageReleases;
        i.stageIn.clear(); // nada de lecturas viejas la próxima vez que se pidan
    }
    // Se publica ya para el próximo `meters.subscribe` tras una reconexión; con enlace, además se cambia la
    // suscripción en caliente (una sola orden: sustituye a la anterior; el motor sólo mide mientras alguien los pide).
    i.outbox.stageMeters = wanted;
    if (!i.connected)
        return;
    std::lock_guard lock(i.outbox.mutex);
    i.outbox.commands.push_back(OutCommand{metersSubscription(wanted), 0});
}

int ProtocolRackSource::stageMeterSubscriptions() const noexcept
{
    return impl_->stageSubscriptions;
}

int ProtocolRackSource::stageMeterReleases() const noexcept
{
    return impl_->stageReleases;
}

CommandResult ProtocolRackSource::setInputListen(ChannelId channel, bool on)
{
    auto& i = *impl_;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if (view == i.state.channels.end())
        return CommandResult::NotFound;
    if (!view->listenInputKnown)
        return CommandResult::Unsupported; // un motor anterior no la tiene
    // Nada la bloquea: es control continuo (como el solo); no pasa por la política de SHOW
    if (on)
    {
        const bool renewal = i.listenHeld == channel;
        if (renewal && i.listenRefused)
            return CommandResult::NoChange; // rechazada: no se renueva
        if (!renewal)
            i.listenRefused = false;
        const auto result = i.submit(ChannelListenInput{channel, true}); // repetir `on: true` es la renovación
        if (result == CommandResult::Ok)
        {
            i.listenHeld = channel;
            if (renewal)
                ++i.listenRenewals;
        }
        return result;
    }
    if (!(i.listenHeld == channel))
        return CommandResult::NoChange; // no la mantenía esta fuente: soltar sólo suelta la propia
    i.listenHeld = ChannelId{};
    return i.submit(ChannelListenInput{channel, false});
}

int ProtocolRackSource::inputListenRenewals() const noexcept
{
    return impl_->listenRenewals;
}

CommandResult ProtocolRackSource::setPluginListen(PluginId plugin, bool on)
{
    auto& i = *impl_;
    const auto* p = findPluginConst(i.session(), plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    // Un motor que no publica `listenBypass` (o que contestó «orden desconocida») no la tiene: la pantalla usa
    // `plugin.bypass`
    const SlotView* view = nullptr;
    for (const auto& c : i.state.channels)
        for (const auto& s : c.slots)
            if (s.id == plugin)
                view = &s;
    if (i.pluginListenUnknown || view == nullptr || !view->listenBypassKnown)
        return CommandResult::Unsupported;
    // Nada la bloquea (como `plugin.bypass`, que vale con SHOW): no pasa por la política de SHOW
    if (on)
    {
        const bool renewal = i.pluginListenHeld == plugin;
        const auto result = i.submit(PluginListenBypass{plugin, true}); // repetir `on: true` es la renovación
        if (result == CommandResult::Ok)
        {
            i.pluginListenHeld = plugin;
            if (renewal)
                ++i.pluginListenRenewals;
        }
        return result;
    }
    if (!(i.pluginListenHeld == plugin))
        return CommandResult::NoChange; // no la mantenía esta fuente: soltar sólo suelta la propia
    i.pluginListenHeld = PluginId{};
    return i.submit(PluginListenBypass{plugin, false});
}

std::uint64_t ProtocolRackSource::connectionEpoch() const
{
    return impl_->epoch;
}

int ProtocolRackSource::pluginListenRenewals() const noexcept
{
    return impl_->pluginListenRenewals;
}

bool ProtocolRackSource::inputListenRefused(ChannelId channel) const
{
    return impl_->listenRefused && impl_->listenHeld == channel;
}

bool ProtocolRackSource::stageMetersWanted() const noexcept
{
    return impl_->stageWanted;
}

CommandResult ProtocolRackSource::movePlugin(PluginId plugin, ChannelId destination, int gapIndex)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::MovePlugin))
        return CommandResult::Locked;
    const auto* src = channelOfPlugin(i.session(), plugin);
    const auto* dst = findChannel(i.session(), destination);
    if (src == nullptr || dst == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(dst->chain.size()))
        return CommandResult::Invalid;
    const auto srcIt = std::find(src->chain.begin(), src->chain.end(), plugin);
    const int srcIndex = static_cast<int>(srcIt - src->chain.begin());
    int finalIndex = gapIndex;
    if (src == dst && srcIndex < gapIndex)
        --finalIndex;
    if (src == dst && finalIndex == srcIndex)
        return CommandResult::NoChange;

    // Como el mock: un canal con routing que es una cadena vuelve a forma lineal antes; un grafo no se puede reordenar
    // desde el Rack. Los comandos viajan por el mismo socket y el motor los procesa en orden.
    std::vector<Command> commands;
    std::vector<const ChannelModel*> touched{src};
    if (dst != src)
        touched.push_back(dst);
    for (const auto* ch : touched)
    {
        if (ch->routing.empty())
            continue;
        if (classifyChannel(toStripDescription(*ch, i.session())) != ChannelShape::Linear)
            return CommandResult::Invalid;
        commands.emplace_back(RoutingToLinear{ch->id});
    }
    commands.emplace_back(PluginMove{plugin, destination, finalIndex});
    return i.submit(std::move(commands));
}

CommandResult ProtocolRackSource::copyPlugin(PluginId plugin, ChannelId destination, int gapIndex)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::CopyPlugin))
        return CommandResult::Locked;
    const auto* dst = findChannel(i.session(), destination);
    if (findPluginConst(i.session(), plugin) == nullptr || dst == nullptr)
        return CommandResult::NotFound;
    if (gapIndex < 0 || gapIndex > static_cast<int>(dst->chain.size()))
        return CommandResult::Invalid;
    // `plugin.copy` (WS-025 b) clona referencia, estado y parámetros. Un canal con routing explícito que sea una cadena
    // vuelve a forma lineal en el motor; un grafo de verdad es de sólo lectura para el Rack, como en el mock.
    if (!dst->routing.empty() && classifyChannel(toStripDescription(*dst, i.session())) != ChannelShape::Linear)
        return CommandResult::Invalid;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [destination](const ChannelView& c) { return c.id == destination; });
    if ((view != i.state.channels.end() && !view->active) ||
        !canAddOne(i.state.limits.pluginInstances, static_cast<int>(i.session().plugins.size())))
        return CommandResult::LimitReached;
    return i.submit(PluginCopy{plugin, destination, gapIndex});
}

CommandResult ProtocolRackSource::removePlugin(PluginId plugin)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemovePlugin))
        return CommandResult::Locked;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    return i.submit(PluginRemove{plugin});
}

CommandResult ProtocolRackSource::addPlugin(ChannelId channel, const std::string&)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    // plugin.load pide format + uid del catálogo, no una etiqueta: se añade desde la biblioteca, con la referencia.
    return CommandResult::Unsupported;
}

CommandResult ProtocolRackSource::addChannel(const std::string& name)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddChannel))
        return CommandResult::Locked;
    if (name.empty())
        return CommandResult::Invalid;
    if (!canAddOne(i.state.limits.channels, static_cast<int>(i.session().channels.size())))
        return CommandResult::LimitReached;
    // WS-196: la siguiente entrada libre que exista y la salida principal de los demás canales; nunca «la del mismo
    // número que el canal» (in [3] / out [3] en un dispositivo 2x2 cerraba la beta.12).
    auto patch = newChannelPatch(i.state);
    return i.submit(ChannelAdd{name, std::move(patch.in), std::move(patch.out)});
}

CommandResult ProtocolRackSource::removeChannel(ChannelId channel)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveChannel))
        return CommandResult::Locked;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    return i.submit(ChannelRemove{channel});
}

// WS-114 (c): nombre y color del canal por `channel.set`. El motor no los bloquea con SHOW (sólo `in`/`out`).
CommandResult ProtocolRackSource::renameChannel(ChannelId channel, const std::string& name)
{
    auto& i = *impl_;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (name.empty())
        return CommandResult::Invalid;
    if (ch->name == name)
        return CommandResult::NoChange;
    ChannelSet set;
    set.channelId = channel;
    set.name = name;
    return i.submit(set);
}

CommandResult ProtocolRackSource::setChannelColour(ChannelId channel, std::uint32_t argb)
{
    auto& i = *impl_;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (argb == 0)
        return CommandResult::Invalid; // `channel.set {color}` exige #RRGGBB: el motor no permite quitar el color
    char hex[16];
    std::snprintf(hex, sizeof hex, "#%06X", static_cast<unsigned>(argb & 0x00FFFFFFu));
    if (ch->color == hex)
        return CommandResult::NoChange;
    ChannelSet set;
    set.channelId = channel;
    set.color = std::string(hex);
    return i.submit(set);
}

// WS-135 (ADR-0012, anexo A): `channel.move` lleva el canal o bus a `index` de la lista (0 = primero). Con SHOW,
// bloqueado.
CommandResult ProtocolRackSource::moveChannel(ChannelId channel, int index)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::MoveChannel))
        return CommandResult::Locked;
    const auto& channels = i.state.channels;
    const auto it =
        std::find_if(channels.begin(), channels.end(), [channel](const ChannelView& c) { return c.id == channel; });
    if (it == channels.end())
        return CommandResult::NotFound;
    if (index < 0 || index >= static_cast<int>(channels.size()))
        return CommandResult::Invalid; // el motor rechaza un índice fuera de 0..n-1
    if (static_cast<int>(it - channels.begin()) == index)
        return CommandResult::NoChange;
    return i.submit(ChannelMove{channel, index});
}

// ---- I/O
// -------------------------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::changeDevice(const std::string& deviceName)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (deviceName.empty())
        return CommandResult::Invalid;
    if (i.state.io.deviceName == deviceName)
        return CommandResult::NoChange;
    AudioDeviceSetup setup;
    setup.backend = i.state.io.backend;
    setup.inputDevice = deviceName;
    setup.outputDevice = deviceName;
    setup.sampleRate = i.state.sampleRate;
    setup.bufferSize = i.state.bufferSize;
    return i.submit(AudioSetDevice{setup});
}

CommandResult ProtocolRackSource::selectAudioDevice(const AudioDeviceInfo& device)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (device.name.empty() || device.sampleRates.empty() || device.bufferSizes.empty())
        return CommandResult::Invalid;
    // Un dispositivo de un solo lado (WASAPI: "Altavoces" sólo sale) cambia ese lado y deja el otro como estaba.
    const bool sameType = i.state.io.backend == device.backend;
    const bool asInput = device.isInput || (!device.isOutput && !device.inputNames.empty());
    const bool asOutput = device.isOutput || (!device.isInput && !device.outputNames.empty());
    AudioDeviceDescription description;
    description.backend = device.backend;
    description.inputDevice = asInput ? device.name : (sameType ? i.state.io.inputDevice : std::string());
    description.outputDevice = asOutput ? device.name : (sameType ? i.state.io.outputDevice : std::string());
    description.sampleRates = device.sampleRates;
    description.bufferSizes = device.bufferSizes;
    description.defaultSampleRate = device.defaultSampleRate;
    description.defaultBufferSize = device.defaultBufferSize;
    return i.submit(AudioSetDevice{makeSetupFromDescription(description, i.state.sampleRate, i.state.bufferSize)});
}

CommandResult ProtocolRackSource::selectAudioDevices(const AudioDeviceDescription& description)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ChangeDevice))
        return CommandResult::Locked;
    if (!description.error.empty() || (description.inputDevice.empty() && description.outputDevice.empty()) ||
        description.sampleRates.empty() || description.bufferSizes.empty())
        return CommandResult::Invalid;
    return i.submit(AudioSetDevice{makeSetupFromDescription(description, i.state.sampleRate, i.state.bufferSize)});
}

CommandResult ProtocolRackSource::setLatencyBudgetMs(float ms)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetLatencyBudget))
        return CommandResult::Locked;
    if (!(ms >= 0.0f && ms <= 1000.0f))
        return CommandResult::Invalid;
    if (i.state.latencyBudgetMs == ms)
        return CommandResult::NoChange;
    SessionSet set;
    set.latencyBudgetMs = ms;
    return i.submit(std::move(set));
}

CommandResult ProtocolRackSource::setSampleRate(double rate)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ChangeSampleRate))
        return CommandResult::Locked;
    const auto& io = i.state.io;
    if (std::find(io.sampleRates.begin(), io.sampleRates.end(), rate) == io.sampleRates.end() ||
        (io.deviceName.empty() && io.inputDevice.empty() && io.outputDevice.empty()))
        return CommandResult::Invalid;
    if (i.state.sampleRate == rate)
        return CommandResult::NoChange;
    return i.submit(AudioSetDevice{makeSetDeviceSetup(io, rate, i.state.bufferSize)});
}

CommandResult ProtocolRackSource::setBufferSize(int frames)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ChangeBufferSize))
        return CommandResult::Locked;
    const auto& io = i.state.io;
    if (std::find(io.bufferSizes.begin(), io.bufferSizes.end(), frames) == io.bufferSizes.end() ||
        (io.deviceName.empty() && io.inputDevice.empty() && io.outputDevice.empty()))
        return CommandResult::Invalid;
    if (i.state.bufferSize == frames)
        return CommandResult::NoChange;
    return i.submit(AudioSetDevice{makeSetDeviceSetup(io, i.state.sampleRate, frames)});
}

namespace
{
/// Quita los repetidos conservando el orden de la primera aparición (el orden puede tener sentido estéreo L/R).
void dedupeKeepingOrder(std::vector<int>& list)
{
    std::vector<int> seen;
    for (const int p : list)
        if (std::find(seen.begin(), seen.end(), p) == seen.end())
            seen.push_back(p);
    list = std::move(seen);
}
} // namespace

CommandResult ProtocolRackSource::setPatchInput(ChannelId channel, int physical, bool assigned)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetPatch))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto available = static_cast<int>(i.state.io.inputNames.size());
    if (physical < 1 || (available > 0 && physical > available))
        return CommandResult::Invalid;
    auto list = ch->in;
    dedupeKeepingOrder(list); // WS-148: una sesion guardada con `[1,1,3]` sigue cargando, pero no se reenvia repetida
    const auto it = std::find(list.begin(), list.end(), physical);
    if (assigned == (it != list.end()))
        return CommandResult::NoChange;
    if (assigned)
        list.push_back(physical);
    else
        list.erase(it);
    ChannelSet set;
    set.channelId = channel;
    set.in = std::move(list);
    return i.submit(set);
}

CommandResult ProtocolRackSource::setPatchOutput(ChannelId channel, int physical, bool assigned)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetPatch))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto available = static_cast<int>(i.state.io.outputNames.size());
    if (physical < 1 || (available > 0 && physical > available))
        return CommandResult::Invalid;
    auto list = ch->out;
    dedupeKeepingOrder(list); // WS-148: una sesion guardada con `[1,1,3]` sigue cargando, pero no se reenvia repetida
    const auto it = std::find(list.begin(), list.end(), physical);
    if (assigned == (it != list.end()))
        return CommandResult::NoChange;
    if (assigned)
        list.push_back(physical);
    else
        list.erase(it);
    ChannelSet set;
    set.channelId = channel;
    set.out = std::move(list);
    return i.submit(set);
}

CommandResult ProtocolRackSource::setChannelPatch(ChannelId channel, bool input, const std::vector<int>& ports)
{
    // WS-148: UNA orden `channel.set {in|out}` con la lista completa: el motor la aplica de una vez y el estado
    // publicado nunca pasa por la unión de la lista vieja y la nueva.
    auto& i = *impl_;
    if (i.locked(RackCommand::SetPatch))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (input && (ch->kind == ChannelKind::Bus || ports.size() > 2))
        return CommandResult::Invalid; // un bus no tiene entradas físicas; un canal admite 1 o 2 (ancho del nodo)
    const auto available = static_cast<int>(input ? i.state.io.inputNames.size() : i.state.io.outputNames.size());
    std::vector<int> sorted = ports;
    std::sort(sorted.begin(), sorted.end());
    for (std::size_t k = 0; k < sorted.size(); ++k)
        if (sorted[k] < 1 || (available > 0 && sorted[k] > available) || (k > 0 && sorted[k] == sorted[k - 1]))
            return CommandResult::Invalid;
    int& inFlight = i.patchInFlight[{channel.value, input ? 1 : 2}];
    if (ports == (input ? ch->in : ch->out) && inFlight == 0)
        return CommandResult::NoChange; // con una orden en vuelo no: volver al valor publicado es un cambio real
    ChannelSet set;
    set.channelId = channel;
    if (input)
        set.in = ports;
    else
        set.out = ports;
    const auto result = i.submit(set);
    if (result == CommandResult::Ok)
        ++inFlight;
    return result;
}

// WS-166 (a): UNA orden `channel.set {outBus, out}` (WS-165): el motor aplica las dos a la vez y publica un solo delta.
// El bucle (`routing.cycle`) y el destino que no es un bus (`routing.badEndpoint`) los comprueba también el motor.
CommandResult ProtocolRackSource::setChannelOutBus(ChannelId channel, ChannelId bus,
                                                   const std::optional<std::vector<int>>& ports)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetPatch))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    std::vector<int> sorted;
    if (ports.has_value())
    {
        const auto available = static_cast<int>(i.state.io.outputNames.size());
        sorted = *ports;
        std::sort(sorted.begin(), sorted.end());
        for (std::size_t k = 0; k < sorted.size(); ++k)
            if (sorted[k] < 1 || (available > 0 && sorted[k] > available) || (k > 0 && sorted[k] == sorted[k - 1]))
                return CommandResult::Invalid;
    }
    ChannelSet set;
    set.channelId = channel;
    if (bus.isValid())
    {
        const auto* target = findChannel(i.session(), bus);
        if (target == nullptr)
            return CommandResult::NotFound;
        if (target->kind != ChannelKind::Bus || bus == channel)
            return CommandResult::Invalid;
        if (ch->outBus == bus && ch->out.empty() && i.patchInFlight[{channel.value, 2}] == 0)
            return CommandResult::NoChange;
        set.outBus = bus;
        set.out = std::vector<int>{}; // un grupo: el canal sale sólo por él
    }
    else
    {
        std::vector<int> mine = ch->out;
        std::sort(mine.begin(), mine.end());
        if (!ch->outBus.isValid() && (!ports.has_value() || sorted == mine) && i.patchInFlight[{channel.value, 2}] == 0)
            return CommandResult::NoChange;
        set.outBus = ChannelId{}; // `"outBus": null`
        if (ports.has_value())
            set.out = *ports;
    }
    const auto result = i.submit(set);
    if (result == CommandResult::Ok && set.out.has_value())
        ++i.patchInFlight[{channel.value, 2}];
    return result;
}

// WS-166 (a): «+ Nuevo grupo…»: `channel.addBus {busRole: "group", outFrom}` (WS-165). El motor da al grupo la salida
// del canal y deja al canal saliendo sólo por él, todo en una orden atómica.
CommandResult ProtocolRackSource::addGroupFrom(ChannelId channel, const std::string& name)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (name.empty())
        return CommandResult::Invalid;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    if (!canAddOne(i.state.limits.channels, static_cast<int>(i.session().channels.size())))
        return CommandResult::LimitReached;
    ChannelAddBus command;
    command.name = name;
    command.width = 2;
    command.busRole = BusRole::Group;
    command.outFrom = channel;
    return i.submit(std::move(command));
}

CommandResult ProtocolRackSource::resetXruns()
{
    return impl_->submit(AudioResetXruns{}); // WS-025 (b): `audio.resetXruns`
}

CommandResult ProtocolRackSource::startLoopback()
{
    // WS-054 (b): `audio.loopback.start` sin canales = los primeros abiertos. En SHOW, Locked sin molestar al motor.
    auto& i = *impl_;
    if (i.locked(RackCommand::RunLoopback))
        return CommandResult::Locked;
    return i.submit(AudioLoopbackStart{});
}

CommandResult ProtocolRackSource::cancelLoopback()
{
    return impl_->submit(AudioLoopbackCancel{}); // nunca bloqueado, tampoco en SHOW
}

// ---- Snapshots
// -------------------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::stepSnapshot(int delta)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RecallSnapshot))
        return CommandResult::Locked;
    const auto& snapshots = i.session().snapshots;
    if (snapshots.empty())
        return CommandResult::NotFound;
    const int current = i.state.activeSnapshotIndex;
    const int last = static_cast<int>(snapshots.size()) - 1;
    const int target = std::clamp(current < 0 ? (delta > 0 ? 0 : last) : current + delta, 0, last);
    if (target == current)
        return CommandResult::NoChange;
    return i.submit(SnapshotRecall{snapshots[static_cast<std::size_t>(target)].id});
}

CommandResult ProtocolRackSource::saveSnapshot(const std::string& name)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SaveSnapshot))
        return CommandResult::Locked;
    return i.submit(SnapshotSave{name.empty() ? nextSnapshotName(i.state) : name});
}

CommandResult ProtocolRackSource::updateSnapshot(SnapshotId id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::UpdateSnapshot))
        return CommandResult::Locked;
    if (findSnapshotConst(i.session(), id) == nullptr)
        return CommandResult::NotFound;
    return i.submit(SnapshotUpdate{id});
}

CommandResult ProtocolRackSource::recallSnapshot(SnapshotId id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RecallSnapshot))
        return CommandResult::Locked;
    if (findSnapshotConst(i.session(), id) == nullptr)
        return CommandResult::NotFound;
    return i.submit(SnapshotRecall{id});
}

CommandResult ProtocolRackSource::renameSnapshot(SnapshotId id, const std::string& name)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RenameSnapshot))
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (name.empty())
        return CommandResult::Invalid;
    if (sn->name == name)
        return CommandResult::NoChange;
    return i.submit(SnapshotRename{id, name});
}

CommandResult ProtocolRackSource::setSnapshotColour(SnapshotId id, std::uint32_t argb)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSnapshotColour))
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (argb != 0 && std::none_of(std::begin(kSnapshotColours), std::end(kSnapshotColours),
                                  [argb](std::uint32_t colour) { return colour == argb; }))
        return CommandResult::Invalid; // como el mock: sólo la paleta de ocho (o 0 = sin color, WS-103)
    const auto shown = std::find_if(i.state.snapshots.begin(), i.state.snapshots.end(),
                                    [id](const SnapshotView& s) { return s.id == id; });
    if (shown != i.state.snapshots.end() && shown->colourArgb == argb)
        return CommandResult::NoChange;
    return i.submit(SnapshotSetColour{id, argb}); // WS-025 (b): `snapshot.setColour`
}

CommandResult ProtocolRackSource::setSnapshotKeyTrigger(SnapshotId id, const std::string& keyTrigger)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSnapshotKeyTrigger)) // WS-103: bloqueado en SHOW (el PC y el color siguen operativos)
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (sn->keyTrigger == keyTrigger)
        return CommandResult::NoChange;
    return i.submit(SnapshotSetKeyTrigger{id, keyTrigger}); // WS-025 (b): `snapshot.setKeyTrigger`
}

CommandResult ProtocolRackSource::setSnapshotTrigger(SnapshotId id, std::optional<MidiProgramChange> trigger)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSnapshotTrigger))
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    if (trigger && !isValidProgramChange(*trigger))
        return CommandResult::Invalid;
    if (sn->trigger == trigger)
        return CommandResult::NoChange;
    return i.submit(SnapshotSetTrigger{id, trigger});
}

CommandResult ProtocolRackSource::deleteSnapshot(SnapshotId id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::DeleteSnapshot))
        return CommandResult::Locked;
    if (findSnapshotConst(i.session(), id) == nullptr)
        return CommandResult::NotFound;
    return i.submit(SnapshotDelete{id});
}

CommandResult ProtocolRackSource::setShowMode(bool on)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetShowMode))
        return CommandResult::Locked;
    if (i.state.showMode == on)
        return CommandResult::NoChange;
    return i.submit(ShowSet{on});
}

// ---- Cadena / grafo (WS-044)
// -----------------------------------------------------------------------------------------

ChainState ProtocolRackSource::chainState(ChannelId channel) const
{
    return projectChainState(impl_->projected, channel);
}

CommandResult ProtocolRackSource::connect(ChannelId channel, Endpoint from, Endpoint to, InputPort port)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::Connect))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr || !endpointExists(i.session(), *ch, from) || !endpointExists(i.session(), *ch, to))
        return CommandResult::NotFound;
    if (!isSource(from) || !isSink(to) || from == to)
        return CommandResult::Invalid;
    if (port == InputPort::Sidechain && to.kind != EndpointKind::Plugin)
        return CommandResult::Invalid;
    const auto& routing = ch->routing;
    if (std::find(routing.begin(), routing.end(), ConnectionModel{from, to, port}) != routing.end())
        return CommandResult::NoChange;
    return i.submit(RoutingConnect{channel, from, to, port});
}

CommandResult ProtocolRackSource::disconnect(ChannelId channel, Endpoint from, Endpoint to, InputPort port)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::Disconnect))
        return CommandResult::Locked;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    return i.submit(RoutingDisconnect{channel, from, to, port});
}

CommandResult ProtocolRackSource::addSumNode(ChannelId channel)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddSumNode))
        return CommandResult::Locked;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    return i.submit(RoutingAddNode{channel, HostNodeKind::Sum});
}

CommandResult ProtocolRackSource::removeHostNode(ChannelId channel, NodeId node)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveHostNode))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (std::none_of(ch->nodes.begin(), ch->nodes.end(), [node](const HostNodeModel& n) { return n.id == node; }))
        return CommandResult::NotFound;
    return i.submit(RoutingRemoveNode{channel, node});
}

CommandResult ProtocolRackSource::addSend(ChannelId channel, SendTarget target, bool pre, std::optional<float> gainDb,
                                          std::optional<bool> mute)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddSend))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (target.bus.isValid() == target.sidechain.isValid())
        return CommandResult::Invalid; // exactamente un destino
    if (target.bus.isValid())
    {
        const auto* bus = findChannel(i.session(), target.bus);
        if (bus == nullptr)
            return CommandResult::NotFound;
        if (bus->kind != ChannelKind::Bus || bus->id == ch->id)
            return CommandResult::Invalid;
    }
    else if (findPluginConst(i.session(), target.sidechain) == nullptr)
        return CommandResult::NotFound;
    if (gainDb.has_value())
    {
        if (!std::isfinite(*gainDb))
            return CommandResult::Invalid;
        gainDb = clampDb(*gainDb);
    }
    return i.submit(SendAdd{channel, target.bus, target.sidechain, pre, gainDb, mute});
}

// WS-162: `send.set {to}` (WS-161). Las mismas comprobaciones previas que `addSend`; el motor valida el ciclo.
CommandResult ProtocolRackSource::setSendTarget(ChannelId channel, NodeId send, SendTarget target)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSendTarget))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    if (target.bus.isValid() == target.sidechain.isValid())
        return CommandResult::Invalid; // exactamente un destino
    if (target.bus.isValid())
    {
        const auto* bus = findChannel(i.session(), target.bus);
        if (bus == nullptr)
            return CommandResult::NotFound;
        if (bus->kind != ChannelKind::Bus || bus->id == ch->id)
            return CommandResult::Invalid;
    }
    else if (findPluginConst(i.session(), target.sidechain) == nullptr)
        return CommandResult::NotFound;
    if (it->toBus == target.bus && it->toSidechain == target.sidechain)
        return CommandResult::NoChange;
    SendSet set;
    set.channelId = channel;
    set.nodeId = send;
    set.toBus = target.bus;
    set.toSidechain = target.sidechain;
    return i.submit(set);
}

CommandResult ProtocolRackSource::removeSend(ChannelId channel, NodeId send)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveSend))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (std::none_of(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; }))
        return CommandResult::NotFound;
    return i.submit(SendRemove{channel, send});
}

CommandResult ProtocolRackSource::setSendLevel(ChannelId channel, NodeId send, float gainDb, bool mute)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSendLevel))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    gainDb = clampDb(gainDb);
    if (it->gainDb == gainDb && it->mute == mute)
        return CommandResult::NoChange;
    SendSet set;
    set.channelId = channel;
    set.nodeId = send;
    set.gainDb = gainDb;
    set.mute = mute;
    return i.submit(set);
}

CommandResult ProtocolRackSource::setSendPre(ChannelId channel, NodeId send, bool pre)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSendPre))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    if (it->pre == pre)
        return CommandResult::NoChange;
    SendSet set;
    set.channelId = channel;
    set.nodeId = send;
    set.pre = pre;
    return i.submit(set);
}

// WS-166 (b): `send.set {from}` (WS-165). Una toma clásica manda `from: null`. El motor valida lo demás
// (`notFound.endpoint`, `routing.badEndpoint`, `routing.cycle`): la fuente sólo descarta lo que no cambia.
CommandResult ProtocolRackSource::setSendTap(ChannelId channel, NodeId send, const SendTap& tap)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetSendTarget))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    const auto it =
        std::find_if(ch->sends.begin(), ch->sends.end(), [send](const SendModel& s) { return s.id == send; });
    if (it == ch->sends.end())
        return CommandResult::NotFound;
    std::optional<Endpoint> from;
    switch (tap.kind)
    {
    case SendTap::Kind::Trim:
    case SendTap::Kind::Pre:
        break;
    case SendTap::Kind::Input:
        from = Endpoint{EndpointKind::In, 0};
        break;
    case SendTap::Kind::Plugin:
        if (!tap.plugin.isValid())
            return CommandResult::Invalid;
        from = Endpoint{EndpointKind::Plugin, tap.plugin.value};
        break;
    case SendTap::Kind::Node:
        if (tap.node.value == 0)
            return CommandResult::Invalid;
        from = Endpoint{EndpointKind::Node, nodeNumber(tap.node)};
        break;
    }
    // «from» ausente, «trim» y «pre» publican la toma clásica: pedir la clásica sobre una clásica no cambia nada.
    const bool currentClassic =
        !it->from || it->from->kind == EndpointKind::Pre || it->from->kind == EndpointKind::Trim;
    if (from ? (!currentClassic && it->from == from) : currentClassic)
        return CommandResult::NoChange;
    SendSet set;
    set.channelId = channel;
    set.nodeId = send;
    set.from = from; // std::optional<std::optional<Endpoint>>: con valor vacío = `"from": null`
    return i.submit(set);
}

CommandResult ProtocolRackSource::addBus(const std::string& name, int width)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (name.empty() || (width != 1 && width != 2))
        return CommandResult::Invalid;
    if (!canAddOne(i.state.limits.channels, static_cast<int>(i.session().channels.size())))
        return CommandResult::LimitReached;
    std::vector<int> out;
    for (int line = 1; line <= width; ++line)
        out.push_back(line);
    return i.submit(ChannelAddBus{name, width, out});
}

// WS-162: `channel.addBus {plugin, sendFrom}` (WS-161): bus, plugin y envio en una orden; el motor lo aplica todo o
// nada. La salida del bus es la del canal que envia.
CommandResult ProtocolRackSource::addBusWithPlugin(const BusWithPluginRequest& request)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddBus))
        return CommandResult::Locked;
    if (request.name.empty() || (request.width != 1 && request.width != 2) || !std::isfinite(request.gainDb) ||
        (request.plugin.has_value() && request.plugin->uid.empty()))
        return CommandResult::Invalid;
    const auto* from = findChannel(i.session(), request.from);
    if (from == nullptr)
        return CommandResult::NotFound;
    if (!canAddOne(i.state.limits.channels, static_cast<int>(i.session().channels.size())))
        return CommandResult::LimitReached;
    if (request.plugin.has_value() &&
        !canAddOne(i.state.limits.pluginInstances, static_cast<int>(i.session().plugins.size())))
        return CommandResult::LimitReached;
    ChannelAddBus command;
    command.name = request.name;
    command.width = request.width;
    command.out = from->out;
    command.plugin = request.plugin;
    if (request.createSend)
    {
        BusSendFrom send;
        send.channelId = request.from;
        send.pre = request.pre;
        send.gainDb = clampDb(request.gainDb);
        send.mute = request.mute;
        command.sendFrom = send;
    }
    return i.submit(std::move(command));
}

CommandResult ProtocolRackSource::toLinear(ChannelId channel)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::ToLinear))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (ch->routing.empty())
        return CommandResult::NoChange;
    if (classifyChannel(toStripDescription(*ch, i.session())) != ChannelShape::Linear)
        return CommandResult::Invalid;
    return i.submit(RoutingToLinear{channel});
}
// ---- Pantalla del plugin (WS-032 a)
// ------------------------------------------------------------------------------------------

namespace
{
#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
#else
extern "C" int getpid();
#endif

/// Pid de este proceso: el motor lo usa para devolver el primer plano a la UI al ocultar o cerrar un editor.
std::int64_t ownPid()
{
#if defined(_WIN32)
    return static_cast<std::int64_t>(GetCurrentProcessId());
#else
    return static_cast<std::int64_t>(getpid());
#endif
}

EditorFocus withClientPid(EditorFocus focus)
{
    if (focus.clientPid == 0)
        focus.clientPid = ownPid();
    return focus;
}
} // namespace

PluginDetail ProtocolRackSource::pluginDetail(PluginId plugin) const
{
    const auto& details = impl_->projected.details;
    const auto it = details.find(plugin.value);
    auto detail = it == details.end() ? PluginDetail{} : it->second;
    if (const auto e = impl_->editorErrors.find(plugin.value); e != impl_->editorErrors.end() && detail.known)
    {
        detail.editorError = e->second.text;
        detail.editorErrorCode = e->second.code;
    }
    if (const auto h = impl_->editorHandles.find(plugin.value); h != impl_->editorHandles.end() && detail.known)
        detail.editorWindow = h->second;
    return detail;
}

CommandResult ProtocolRackSource::setParam(ParamAddress address, float normalized)
{
    auto& i = *impl_;
    if (!std::isfinite(normalized))
        return CommandResult::Invalid;
    const auto it = i.projected.details.find(address.plugin.value);
    if (it == i.projected.details.end())
        return CommandResult::NotFound;
    const auto& params = it->second.params;
    const auto p =
        std::find_if(params.begin(), params.end(), [&](const ParamView& v) { return v.id == address.param; });
    if (p == params.end())
        return CommandResult::NotFound;
    if (p->readOnly)
        return CommandResult::Invalid;
    const float value = snapParamValue(*p, normalized);
    if (value == p->value)
        return CommandResult::NoChange;
    return i.submit(ParamSet{address.plugin, address.param, value});
}

CommandResult ProtocolRackSource::paramGesture(ParamAddress address, GesturePhase phase)
{
    auto& i = *impl_;
    const auto it = i.projected.details.find(address.plugin.value);
    if (it == i.projected.details.end())
        return CommandResult::NotFound;
    const auto& params = it->second.params;
    if (std::none_of(params.begin(), params.end(), [&](const ParamView& v) { return v.id == address.param; }))
        return CommandResult::NotFound;
    return i.submit(ParamGesture{address.plugin, address.param, phase});
}

CommandResult ProtocolRackSource::openEditor(PluginId plugin, const EditorPlacement& placement,
                                             const EditorFocus& focus)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    // Sin comprobar hasEditor aquí: la respuesta del motor es la fuente de verdad (hoy este rol aún no tiene ventanas
    // y contesta plugin.noEditor); la pantalla sólo ofrece el botón cuando el catálogo dice que hay editor.
    return i.submit(EditorOpen{plugin, placement, withClientPid(focus)});
}

CommandResult ProtocolRackSource::showEditor(PluginId plugin, const EditorFocus& focus)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    return i.submit(EditorShow{plugin, withClientPid(focus)});
}

CommandResult ProtocolRackSource::showEditorAt(PluginId plugin, const EditorPlacement& placement,
                                               const EditorFocus& focus)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    EditorShow show{plugin, withClientPid(focus), placement};
    return i.submit(std::move(show));
}

CommandResult ProtocolRackSource::hideEditor(PluginId plugin)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    return i.submit(EditorHide{plugin});
}

CommandResult ProtocolRackSource::closeEditor(PluginId plugin)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    return i.submit(EditorClose{plugin});
}

CommandResult ProtocolRackSource::replacePlugin(PluginId plugin, const PluginRef& with)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    const auto* p = findPluginConst(i.session(), plugin);
    if (p == nullptr)
        return CommandResult::NotFound;
    if (with.uid.empty())
        return CommandResult::Invalid;
    if (!p->missing && p->ref.format == with.format && p->ref.uid == with.uid)
        return CommandResult::NoChange;
    return i.submit(PluginReplace{plugin, with});
}

// ---- Control MIDI (WS-061) ------------------------------------------------------------------------------------------

const std::vector<MidiDeviceInfo>& ProtocolRackSource::midiDevices() const
{
    return impl_->midiDevices;
}

CommandResult ProtocolRackSource::refreshMidiDevices()
{
    return impl_->submit(ControlDevices{}); // operativo en SHOW: sólo lee
}

CommandResult ProtocolRackSource::setMidiDevice(const std::string& id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::SetMidiDevice))
        return CommandResult::Locked;
    if (i.state.control.known && i.state.control.midiDevice == id)
        return CommandResult::NoChange;
    return i.submit(ControlSetDevice{id});
}

CommandResult ProtocolRackSource::learnSnapshot(SnapshotId id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    ControlLearnStart start;
    start.action.kind = ControlActionKind::RecallSnapshot;
    start.action.snapshot = id;
    start.label = sn->name;
    Impl::ReplaceOnLearn replace;
    replace.snapshot = id;
    replace.oldBindings = snapshotBindingIds(i.state.control, id);
    replace.hadTrigger = sn->trigger.has_value();
    const auto result = i.submit(std::move(start));
    if (result == CommandResult::Ok)
        i.replaceOnLearn = std::move(replace);
    return result;
}

// ---- Pánico (WS-050 b) ----------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::setPanic(bool on)
{
    auto& i = *impl_;
    // Nunca lo bloquea el modo SHOW. Sin estado todavía no se sabe si ya estaba así: se manda y el motor lo decide.
    if (i.everHadState && i.connected && i.state.panic.on == on)
        return CommandResult::NoChange;
    return i.submit(PanicSet{on});
}

CommandResult ProtocolRackSource::learnPanic()
{
    auto& i = *impl_;
    if (i.locked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    ControlLearnStart start;
    start.action.kind = ControlActionKind::Panic;
    start.label = i18n::tr("app.default.panic");
    Impl::ReplaceOnLearn replace;
    replace.panic = true;
    replace.oldBindings = panicBindingIds(i.state.control);
    const auto result = i.submit(std::move(start));
    if (result == CommandResult::Ok)
        i.replaceOnLearn = std::move(replace);
    return result;
}

CommandResult ProtocolRackSource::removePanicBinding()
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    std::vector<Command> commands;
    for (const auto id : panicBindingIds(i.state.control))
        commands.push_back(ControlBindingRemove{id});
    if (commands.empty())
        return CommandResult::NoChange;
    return i.submit(std::move(commands));
}

CommandResult ProtocolRackSource::learnBinding(const ControlAction& action, const std::string& label,
                                               std::optional<std::uint32_t> replaceBinding)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::MidiLearn))
        return CommandResult::Locked;
    if (replaceBinding && std::none_of(i.state.control.bindings.begin(), i.state.control.bindings.end(),
                                       [&](const Binding& b) { return b.id == *replaceBinding; }))
        return CommandResult::NotFound;
    if (!isValidBindingAction(action))
        return CommandResult::Invalid;
    ControlLearnStart start;
    start.action = action;
    start.label = label;
    Impl::ReplaceOnLearn replace;
    replace.generic = true;
    for (const auto& b : i.state.control.bindings)
        replace.known.push_back(b.id);
    if (replaceBinding)
        replace.oldBindings.push_back(*replaceBinding);
    const auto result = i.submit(std::move(start));
    if (result == CommandResult::Ok)
        i.replaceOnLearn = std::move(replace);
    return result;
}

CommandResult ProtocolRackSource::addBinding(const MidiSource& source, const ControlAction& action,
                                             const std::string& label)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddBinding))
        return CommandResult::Locked;
    if (!isValidMidiSource(source) || !isValidBindingAction(action))
        return CommandResult::Invalid;
    return i.submit(ControlBindingAdd{source, action, label});
}

CommandResult ProtocolRackSource::updateBinding(std::uint32_t bindingId, const std::optional<MidiSource>& source,
                                                const std::optional<ControlAction>& action,
                                                const std::optional<std::string>& label)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::UpdateBinding))
        return CommandResult::Locked;
    const auto it = std::find_if(i.state.control.bindings.begin(), i.state.control.bindings.end(),
                                 [&](const Binding& b) { return b.id == bindingId; });
    if (it == i.state.control.bindings.end())
        return CommandResult::NotFound;
    if ((source && !isValidMidiSource(*source)) || (action && !isValidBindingAction(*action)))
        return CommandResult::Invalid;
    if ((!source || *source == it->source) && (!action || *action == it->action) && (!label || *label == it->label))
        return CommandResult::NoChange;
    ControlBindingUpdate update;
    update.bindingId = bindingId;
    update.source = source;
    update.action = action;
    update.label = label;
    return i.submit(std::move(update));
}

CommandResult ProtocolRackSource::removeBinding(std::uint32_t bindingId)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    if (std::none_of(i.state.control.bindings.begin(), i.state.control.bindings.end(),
                     [&](const Binding& b) { return b.id == bindingId; }))
        return CommandResult::NotFound;
    return i.submit(ControlBindingRemove{bindingId});
}

// --- WS-260 (e5): módulos del motor ---
const EngineModules& ProtocolRackSource::engineModules() const
{
    return impl_->modules;
}

CommandResult ProtocolRackSource::sendExtensionCommand(std::string type, std::string jsonData,
                                                       std::function<void(const ExtensionReply&)> onReply)
{
    auto& i = *impl_;
    if (!i.connected || !isExtensionCommandType(type))
        return CommandResult::Invalid;
    if (jsonData.empty())
        jsonData = "{}";
    else
    {
        const auto document = nlohmann::json::parse(jsonData, nullptr, false);
        if (!document.is_object())
            return CommandResult::Invalid;
        jsonData = document.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace); // compacto
    }
    // El módulo es el prefijo del tipo (`<id>.<orden>`): debe estar entre los activos de esta conexión.
    bool active = false;
    {
        std::lock_guard lock(i.mailbox.mutex); // los módulos de la conexión viva, no los que update() ya consumió
        active = std::any_of(i.mailbox.liveModules.begin(), i.mailbox.liveModules.end(), [&](const std::string& id)
                             { return type.size() > id.size() + 1 && type.compare(0, id.size() + 1, id + ".") == 0; });
    }
    if (!active)
        return CommandResult::Unsupported;
    const auto ticket = i.nextTicket++;
    const auto result = i.submitTicketed(ExtensionCommand{std::move(type), std::move(jsonData)}, ticket);
    if (result == CommandResult::Ok)
        i.extensionReplies[ticket] = std::move(onReply); // después de encolar: la respuesta sólo sale en update()
    return result;
}
// --- fin WS-260 (e5) ---

CommandResult ProtocolRackSource::cancelLearn()
{
    impl_->replaceOnLearn.reset();
    return impl_->submit(ControlLearnCancel{});
}

CommandResult ProtocolRackSource::removeSnapshotBinding(SnapshotId id)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::RemoveBinding))
        return CommandResult::Locked;
    const auto* sn = findSnapshotConst(i.session(), id);
    if (sn == nullptr)
        return CommandResult::NotFound;
    std::vector<Command> commands;
    for (const auto bindingId : snapshotBindingIds(i.state.control, id))
        commands.push_back(ControlBindingRemove{bindingId});
    if (sn->trigger)
        commands.push_back(SnapshotSetTrigger{id, std::nullopt});
    if (commands.empty())
        return CommandResult::NoChange;
    return i.submit(std::move(commands));
}

// ---- Sesión (WS-039 c) ----------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::saveSession(const std::string& path)
{
    // No lo bloquea el modo SHOW: guardar no cambia el rack. Sin ruta, el motor guarda donde ya estaba la sesión (y
    // responde session.io si todavía no tiene archivo).
    return impl_->submit(SessionSave{path.empty() ? std::nullopt : std::optional<std::string>(path)});
}

// ---- Sesiones (WS-249 a)
// ----------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::newSession()
{
    // El motor también lo rechaza con SHOW (`show.locked`); aquí se evita el viaje.
    if (impl_->state.showMode)
        return CommandResult::Locked;
    // WS-348: el nombre de la sesión sin guardar sale en el idioma de la interfaz (un motor antiguo ignora el campo).
    return impl_->submit(SessionNew{i18n::tr("app.shell.session.untitled")});
}

CommandResult ProtocolRackSource::loadSession(const std::string& path)
{
    if (path.empty())
        return CommandResult::Invalid;
    if (impl_->state.showMode)
        return CommandResult::Locked;
    return impl_->submit(SessionLoad{path});
}

CommandResult ProtocolRackSource::saveSessionAs(const std::string& path)
{
    if (path.empty())
        return CommandResult::Invalid;
    return saveSession(path); // no lo bloquea el modo SHOW
}

CommandResult ProtocolRackSource::revertSession()
{
    if (impl_->state.showMode)
        return CommandResult::Locked;
    if (!impl_->state.sessionRecovered)
        return CommandResult::NoChange;
    return impl_->submit(SessionRevert{});
}

CommandResult ProtocolRackSource::removeRecentSession(const std::string& path)
{
    if (path.empty())
        return CommandResult::Invalid;
    const auto& recent = impl_->state.recentSessions;
    if (std::none_of(recent.begin(), recent.end(), [&](const RecentSession& r) { return r.path == path; }))
        return CommandResult::NoChange;
    return impl_->submit(SessionRecentRemove{path});
}

CommandResult ProtocolRackSource::clearRecentSessions()
{
    if (impl_->state.recentSessions.empty())
        return CommandResult::NoChange;
    return impl_->submit(SessionRecentClear{});
}

// ---- Informe de diagnóstico (WS-051 b) ------------------------------------------------------------------------------

CommandResult ProtocolRackSource::saveDiagnostics(const std::optional<std::string>& path)
{
    // Sólo lee y escribe un archivo: el modo SHOW no lo bloquea. La ruta explícita debe ser absoluta (lo valida el
    // motor).
    if (path && path->empty())
        return CommandResult::Invalid;
    DiagnosticsSave save;
    save.path = path;
    return impl_->submit(std::move(save));
}

CommandResult ProtocolRackSource::requestXrunLog(std::uint64_t sinceSeq)
{
    // Vale con el modo SHOW (no cambia el audio ni la sesión): el historial se lee con el panel de cortes abierto.
    return impl_->submit(AudioXrunLog{sinceSeq});
}

const CutsLog& ProtocolRackSource::cutsLog() const
{
    return impl_->cutsLogState;
}

CommandResult ProtocolRackSource::requestProcesses(int top, ProcessSort sort)
{
    // Vale con el modo SHOW (sólo lee, no cambia el audio ni la sesión). El motor acota `top` a 1-50. BacklineDSP sólo
    // informa: no existe orden alguna que cierre, suspenda o cambie la prioridad de un proceso.
    SystemProcesses command;
    command.top = std::clamp(top, 1, 50);
    command.sort = procs::sortKey(sort);
    return impl_->submit(std::move(command));
}

const ProcessesSnapshot& ProtocolRackSource::processes() const
{
    return impl_->processesState;
}

CommandResult ProtocolRackSource::diagnosticsReport()
{
    return impl_->submit(DiagnosticsReport{});
}

const DiagnosticsState& ProtocolRackSource::diagnostics() const
{
    return impl_->diagnosticsState;
}

// ---- Plantillas de canal (WS-083) -----------------------------------------------------------------------------------

CommandResult ProtocolRackSource::exportChain(ChannelId channel, const std::string& path, bool includeState)
{
    auto& i = *impl_;
    if (path.empty())
        return CommandResult::Invalid;
    if (findChannel(i.session(), channel) == nullptr)
        return CommandResult::NotFound;
    ChainExportRfx command;
    command.channelId = channel;
    command.path = path;
    command.includeState = includeState;
    const auto r = i.submit(std::move(command)); // sólo lee y escribe un archivo: SHOW no lo bloquea
    if (r == CommandResult::Ok)
        i.transferQueue.emplace_back(channel, path);
    return r;
}

CommandResult ProtocolRackSource::importChain(ChannelId channel, const std::string& path)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddPlugin)) // importar carga plugins: SHOW lo bloquea
        return CommandResult::Locked;
    if (path.empty())
        return CommandResult::Invalid;
    const auto* dst = findChannel(i.session(), channel);
    if (dst == nullptr)
        return CommandResult::NotFound;
    if (!dst->routing.empty() && classifyChannel(toStripDescription(*dst, i.session())) != ChannelShape::Linear)
        return CommandResult::Invalid;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if (view != i.state.channels.end() && !view->active)
        return CommandResult::LimitReached;
    const auto r = i.submit(ChainImportRfx{channel, path});
    if (r == CommandResult::Ok)
        i.transferQueue.emplace_back(channel, path);
    return r;
}

const ChainTransferResult& ProtocolRackSource::chainTransfer() const
{
    return impl_->chainTransferState;
}

CommandResult ProtocolRackSource::setLan(bool allow) // WS-037 (b)
{
    return impl_->submit(NetworkSet{allow});
}

// ---- Biblioteca de plugins (WS-039 c) -------------------------------------------------------------------------------

const std::vector<PluginDescription>& ProtocolRackSource::catalog() const
{
    return impl_->catalog;
}

const ScannerState& ProtocolRackSource::scanner() const
{
    return impl_->projected.scanner;
}

std::vector<BlacklistEntry> ProtocolRackSource::blacklist() const
{
    return impl_->blacklist;
}

CommandResult ProtocolRackSource::startScan(bool rescanAll)
{
    auto& i = *impl_;
    if (i.projected.scanner.running || i.scanStartPending)
        return CommandResult::NoChange;
    const auto result = i.submit(ScannerStart{{}, i.extraScanPaths, rescanAll});
    if (result == CommandResult::Ok)
        i.scanStartPending = true;
    return result;
}

void ProtocolRackSource::setExtraScanPaths(std::vector<std::string> paths)
{
    impl_->extraScanPaths = std::move(paths);
}

CommandResult ProtocolRackSource::cancelScan()
{
    auto& i = *impl_;
    if (!i.projected.scanner.running && !i.scanStartPending)
        return CommandResult::NoChange;
    return i.submit(ScannerCancel{});
}

CommandResult ProtocolRackSource::unblacklist(const std::string& path)
{
    auto& i = *impl_;
    if (path.empty())
        return CommandResult::Invalid;
    if (i.blacklistKnown &&
        std::none_of(i.blacklist.begin(), i.blacklist.end(), [&](const BlacklistEntry& e) { return e.path == path; }))
        return CommandResult::NotFound;
    return i.submit(ScannerUnblacklist{path});
}

CommandResult ProtocolRackSource::addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (plugin.uid.empty() || gapIndex < 0 || gapIndex > static_cast<int>(ch->chain.size()))
        return CommandResult::Invalid;
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if ((view != i.state.channels.end() && !view->active) ||
        !canAddOne(i.state.limits.pluginInstances, static_cast<int>(i.session().plugins.size())))
        return CommandResult::LimitReached;

    // Como el mock: un canal con routing que es una cadena vuelve a forma lineal antes de insertar; en un grafo el
    // plugin nuevo queda sin conectar (se conecta en la vista Cadena).
    std::vector<Command> commands;
    if (!ch->routing.empty() && classifyChannel(toStripDescription(*ch, i.session())) == ChannelShape::Linear)
        commands.emplace_back(RoutingToLinear{channel});
    PluginLoad load;
    load.channelId = channel;
    load.slot = gapIndex;
    load.ref = plugin;
    commands.emplace_back(std::move(load));
    return i.submit(std::move(commands));
}

CommandResult ProtocolRackSource::addPluginPlaced(ChannelId channel, const PluginRef& plugin, const PluginPlace& place)
{
    auto& i = *impl_;
    if (i.locked(RackCommand::AddPlugin))
        return CommandResult::Locked;
    const auto* ch = findChannel(i.session(), channel);
    if (ch == nullptr)
        return CommandResult::NotFound;
    if (plugin.uid.empty())
        return CommandResult::Invalid;
    if (place.kind != PluginPlace::Kind::BeforeFader)
    {
        // El ancla debe ser un plugin del canal (o, con `after`, la entrada o una unión del canal).
        const bool known =
            place.anchor.kind == EndpointKind::Plugin
                ? std::find(ch->chain.begin(), ch->chain.end(), PluginId{place.anchor.number}) != ch->chain.end()
                : (place.kind == PluginPlace::Kind::After && endpointExists(i.session(), *ch, place.anchor));
        if (!known)
            return CommandResult::NotFound;
    }
    const auto view = std::find_if(i.state.channels.begin(), i.state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if ((view != i.state.channels.end() && !view->active) ||
        !canAddOne(i.state.limits.pluginInstances, static_cast<int>(i.session().plugins.size())))
        return CommandResult::LimitReached;

    // Una sola orden: el motor normaliza el canal, coloca el plugin y crea la unión en un único cambio de grafo.
    PluginLoad load;
    load.channelId = channel;
    load.ref = plugin;
    if (place.kind != PluginPlace::Kind::BeforeFader)
        load.place = place;
    return i.submit(std::move(load));
}

void ProtocolRackSource::setLibraryListener(std::function<void()> listener)
{
    impl_->libraryListener = std::move(listener);
}

// ---- Miniaturas (WS-073) ------------------------------------------------------------------------------------------

CommandResult ProtocolRackSource::requestThumbnail(PluginId plugin, int maxWidth)
{
    auto& i = *impl_;
    if (findPluginConst(i.session(), plugin) == nullptr)
        return CommandResult::NotFound;
    PluginThumbnail command;
    command.nodeId = plugin;
    command.maxWidth = std::clamp(maxWidth, 32, 1280);
    const auto result = i.submit(command); // sólo lee: vale en SHOW
    if (result == CommandResult::Ok)
        i.thumbnailWidth[plugin.value] = command.maxWidth;
    return result;
}

std::shared_ptr<const ThumbnailPayload> ProtocolRackSource::thumbnailPayload(PluginId plugin) const
{
    const auto it = impl_->thumbnails.find(plugin.value);
    return it == impl_->thumbnails.end() ? nullptr : it->second;
}

// ---- Miniaturas de catálogo (WS-093) ------------------------------------------------------------------------------

std::uint64_t ProtocolRackSource::catalogThumbnailRevision(const PluginRef& plugin) const
{
    const auto it = impl_->catalogThumbRevisions.find(catalogThumbnailKey(plugin));
    return it == impl_->catalogThumbRevisions.end() ? 0 : it->second;
}

CommandResult ProtocolRackSource::requestCatalogThumbnail(const PluginRef& plugin, int maxWidth)
{
    auto& i = *impl_;
    const auto key = catalogThumbnailKey(plugin);
    if (i.catalogThumbRevisions.find(key) == i.catalogThumbRevisions.end())
        return CommandResult::NotFound; // el catálogo no publica miniatura de ese tipo
    PluginThumbnail command;
    command.ref = PluginRef{};
    command.ref->format = plugin.format;
    command.ref->uid = plugin.uid;
    command.maxWidth = std::clamp(maxWidth, 32, 1280);
    const auto result = i.submit(command); // sólo lee: vale en SHOW
    if (result == CommandResult::Ok)
        i.catalogThumbWidth[key] = command.maxWidth;
    return result;
}

std::shared_ptr<const ThumbnailPayload> ProtocolRackSource::catalogThumbnail(const PluginRef& plugin) const
{
    const auto it = impl_->catalogThumbPayloads.find(catalogThumbnailKey(plugin));
    return it == impl_->catalogThumbPayloads.end() ? nullptr : it->second;
}
} // namespace backlinedsp::ui
