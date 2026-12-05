// Migración de la carpeta de datos de Workstage a la de BacklineDSP (WS-230 parte b). Ver DataMigration.h.

#include "backlinedsp/protocol/DataMigration.h"

#include "protocol/Env.h"
#include "session/AtomicFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>

namespace backlinedsp
{
namespace
{
namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr const char* kRecordFile = "migration.json";

std::string nowIso()
{
    const auto now = std::time(nullptr);
    std::tm parts{};
#if defined(_WIN32)
    localtime_s(&parts, &now);
#else
    localtime_r(&now, &parts);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S", &parts);
    return buffer;
}

/// Ruta como texto UTF-8 con `/` (el registro se lee desde cualquier sistema).
std::string utf8(const fs::path& path)
{
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

std::string relativeText(const fs::path& base, const fs::path& file)
{
    std::error_code ec;
    return utf8(fs::relative(file, base, ec));
}

/// Mismo tamaño y mismos bytes. Para decidir si el origen de una copia ya se puede borrar.
bool sameContent(const fs::path& a, const fs::path& b)
{
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec)
        return false;
    std::ifstream in1(a, std::ios::binary);
    std::ifstream in2(b, std::ios::binary);
    if (!in1 || !in2)
        return false;
    char buf1[16384];
    char buf2[16384];
    while (in1)
    {
        in1.read(buf1, sizeof buf1);
        in2.read(buf2, sizeof buf2);
        if (in1.gcount() != in2.gcount() || !std::equal(buf1, buf1 + in1.gcount(), buf2))
            return false;
    }
    return true;
}

/// Mueve un archivo: rename; si falla (otro volumen, archivo en uso) copia, verifica y sólo entonces borra el origen.
/// El destino nunca se pisa. true si el archivo quedó en `to` y ya no está en `from`.
bool moveFile(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec)
        return true;
    ec.clear();
    if (!fs::copy_file(from, to, fs::copy_options::none, ec) || ec)
        return false;
    if (!sameContent(from, to))
    {
        fs::remove(to, ec); // la copia que acabamos de crear nosotros, no un archivo del usuario
        return false;
    }
    fs::remove(from, ec);
    return !ec;
}

json recordToJson(const DataMigrationResult& result, bool announced)
{
    json pending = json::array();
    for (const auto& item : result.pending)
        pending.push_back(item);
    return {{"status", toString(result.status)}, {"from", utf8(result.from)}, {"to", utf8(result.to)}, {"at", nowIso()},
            {"files", result.movedFiles},        {"pending", pending},        {"announced", announced}};
}

void writeRecord(const DataMigrationResult& result)
{
    std::error_code ec;
    fs::create_directories(result.to, ec);
    session_detail::writeFileAtomic(result.to / kRecordFile, recordToJson(result, false).dump(2) + "\n", false);
}

/// Archivos (no carpetas) bajo `root`, y las carpetas, en orden de recorrido.
void listTree(const fs::path& root, std::vector<fs::path>& dirs, std::vector<fs::path>& files)
{
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (it->is_directory(entryEc))
            dirs.push_back(it->path());
        else
            files.push_back(it->path());
    }
}

/// Mezcla `legacy` dentro de `current` archivo a archivo (ver DataMigration.h).
void mergeInto(const fs::path& legacy, const fs::path& current, DataMigrationResult& result)
{
    std::error_code ec;
    fs::create_directories(current, ec);
    // Registro «en curso» ANTES de mover nada: si el proceso muere a medias, el siguiente arranque reintenta.
    DataMigrationResult marker = result;
    marker.status = DataMigrationStatus::Partial;
    marker.pending = {"(migración en curso)"};
    writeRecord(marker);

    std::vector<fs::path> dirs;
    std::vector<fs::path> files;
    listTree(legacy, dirs, files);
    for (const auto& dir : dirs)
    {
        std::error_code dirEc;
        fs::create_directories(current / fs::relative(dir, legacy), dirEc);
    }
    for (const auto& file : files)
    {
        const auto relative = fs::relative(file, legacy);
        const auto target = current / relative;
        std::error_code existsEc;
        if (fs::exists(target, existsEc))
        {
            result.keptInOrigin.push_back(relativeText(legacy, file));
            continue;
        }
        if (moveFile(file, target))
            ++result.movedFiles;
        else
            result.pending.push_back(relativeText(legacy, file));
    }
    // Carpetas antiguas vacías, de dentro afuera (fs::remove no borra carpetas con contenido).
    std::sort(dirs.begin(), dirs.end(),
              [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
    for (const auto& dir : dirs)
    {
        std::error_code removeEc;
        fs::remove(dir, removeEc);
    }
    std::error_code removeEc;
    fs::remove(legacy, removeEc);
    result.status = result.pending.empty() ? DataMigrationStatus::Moved : DataMigrationStatus::Partial;
    if (!result.pending.empty())
        result.detail = std::to_string(result.pending.size()) + " archivo(s) no se pudieron mover";
}

int countFiles(const fs::path& root)
{
    std::vector<fs::path> dirs;
    std::vector<fs::path> files;
    listTree(root, dirs, files);
    return static_cast<int>(files.size());
}

DataMigrationResult g_last;
bool g_haveLast = false;
std::mutex g_lastMutex;
} // namespace

const char* toString(DataMigrationStatus status) noexcept
{
    switch (status)
    {
    case DataMigrationStatus::NothingToMigrate:
        return "nothingToMigrate";
    case DataMigrationStatus::Skipped:
        return "skipped";
    case DataMigrationStatus::Moved:
        return "moved";
    case DataMigrationStatus::Postponed:
        return "postponed";
    case DataMigrationStatus::Partial:
        return "partial";
    }
    return "nothingToMigrate";
}

namespace
{
DataMigrationResult migrateChecked(const fs::path& legacy, const fs::path& current)
{
    DataMigrationResult result;
    result.from = legacy;
    result.to = current;
    std::error_code ec;
    if (legacy.empty() || current.empty() || !fs::is_directory(legacy, ec))
        return result;

    const bool currentExists = fs::is_directory(current, ec);
    const auto record = currentExists ? readDataMigrationRecord(current) : std::nullopt;
    const bool retry =
        record && (record->status == DataMigrationStatus::Postponed || record->status == DataMigrationStatus::Partial);
    if (currentExists && !retry)
        return result; // la carpeta nueva ya es la buena (o la del usuario): nunca se mezcla con la antigua

    // Un motor de Workstage vivo tiene engine.lock en la carpeta antigua: sus archivos están en uso y siguen cambiando.
    if (isEngineLockHeldAt(legacy / "engine.lock"))
    {
        result.status = DataMigrationStatus::Postponed;
        result.detail = "hay un motor en marcha en la carpeta antigua (engine.lock tomado)";
        writeRecord(result); // el marcador permite reintentar aunque el motor nuevo cree archivos en `current`
        return result;
    }

    if (!currentExists)
    {
        fs::create_directories(current.parent_path(), ec);
        const int total = countFiles(legacy);
        std::error_code renameEc;
        fs::rename(legacy, current, renameEc);
        if (!renameEc)
        {
            result.status = DataMigrationStatus::Moved;
            result.movedFiles = total;
            writeRecord(result);
            return result;
        }
        // Otro volumen o un archivo en uso: se pasa a archivo a archivo (`current` aún no existe: la crea mergeInto).
    }
    mergeInto(legacy, current, result);
    writeRecord(result);
    return result;
}
} // namespace

DataMigrationResult migrateLegacyDataDirectory(const fs::path& legacy, const fs::path& current)
{
    // Un fallo inesperado del sistema de archivos no puede impedir el arranque: no se mueve más y se informa.
    try
    {
        return migrateChecked(legacy, current);
    }
    catch (const std::exception& error)
    {
        DataMigrationResult failed;
        failed.from = legacy;
        failed.to = current;
        failed.status = DataMigrationStatus::Partial;
        failed.pending = {"(error inesperado)"};
        failed.detail = error.what();
        return failed;
    }
}

DataMigrationResult migrateUserDataNow()
{
    if (!getAppEnv(kDataDirEnvVar).empty())
    {
        DataMigrationResult skipped;
        skipped.status = DataMigrationStatus::Skipped;
        return skipped;
    }
    const auto dirs = defaultDataDirectories();
    return migrateLegacyDataDirectory(dirs.legacy, dirs.current);
}

const DataMigrationResult& migrateUserData()
{
    static std::once_flag once;
    std::call_once(once,
                   []
                   {
                       auto result = migrateUserDataNow();
                       std::lock_guard<std::mutex> lock(g_lastMutex);
                       g_last = std::move(result);
                       g_haveLast = true;
                   });
    return g_last;
}

std::optional<DataMigrationResult> lastDataMigration()
{
    std::lock_guard<std::mutex> lock(g_lastMutex);
    if (!g_haveLast)
        return std::nullopt;
    return g_last;
}

std::optional<DataMigrationRecord> readDataMigrationRecord(const fs::path& dataDir)
{
    std::ifstream in(dataDir / kRecordFile, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::stringstream text;
    text << in.rdbuf();
    const auto doc = json::parse(text.str(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
        return std::nullopt;
    try
    {
        DataMigrationRecord record;
        const auto status = doc.value("status", std::string());
        bool known = false;
        for (const auto candidate :
             {DataMigrationStatus::Moved, DataMigrationStatus::Postponed, DataMigrationStatus::Partial})
            if (status == toString(candidate))
            {
                record.status = candidate;
                known = true;
            }
        if (!known)
            return std::nullopt;
        record.from = doc.value("from", std::string());
        record.to = doc.value("to", std::string());
        record.at = doc.value("at", std::string());
        record.files = doc.value("files", 0);
        record.announced = doc.value("announced", false);
        if (doc.contains("pending") && doc["pending"].is_array())
            for (const auto& item : doc["pending"])
                if (item.is_string())
                    record.pending.push_back(item.get<std::string>());
        return record;
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}

namespace
{
bool writeAnnounced(const fs::path& dataDir, const DataMigrationRecord& record)
{
    json pending = json::array();
    for (const auto& item : record.pending)
        pending.push_back(item);
    const json doc = {{"status", toString(record.status)},
                      {"from", record.from},
                      {"to", record.to},
                      {"at", record.at},
                      {"files", record.files},
                      {"pending", pending},
                      {"announced", true}};
    return session_detail::writeFileAtomic(dataDir / kRecordFile, doc.dump(2) + "\n", false).ok;
}
} // namespace

std::vector<Notice> takeDataMigrationNotices(const fs::path& dataDir)
{
    std::vector<Notice> notices;
    const auto record = readDataMigrationRecord(dataDir);
    if (!record)
        return notices;
    switch (record->status)
    {
    case DataMigrationStatus::Moved:
        if (!record->announced)
        {
            // WS-230 (d): texto de la revisión de diseño v2 (maqueta 2). Es de los dos avisos que nombran a Workstage a
            // propósito: el usuario tiene que saber de dónde vienen sus datos.
            notices.push_back({NoticeLevel::Info, "data.migrated",
                               "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. "
                               "Workstage ya no los encontrará."});
            writeAnnounced(dataDir, *record);
        }
        break;
    case DataMigrationStatus::Partial:
        if (!record->announced)
        {
            std::string names;
            for (std::size_t i = 0; i < record->pending.size() && i < 3; ++i)
                names += (i == 0 ? "" : ", ") + fs::path(record->pending[i]).filename().string();
            if (record->pending.size() > 3)
                names += " y " + std::to_string(record->pending.size() - 3) + " más";
            notices.push_back({NoticeLevel::Warning, "data.migrationPartial",
                               "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: " +
                                   names + ". Siguen en Workstage; se reintentará al abrir BacklineDSP."});
            writeAnnounced(dataDir, *record);
        }
        break;
    case DataMigrationStatus::Postponed:
        notices.push_back({NoticeLevel::Warning, "data.migrationPostponed",
                           "Workstage sigue abierto: ciérralo y vuelve a abrir BacklineDSP para traer tus "
                           "ajustes."});
        break;
    default:
        break;
    }
    return notices;
}
} // namespace backlinedsp
