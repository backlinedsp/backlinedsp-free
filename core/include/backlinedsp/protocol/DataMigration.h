#pragma once

// Migración de la carpeta de datos de Workstage a la de BacklineDSP (WS-230 parte b, decisión R4 del proyecto: los
// datos se MUEVEN). Sin interfaz ni JUCE: la ejecutan el motor y la aplicación al arrancar, ANTES de leer la carpeta
// (ver migrateUserData()). La carpeta `Documentos/Workstage` no se toca nunca.

#include "backlinedsp/protocol/ProtocolServer.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Resultado de una migración. @thread any @owner valor @blocking no
enum class DataMigrationStatus
{
    NothingToMigrate, ///< no hay carpeta antigua, o la nueva ya existe y no tiene una migración pendiente
    Skipped,          ///< BACKLINEDSP_DATA_DIR / WORKSTAGE_DATA_DIR definida: la carpeta no es la del sistema
    Moved,            ///< la carpeta antigua se movió entera (rename, o archivo a archivo verificado)
    Postponed,        ///< había un motor de Workstage vivo en la carpeta antigua: se arranca con datos vacíos y se
                      ///< reintenta en el próximo arranque (queda un marcador `migration.json` con `postponed`)
    Partial           ///< se movió casi todo; `pending` lista lo que no se pudo (archivo en uso, error de disco): sigue
                      ///< en la carpeta antigua y se reintenta en el próximo arranque
};

/// Texto estable del estado ("nothingToMigrate", "skipped", "moved", "postponed", "partial"): va en `migration.json`
/// y en el aviso del protocolo. @thread any @owner valor @blocking no
[[nodiscard]] const char* toString(DataMigrationStatus status) noexcept;

struct DataMigrationResult
{
    DataMigrationStatus status = DataMigrationStatus::NothingToMigrate;
    std::filesystem::path from;            ///< carpeta antigua
    std::filesystem::path to;              ///< carpeta nueva
    int movedFiles = 0;                    ///< archivos que cambiaron de carpeta en ESTA ejecución
    std::vector<std::string> pending;      ///< rutas relativas (con `/`) que no se pudieron mover (Partial)
    std::vector<std::string> keptInOrigin; ///< ya existían en la nueva: se conserva la nueva y se deja la antigua
    std::string detail;                    ///< una línea para el registro (motivo de Postponed/Partial)
};

/// Mueve `legacy` a `current` si procede. Pura respecto al sistema: las dos rutas llegan inyectadas (los tests usan
/// carpetas dentro de `build/`). Reglas:
///  - `legacy` no existe, o `current` existe sin una migración pendiente -> NothingToMigrate (no toca nada);
///  - hay un `engine.lock` vivo en `legacy` -> Postponed: crea `current` con `migration.json` en estado `postponed` y
///    no mueve nada; el siguiente arranque reintenta (esa carpeta ya creada NO cuenta como «ya migrado»);
///  - `current` no existe -> rename de la carpeta entera; si falla (otro volumen, archivo en uso), copia archivo a
///    archivo: sólo se borra el origen de lo copiado Y verificado (mismo tamaño y mismo contenido), y cada archivo
///    que no se pueda mover se deja intacto en `legacy` y se lista en `pending` (Partial);
///  - `current` con migración pendiente (Postponed/Partial) -> se mezcla: lo que ya existe en `current` manda y se
///    deja en `legacy` (`keptInOrigin`); el resto se mueve.
/// Deja siempre `current/migration.json` con el resultado, salvo NothingToMigrate. @thread main @owner valor
/// @blocking sí (disco)
DataMigrationResult migrateLegacyDataDirectory(const std::filesystem::path& legacy,
                                               const std::filesystem::path& current);

/// Migra la carpeta de datos por defecto del sistema (`defaultDataDirectories()`), sin variable de entorno que la
/// sustituya (con una definida devuelve Skipped sin tocar nada). Sin caché: lo que usan los tests de la ruta por
/// defecto. @thread main @owner valor @blocking sí (disco)
DataMigrationResult migrateUserDataNow();

/// Lo que llaman `main` de la aplicación (interfaz y motor) en cuanto arrancan y ANTES de leer la carpeta de datos:
/// ejecuta migrateUserDataNow() una sola vez por proceso y recuerda el resultado (lastDataMigration()). Es idempotente
/// entre procesos: el segundo que llegue (p. ej. el motor hijo tras la interfaz) encuentra la carpeta ya movida.
/// Los tests NO la llaman. @thread main @owner valor @blocking sí (disco, la primera vez)
const DataMigrationResult& migrateUserData();

/// Resultado de migrateUserData() en este proceso; nullopt si no se llamó. @thread main @owner copia @blocking no
std::optional<DataMigrationResult> lastDataMigration();

/// Lo que dejó la última migración en `<dataDir>/migration.json` (cualquier proceso la escribe, cualquiera la lee).
/// @thread main @owner valor @blocking no
struct DataMigrationRecord
{
    DataMigrationStatus status = DataMigrationStatus::NothingToMigrate;
    std::string from;
    std::string to;
    std::string at; ///< fecha local ISO de la migración
    int files = 0;
    std::vector<std::string> pending;
    bool announced = false; ///< el motor ya publicó su aviso (sólo en Moved/Partial); Postponed se repite hasta migrar
};

/// Lee `<dataDir>/migration.json`; nullopt si no existe o no se entiende. @thread main @owner valor @blocking sí
std::optional<DataMigrationRecord> readDataMigrationRecord(const std::filesystem::path& dataDir);

/// Avisos que el motor publica a los clientes que conectan, según el registro de `dataDir`: `data.migrated` (info),
/// `data.migrationPartial` (warning) y `data.migrationPostponed` (warning); vacío si no hay nada que decir. Un aviso de
/// Moved o Partial se da UNA vez (deja `announced: true` en el registro); el de Postponed se repite en cada arranque
/// hasta que la migración se complete. @thread main @owner valor @blocking sí (disco)
std::vector<Notice> takeDataMigrationNotices(const std::filesystem::path& dataDir);
} // namespace backlinedsp
