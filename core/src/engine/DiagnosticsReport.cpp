// Informe de diagnóstico (WS-051 a): ver DiagnosticsReport.h.

#include "engine/DiagnosticsReport.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

/// Campo de un objeto, o null si falta (el informe nunca falla por un estado incompleto).
const json& get(const json& object, const char* key)
{
    static const json kNull;
    if (object.is_object())
        if (const auto it = object.find(key); it != object.end())
            return *it;
    return kNull;
}

double number(const json& value, double fallback = 0.0)
{
    return value.is_number() ? value.get<double>() : fallback;
}

double roundTo(double value, double scale)
{
    return std::round(value * scale) / scale;
}

std::size_t sizeOf(const json& value)
{
    return (value.is_array() || value.is_object()) ? value.size() : std::size_t{0};
}

/// Muestras a milisegundos con dos decimales; null si no se conoce la tasa.
json samplesToMs(double samples, double sampleRate)
{
    if (sampleRate <= 0.0)
        return nullptr;
    return roundTo(samples * 1000.0 / sampleRate, 100.0);
}

json deviceSummary(const json& audio)
{
    const auto& device = get(audio, "device");
    if (!device.is_object())
        return nullptr;
    return {{"method", get(device, "method")},
            {"inputs", sizeOf(get(device, "inputNames"))},
            {"outputs", sizeOf(get(device, "outputNames"))}};
}

json buildAudio(const json& audio)
{
    const double rate = number(get(audio, "sampleRate"));
    const double inLat = number(get(audio, "inputLatencySamples"));
    const double outLat = number(get(audio, "outputLatencySamples"));
    return {{"state", get(audio, "state")},
            {"backend", get(audio, "backend")},
            {"deviceName", get(audio, "deviceName")},
            {"inputDevice", get(audio, "inputDevice")},
            {"outputDevice", get(audio, "outputDevice")},
            {"sampleRate", get(audio, "sampleRate")},
            {"bufferSize", get(audio, "bufferSize")},
            {"effectiveBufferSize", get(audio, "effectiveBufferSize")},
            {"numInputs", get(audio, "numInputs")},
            {"numOutputs", get(audio, "numOutputs")},
            {"inputLatencySamples", get(audio, "inputLatencySamples")},
            {"outputLatencySamples", get(audio, "outputLatencySamples")},
            {"deviceLatencyMs", samplesToMs(inLat + outLat, rate)},
            {"openMs", get(audio, "openMs")},
            {"lastError", get(audio, "lastError")},
            {"device", deviceSummary(audio)}};
}

json buildPerformance(const json& audio, const json& recall, const json& xrunHistory, const json& xrunLost,
                      const json& xrunLogNotWritten)
{
    const auto& render = get(audio, "render");
    return {{"xruns", get(audio, "xruns")},           // WS-153: total, desglose, since y el último corte
            {"xrunLost", xrunLost},                   // WS-153 (QA): cortes que no llegaron al historial
            {"xrunLogNotWritten", xrunLogNotWritten}, // WS-153 (QA): líneas del registro que no llegaron al disco
            {"xrunHistory", xrunHistory},             // WS-153: las últimas entradas del historial
            {"cpuLoad", get(audio, "cpuLoad")},
            {"measuredPeriodMs", get(audio, "measuredPeriodMs")},
            {"driverXruns", get(audio, "driverXruns")},
            {"overruns", get(audio, "overruns")},
            {"callbackGaps", get(audio, "callbackGaps")},
            {"maxGapNs", get(audio, "maxGapNs")},             // WS-112: último segundo
            {"maxCallbackNs", get(audio, "maxCallbackNs")},   // WS-112: último segundo
            {"peakGapNs", get(audio, "peakGapNs")},           // WS-112: desde la apertura o audio.resetXruns
            {"peakCallbackNs", get(audio, "peakCallbackNs")}, // WS-112
            {"nonFiniteOutputs", get(render, "nonFiniteOutputs")},
            {"oversizeBlocks", get(render, "oversizeBlocks")},
            {"recallRetries", get(render, "recallRetries")},
            {"graphGeneration", get(render, "graphGeneration")},
            {"recall", recall}}; // WS-112: parámetros enviados y ahorrados por el recall por diferencias
}

json buildLatency(const json& state, double sampleRate)
{
    json channels = json::array();
    const auto& all = get(state, "channels");
    for (const auto& id : get(state, "channelOrder"))
    {
        if (!id.is_string())
            continue;
        const auto& channel = get(all, id.get_ref<const std::string&>().c_str());
        channels.push_back({{"id", id},
                            {"name", get(channel, "name")},
                            {"kind", get(channel, "kind")},
                            {"shape", get(channel, "shape")},
                            {"active", get(channel, "active")},
                            {"latencySamples", get(channel, "latencySamples")},
                            {"latencyMs", samplesToMs(number(get(channel, "latencySamples")), sampleRate)},
                            {"compensationSamples", get(channel, "compensationSamples")}});
    }
    const auto& latency = get(state, "latency");
    json delays = json::array();
    if (get(latency, "delays").is_array())
        for (const auto& delay : get(latency, "delays"))
            delays.push_back(delay);
    return {{"maxOutputSamples", get(latency, "maxOutputSamples")},
            {"maxOutputMs", samplesToMs(number(get(latency, "maxOutputSamples")), sampleRate)},
            {"generation", get(latency, "generation")},
            {"budgetMs", get(get(state, "session"), "latencyBudgetMs")},
            {"channels", std::move(channels)},
            {"delays", std::move(delays)}};
}

json pluginEntry(const std::string& id, const json& plugin, const json& channelId, double sampleRate)
{
    const auto& ref = get(plugin, "ref");
    return {{"id", id},
            {"channel", channelId},
            {"label", get(plugin, "label")},
            {"format", get(ref, "format")},
            {"name", get(ref, "name")},
            {"vendor", get(ref, "vendor")},
            {"version", get(ref, "version")},
            {"latencySamples", get(plugin, "latencySamples")},
            {"latencyMs", samplesToMs(number(get(plugin, "latencySamples")), sampleRate)},
            {"instance", get(plugin, "instance")},
            {"bypass", get(plugin, "bypass")},
            {"missing", get(plugin, "missing")},
            {"active", get(plugin, "active")}};
}

/// Plugins en el orden de los canales y su cadena; los que no están en ninguna cadena (nodos de un grafo) al final.
json buildPlugins(const json& state, double sampleRate)
{
    json out = json::array();
    const auto& plugins = get(state, "plugins");
    std::vector<std::string> seen;
    for (const auto& channelId : get(state, "channelOrder"))
    {
        if (!channelId.is_string())
            continue;
        const auto& channel = get(get(state, "channels"), channelId.get_ref<const std::string&>().c_str());
        for (const auto& pluginId : get(channel, "chain"))
        {
            if (!pluginId.is_string())
                continue;
            const auto& key = pluginId.get_ref<const std::string&>();
            if (!plugins.contains(key) || std::find(seen.begin(), seen.end(), key) != seen.end())
                continue;
            seen.push_back(key);
            out.push_back(pluginEntry(key, plugins.at(key), channelId, sampleRate));
        }
    }
    if (plugins.is_object())
        for (const auto& [key, plugin] : plugins.items())
            if (std::find(seen.begin(), seen.end(), key) == seen.end())
                out.push_back(pluginEntry(key, plugin, nullptr, sampleRate));
    return out;
}

json buildNotices(const DiagnosticsHost& host)
{
    json out = json::array();
    for (const auto& notice : host.notices)
    {
        json entry = {{"atMs", notice.atMs},
                      {"source", notice.source},
                      {"level", notice.level},
                      {"code", notice.code},
                      {"message", notice.message}};
        if (!notice.reason.empty()) // WS-252: sólo los avisos que lo llevan
            entry["reason"] = notice.reason;
        if (notice.nodeId.isValid()) // WS-257: el sujeto, que ya no sale en el texto
            entry["nodeId"] = toString(notice.nodeId);
        if (notice.channelId.isValid())
            entry["channelId"] = toString(notice.channelId);
        out.push_back(std::move(entry));
    }
    return out;
}

// --- Markdown ------------------------------------------------------------------------------------------------------

/// Texto de una celda: sin barras ni saltos de línea que rompan la tabla; "—" si no hay valor.
std::string cell(const json& value)
{
    std::string text;
    if (value.is_null())
        return "—";
    if (value.is_array()) // listas de textos o números: separados por comas
    {
        for (const auto& item : value)
            text += (text.empty() ? "" : ", ") + cell(item);
        if (text.empty())
            return "—";
        return text;
    }
    if (value.is_string())
        text = value.get<std::string>();
    else if (value.is_boolean())
        text = value.get<bool>() ? "sí" : "no";
    else if (value.is_number_integer())
        text = std::to_string(value.get<std::int64_t>());
    else if (value.is_number())
    {
        std::ostringstream stream;
        stream << value.get<double>();
        text = stream.str();
    }
    else
        text = value.dump();
    std::string clean;
    for (const char c : text)
    {
        if (c == '|')
            clean += "\\|";
        else if (c == '\n' || c == '\r')
            clean += ' ';
        else
            clean += c;
    }
    return clean.empty() ? "—" : clean;
}

std::string cellWithUnit(const json& value, const char* unit)
{
    return value.is_null() ? std::string("—") : cell(value) + " " + unit;
}

/// WS-112: "12 (0)": recalls y, entre paréntesis, los que fueron completos; "—" sin audio real.
std::string recallCell(const json& recall)
{
    if (!recall.is_object())
        return "—";
    return cell(get(recall, "recalls")) + " (" + cell(get(recall, "fullRecalls")) + ")";
}

/// WS-112: nanosegundos como milisegundos con tres decimales ("1,333 ms" se escribe "1.333 ms"); "—" si no hay valor.
std::string nanosAsMs(const json& value)
{
    if (!value.is_number())
        return "—";
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(3);
    stream << value.get<double>() / 1.0e6 << " ms";
    return stream.str();
}

class Markdown
{
public:
    void heading(const std::string& text)
    {
        out_ << "\n## " << text << "\n\n";
    }
    void line(const std::string& text)
    {
        out_ << text << "\n";
    }
    void blank()
    {
        out_ << "\n";
    }
    /// Tabla de dos columnas Campo | Valor.
    void keyValues(const std::vector<std::pair<std::string, std::string>>& rows)
    {
        out_ << "| Campo | Valor |\n|---|---|\n";
        for (const auto& [key, value] : rows)
            out_ << "| " << key << " | " << value << " |\n";
    }
    void table(const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows)
    {
        out_ << "|";
        for (const auto& h : header)
            out_ << " " << h << " |";
        out_ << "\n|";
        for (std::size_t i = 0; i < header.size(); ++i)
            out_ << "---|";
        out_ << "\n";
        for (const auto& row : rows)
        {
            out_ << "|";
            for (const auto& value : row)
                out_ << " " << value << " |";
            out_ << "\n";
        }
    }
    std::string str() const
    {
        return out_.str();
    }

private:
    std::ostringstream out_;
};

std::string seconds(const json& ms)
{
    return std::to_string(static_cast<long long>(number(ms) / 1000.0)) + " s";
}

void renderAppAndSystem(Markdown& md, const json& r)
{
    const auto& app = get(r, "app");
    md.heading("1. Aplicación y motor");
    md.keyValues({{"Producto", cell(get(app, "product"))},
                  {"Versión", cell(get(app, "version"))},
                  {"Protocolo", cell(get(app, "protocolVersion"))},
                  {"Motor en marcha", seconds(get(app, "uptimeMs"))},
                  {"Modo SHOW", cell(get(app, "showLocked"))},
                  {"Pánico", cell(get(app, "panic"))}});
    const auto& system = get(r, "system");
    md.heading("2. Sistema");
    md.keyValues({{"Sistema operativo", cell(get(system, "os"))},
                  {"CPU", cell(get(system, "cpu"))},
                  {"Núcleos", cell(get(system, "cores"))},
                  {"Memoria", cellWithUnit(get(system, "memoryMb"), "MB")},
                  {"Equipo", cell(get(system, "hostName"))}});
}

/// WS-153: cortes de audio clasificados, desde cuándo cuentan y las últimas entradas del historial.
void renderXruns(Markdown& md, const json& p)
{
    const auto& x = get(p, "xruns");
    const auto& since = get(x, "since");
    md.blank();
    md.line("**Cortes de audio** (los de arranque y las interrupciones no cuentan en el total):");
    md.blank();
    md.keyValues(
        {{"Total", cell(get(x, "total"))},
         {"Sobrecargas del proceso", cell(get(x, "overload"))},
         {"Llamadas tardías del sistema", cell(get(x, "late"))},
         {"Avisados por el driver", cell(get(x, "driver"))},
         {"Al arrancar (no cuentan)", cell(get(x, "startup"))},
         {"Interrupciones de más de 1 s (no cuentan)", cell(get(x, "interruptions"))},
         {"Perdidos sin llegar al historial (cola llena, tope o reapertura)", cell(get(p, "xrunLost"))},
         {"Líneas del registro no escritas en disco", cell(get(p, "xrunLogNotWritten"))},
         {"Cuentan desde", since.is_object() ? cell(get(since, "wallTime")) + " (" + cell(get(since, "reason")) + ")"
                                             : std::string("—")}});
    const auto& history = get(p, "xrunHistory");
    if (!history.is_array() || history.empty())
    {
        md.line("Historial de cortes: vacío.");
        return;
    }
    md.blank();
    md.line("Últimas " + std::to_string(history.size()) +
            " entradas del historial (cortes y marcas), de la más antigua a la más reciente:");
    md.blank();
    std::vector<std::vector<std::string>> rows;
    for (const auto& e : history)
    {
        const bool isCut = get(e, "type") == "cut";
        std::string detail;
        if (isCut)
            detail = cell(get(e, "source")) + ", " + cell(get(e, "valueMs")) + " ms con periodo " +
                     cell(get(e, "periodMs")) + " ms, " + cell(get(e, "msSinceStreamStart")) +
                     " ms tras arrancar, driver " + cell(get(e, "driverXruns"));
        else if (get(e, "type") == "deviceOpened")
            detail = cell(get(e, "backend")) + " / " + cell(get(e, "device")) + ", " + cell(get(e, "sampleRate")) +
                     " Hz, " + cell(get(e, "bufferSize")) + " muestras";
        else
            detail = cell(get(e, "reason"));
        rows.push_back({cell(get(e, "seq")), cell(get(e, "wallTime")), cell(get(e, "type")),
                        isCut ? cell(get(e, "kind")) : std::string("—"), detail});
    }
    md.table({"#", "Hora", "Tipo", "Clase", "Detalle"}, rows);
}

void renderAudio(Markdown& md, const json& r)
{
    const auto& a = get(r, "audio");
    md.heading("3. Dispositivo de audio");
    md.keyValues({{"Estado", cell(get(a, "state"))},
                  {"Backend", cell(get(a, "backend"))},
                  {"Dispositivo", cell(get(a, "deviceName"))},
                  {"Entrada", cell(get(a, "inputDevice"))},
                  {"Salida", cell(get(a, "outputDevice"))},
                  {"Tasa", cellWithUnit(get(a, "sampleRate"), "Hz")},
                  {"Buffer pedido", cellWithUnit(get(a, "bufferSize"), "muestras")},
                  {"Buffer efectivo", cellWithUnit(get(a, "effectiveBufferSize"), "muestras")},
                  {"Canales de entrada", cell(get(a, "numInputs"))},
                  {"Canales de salida", cell(get(a, "numOutputs"))},
                  {"Latencia de entrada", cellWithUnit(get(a, "inputLatencySamples"), "muestras")},
                  {"Latencia de salida", cellWithUnit(get(a, "outputLatencySamples"), "muestras")},
                  {"Latencia del dispositivo (entrada + salida)", cellWithUnit(get(a, "deviceLatencyMs"), "ms")},
                  {"Última apertura (openMs)", cellWithUnit(get(a, "openMs"), "ms")},
                  {"Método de apertura", cell(get(get(a, "device"), "method"))},
                  {"Último error", cell(get(a, "lastError"))}});

    const auto& p = get(r, "performance");
    const auto cpu = get(p, "cpuLoad");
    md.heading("4. Rendimiento: CPU y xruns");
    md.keyValues({{"Carga de CPU", cpu.is_number() ? cell(roundTo(number(cpu) * 100.0, 10.0)) + " %" : "—"},
                  {"Periodo medido", cellWithUnit(get(p, "measuredPeriodMs"), "ms")},
                  {"Xruns del driver", cell(get(p, "driverXruns"))},
                  {"Overruns", cell(get(p, "overruns"))},
                  {"Saltos de callback", cell(get(p, "callbackGaps"))},
                  {"Peor hueco entre callbacks (último segundo)", nanosAsMs(get(p, "maxGapNs"))},
                  {"Callback más largo (último segundo)", nanosAsMs(get(p, "maxCallbackNs"))},
                  {"Peor hueco desde la apertura o el reinicio de contadores", nanosAsMs(get(p, "peakGapNs"))},
                  {"Callback más largo desde la apertura o el reinicio", nanosAsMs(get(p, "peakCallbackNs"))},
                  {"Salidas no finitas", cell(get(p, "nonFiniteOutputs"))},
                  {"Bloques sobredimensionados", cell(get(p, "oversizeBlocks"))},
                  {"Reintentos de recall", cell(get(p, "recallRetries"))},
                  {"Recalls (completos por otro en vuelo)", recallCell(get(p, "recall"))},
                  {"Parámetros enviados / ahorrados por los recalls",
                   cell(get(get(p, "recall"), "paramsSent")) + " / " + cell(get(get(p, "recall"), "paramsSkipped"))},
                  {"Generación del grafo", cell(get(p, "graphGeneration"))}});
    renderXruns(md, p);
}

void renderLatency(Markdown& md, const json& r)
{
    const auto& l = get(r, "latency");
    md.heading("5. Latencia por canal y ruta");
    md.line("Máxima de salida: " + cell(get(l, "maxOutputSamples")) + " muestras (" + cell(get(l, "maxOutputMs")) +
            " ms). Presupuesto de la sesión: " +
            (number(get(l, "budgetMs")) > 0.0 ? cell(get(l, "budgetMs")) + " ms" : std::string("sin presupuesto")) +
            ".");
    md.blank();
    std::vector<std::vector<std::string>> rows;
    for (const auto& c : get(l, "channels"))
        rows.push_back({cell(get(c, "id")), cell(get(c, "name")), cell(get(c, "kind")), cell(get(c, "shape")),
                        cell(get(c, "latencySamples")), cell(get(c, "latencyMs")),
                        cell(get(c, "compensationSamples"))});
    if (rows.empty())
        md.line("(sin canales)");
    else
        md.table(
            {"Canal", "Nombre", "Tipo", "Forma", "Latencia (muestras)", "Latencia (ms)", "Compensación (muestras)"},
            rows);
    const auto& delays = get(l, "delays");
    if (delays.is_array() && !delays.empty())
    {
        md.blank();
        md.line("Retardos de compensación (PDC) por conexión:");
        md.blank();
        std::vector<std::vector<std::string>> delayRows;
        for (const auto& d : delays)
            delayRows.push_back(
                {cell(get(d, "from")), cell(get(d, "to")), cell(get(d, "port")), cell(get(d, "samples"))});
        md.table({"Desde", "Hasta", "Puerto", "Retardo (muestras)"}, delayRows);
    }
}

void renderPlugins(Markdown& md, const json& r)
{
    md.heading("6. Plugins cargados");
    std::vector<std::vector<std::string>> rows;
    for (const auto& p : get(r, "plugins"))
        rows.push_back({cell(get(p, "id")), cell(get(p, "channel")), cell(get(p, "format")), cell(get(p, "name")),
                        cell(get(p, "version")), cell(get(p, "latencySamples")), cell(get(p, "instance")),
                        cell(get(p, "bypass")), cell(get(p, "missing"))});
    if (rows.empty())
        md.line("(ningún plugin cargado)");
    else
        md.table({"Id", "Canal", "Formato", "Nombre", "Versión", "Latencia (muestras)", "Instancia", "Bypass", "Falta"},
                 rows);
}

void renderScanner(Markdown& md, const json& r)
{
    const auto& s = get(r, "scanner");
    md.heading("7. Escáner de plugins y lista negra");
    const auto& last = get(s, "lastSummary");
    if (!last.is_object())
        md.line("Aún no hubo ningún escaneo en esta ejecución.");
    else
    {
        md.line("Último escaneo: " + cell(get(last, "found")) + " plugins, " + cell(get(last, "fromCache")) +
                " desde la caché, cancelado: " + cell(get(last, "cancelled")) + ".");
        md.blank();
        std::vector<std::vector<std::string>> failures;
        for (const auto& f : get(last, "failures"))
            failures.push_back({cell(get(f, "file")), cell(get(f, "reason"))});
        if (failures.empty())
            md.line("Sin fallos en el último escaneo.");
        else
            md.table({"Archivo con fallo", "Motivo"}, failures);
    }
    md.blank();
    std::vector<std::vector<std::string>> blacklist;
    for (const auto& b : get(s, "blacklist"))
        blacklist.push_back({cell(get(b, "path")), cell(get(b, "reason")), cell(get(b, "when"))});
    if (blacklist.empty())
        md.line("Lista negra vacía.");
    else
        md.table({"Lista negra", "Motivo", "Cuándo"}, blacklist);
}

void renderNotices(Markdown& md, const json& r)
{
    md.heading("8. Avisos y errores recientes");
    const auto& notices = get(r, "notices");
    if (!notices.is_array())
    {
        md.line("(omitidos a petición)");
        return;
    }
    if (notices.empty())
    {
        md.line("Ningún aviso ni error desde que arrancó el motor.");
        return;
    }
    md.line("Los últimos " + std::to_string(notices.size()) +
            ", del más antiguo al más reciente. La columna t son segundos desde que arrancó el motor.");
    md.blank();
    std::vector<std::vector<std::string>> rows;
    for (const auto& n : notices)
    {
        std::string message = cell(get(n, "message"));
        if (n.contains("reason")) // WS-252: el motivo del aviso (`solo.cleared`: listenChanged…)
            message += " (motivo: " + cell(get(n, "reason")) + ")";
        if (n.contains("nodeId")) // WS-257: el plugin o el canal del aviso: «(pl3)»
            message += " (" + cell(get(n, "nodeId")) + ")";
        if (n.contains("channelId"))
            message += " (" + cell(get(n, "channelId")) + ")";
        rows.push_back({cell(roundTo(number(get(n, "atMs")) / 1000.0, 10.0)), cell(get(n, "level")),
                        cell(get(n, "source")), cell(get(n, "code")), message});
    }
    md.table({"t (s)", "Nivel", "Origen", "Código", "Mensaje"}, rows);
}

void renderControlNetworkSession(Markdown& md, const json& r)
{
    const auto& c = get(r, "control");
    md.heading("9. Control MIDI y OSC");
    const auto& last = get(c, "lastMessage");
    const std::string lastText = last.is_object()
                                     ? cell(get(last, "kind")) + " canal " + cell(get(last, "channel")) + " n.º " +
                                           cell(get(last, "number")) + " valor " + cell(get(last, "value"))
                                     : std::string("—");
    md.keyValues({{"Dispositivo MIDI de la sesión", cell(get(c, "midiDevice"))},
                  {"MIDI abierto", cell(get(c, "midiOpen"))},
                  {"Bindings", cell(get(c, "bindings"))},
                  {"Último mensaje MIDI", lastText},
                  {"Mensajes descartados", cell(get(c, "dropped"))},
                  {"OSC abierto", cell(get(c, "oscOpen"))},
                  {"Puerto OSC", cell(get(c, "oscPort"))},
                  {"Último error", cell(get(c, "lastError"))}});

    const auto& n = get(r, "network");
    md.heading("10. Red");
    md.keyValues({{"Escucha en la LAN", cell(get(n, "lan"))},
                  {"Puerto", cell(get(n, "port"))},
                  {"Direcciones", sizeOf(get(n, "addresses")) == 0 ? std::string("—") : cell(get(n, "addresses"))}});
    const auto& queue = get(n, "commandQueue"); // WS-112
    if (queue.is_object())
    {
        md.blank();
        md.line("Cola de órdenes hacia el hilo principal:");
        md.blank();
        md.keyValues(
            {{"Pendientes ahora", cell(get(queue, "pending"))},
             {"Máximo de pendientes", cell(get(queue, "peakPending"))},
             {"Tope por cliente / total", cell(get(queue, "limitPerClient")) + " / " + cell(get(queue, "limit"))},
             {"Rechazadas por el tope de un cliente", cell(get(queue, "rejectedClient"))},
             {"Rechazadas por el tope total", cell(get(queue, "rejectedEngine"))},
             {"Mayor espera en la cola", cellWithUnit(get(queue, "maxWaitMs"), "ms")},
             {"Despachadas", cell(get(queue, "dispatched"))},
             {"Latidos contestados con el motor ocupado", cell(get(queue, "busyPongs"))}});
    }
    std::vector<std::vector<std::string>> clients;
    for (const auto& client : get(n, "clients"))
        clients.push_back({cell(get(client, "kind")), cell(get(client, "name"))});
    md.blank();
    if (clients.empty())
        md.line("Sin clientes conectados.");
    else
        md.table({"Cliente", "Nombre"}, clients);

    const auto& s = get(r, "session");
    md.heading("11. Sesión");
    md.keyValues({{"Nombre", cell(get(s, "name"))},
                  {"Id", cell(get(s, "id"))},
                  {"Ruta", get(s, "path").is_null() ? std::string("sin guardar") : cell(get(s, "path"))},
                  {"Tamaño del archivo", cellWithUnit(get(s, "sizeBytes"), "bytes")},
                  {"Cambios sin guardar", cell(get(s, "dirty"))},
                  {"Solo lectura", cell(get(s, "readOnly"))},
                  {"Canales", cell(get(s, "channels"))},
                  {"Plugins", cell(get(s, "plugins"))},
                  {"Snapshots", cell(get(s, "snapshots"))},
                  {"Carpeta de datos", cell(get(s, "dataDirectory"))}});
}
} // namespace

json buildDiagnosticsReport(const json& state, const DiagnosticsHost& host, bool includeNotices)
{
    const auto& engine = get(state, "engine");
    const auto& audio = get(engine, "audio");
    const double sampleRate = number(get(audio, "sampleRate"));
    const auto& control = get(state, "control");
    const auto& controlMap = get(control, "map");
    const auto& session = get(state, "session");
    const auto& network = get(state, "network");

    json clients = json::array();
    for (const auto& client : get(state, "clients"))
        clients.push_back({{"kind", get(client, "kind")}, {"name", get(client, "name")}});

    json report = json::object();
    report["schemaVersion"] = 1;
    report["generatedAt"] = host.generatedAt;
    report["generator"] = "BacklineDSP " + host.appVersion;
    report["app"] = {{"product", host.product},
                     {"version", host.appVersion},
                     {"protocolVersion", host.protocolVersion},
                     {"uptimeMs", host.engineUptimeMs},
                     {"showLocked", get(engine, "showLocked")},
                     {"panic", get(get(engine, "panic"), "on")}};
    report["system"] = {{"os", host.os},
                        {"cpu", host.cpu},
                        {"cores", host.cpuCores},
                        {"memoryMb", host.memoryMb},
                        {"hostName", host.hostName}};
    report["audio"] = buildAudio(audio);
    report["performance"] =
        buildPerformance(audio, host.recall, host.xrunHistory, host.xrunLost, host.xrunLogNotWritten);
    report["latency"] = buildLatency(state, sampleRate);
    report["plugins"] = buildPlugins(state, sampleRate);
    report["scanner"] = {{"running", get(get(state, "scanner"), "running")},
                         {"lastSummary", get(get(state, "scanner"), "lastSummary")},
                         {"blacklist", host.blacklist}};
    report["notices"] = includeNotices ? buildNotices(host) : json(nullptr);
    report["control"] = {{"midiDevice", get(controlMap, "midiDevice")},
                         {"midiOpen", get(control, "midiOpen")},
                         {"bindings", sizeOf(get(controlMap, "bindingOrder"))},
                         {"lastMessage", get(control, "lastMessage")},
                         {"dropped", get(control, "dropped")},
                         {"oscOpen", get(control, "oscOpen")},
                         {"oscPort", get(control, "oscPort")},
                         {"lastError", get(control, "lastError")}};
    report["network"] = {{"lan", get(network, "lan")},
                         {"port", get(network, "port")},
                         {"addresses", get(network, "addresses")},
                         {"clients", std::move(clients)},
                         {"commandQueue", host.commandQueue}}; // WS-112
    report["session"] = {{"name", get(session, "name")},
                         {"id", get(session, "id")},
                         {"path", get(session, "path")},
                         {"sizeBytes", host.sessionBytes ? json(*host.sessionBytes) : json(nullptr)},
                         {"dirty", get(session, "dirty")},
                         {"readOnly", get(session, "readOnly")},
                         {"channels", sizeOf(get(state, "channelOrder"))},
                         {"plugins", sizeOf(get(state, "plugins"))},
                         {"snapshots", sizeOf(get(state, "snapshotOrder"))},
                         {"latencyBudgetMs", get(session, "latencyBudgetMs")},
                         {"dataDirectory", host.dataDirectory}};
    return report;
}

std::string renderDiagnosticsMarkdown(const json& report)
{
    Markdown md;
    md.line("# Informe de diagnóstico de BacklineDSP");
    md.blank();
    md.line("Versión " + cell(get(get(report, "app"), "version")) + " · generado el " +
            cell(get(report, "generatedAt")) + " (UTC) · esquema " + cell(get(report, "schemaVersion")));
    md.blank();
    md.line("> Contiene el nombre del equipo y rutas locales. Revísalo antes de compartirlo.");
    renderAppAndSystem(md, report);
    renderAudio(md, report);
    renderLatency(md, report);
    renderPlugins(md, report);
    renderScanner(md, report);
    renderNotices(md, report);
    renderControlNetworkSession(md, report);
    md.blank();
    md.line("---");
    md.line("Generado por " + cell(get(report, "generator")));
    return md.str();
}
} // namespace backlinedsp
