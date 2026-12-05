#pragma once

// Informe de diagnóstico (WS-051 a): compone, en main, un JSON estructurado (`schemaVersion` 1) a partir del documento
// de estado y de los datos del anfitrión que no están en él, y lo pinta como Markdown legible. Son funciones puras:
// no tocan disco ni el motor, así que se prueban sin él. No es API pública: vive en core/src.

#include "backlinedsp/Ids.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Una entrada del anillo de avisos y errores recientes. @thread main
struct DiagnosticsNotice
{
    std::uint64_t atMs = 0; ///< reloj del motor (el de `pong.clockMs`)
    std::string source;     ///< "notice" (aviso enviado a los clientes) o "command" (comando rechazado)
    std::string level;      ///< "info" | "warning" | "error"
    std::string code;
    std::string message;
    std::string reason;  ///< WS-252 (condición 9): motivo del aviso si lo lleva (`solo.cleared`, `listen.unavailable`)
    PluginId nodeId;     ///< WS-257: plugin del que habla el aviso (sin asignar = ninguno); el texto ya no lleva `plN`
    ChannelId channelId; ///< WS-257: canal del que habla el aviso (sin asignar = ninguno)
};

/// Lo que el informe necesita y no está en el documento de estado. @thread main
struct DiagnosticsHost
{
    std::string product;
    std::string appVersion;
    std::string protocolVersion; ///< "1.0"
    std::string generatedAt;     ///< ISO 8601 UTC
    std::string os;
    std::string cpu;
    int cpuCores = 0;
    std::int64_t memoryMb = 0;
    std::string hostName;
    std::string dataDirectory;
    std::uint64_t engineUptimeMs = 0;
    std::optional<std::uint64_t> sessionBytes;          ///< tamaño del archivo de la sesión; nullopt = sin guardar
    nlohmann::json blacklist = nlohmann::json::array(); ///< [{path, reason, when}]
    std::vector<DiagnosticsNotice> notices;             ///< de más antiguo a más reciente
    /// WS-112: cola de órdenes red -> main (ProtocolServer::commandQueueStats); null = sin servidor
    nlohmann::json commandQueue;
    /// WS-112: recall por diferencias (AudioHost::recallStats); null = sin audio real
    nlohmann::json recall;
    /// WS-153: las entradas más recientes del historial de cortes (xrunEntryJson, de más antigua a más reciente);
    /// null = sin audio real
    nlohmann::json xrunHistory;
    /// WS-153 (QA): cortes que no llegaron al historial (AudioHost::xrunLostEvents); null = sin audio real
    nlohmann::json xrunLost;
    /// WS-153 (QA): líneas del registro de cortes no escritas en disco (AudioHost::xrunLogLinesNotWritten); null = sin
    /// audio real
    nlohmann::json xrunLogNotWritten;
};

/// WS-153: entradas del historial de cortes que van en el informe. @thread any
inline constexpr std::size_t kDiagnosticsXrunEntries = 20;

/// Informe estructurado. Con `includeNotices` false, `notices` es null. @thread main @owner devuelve una copia
/// @blocking no (CPU)
nlohmann::json buildDiagnosticsReport(const nlohmann::json& state, const DiagnosticsHost& host, bool includeNotices);

/// El mismo informe en Markdown, con las secciones en el orden de WS-051 y la línea final "Generado por BacklineDSP
/// <versión>". @thread main @owner devuelve una copia @blocking no (CPU)
std::string renderDiagnosticsMarkdown(const nlohmann::json& report);
} // namespace backlinedsp
