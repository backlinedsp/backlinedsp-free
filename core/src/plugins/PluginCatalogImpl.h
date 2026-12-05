#pragma once

// Catálogo de plugins con caché firmada y lista negra (WS-013). No es API pública: el escáner lo reconoce con
// dynamic_cast desde PluginCatalog. Todo corre en main; el escáner recibe copias (cacheSnapshot/blacklistSnapshot) para
// su hilo de segundo plano.

#include "backlinedsp/plugins/PluginScanner.h"
#include "plugins/ScanProtocol.h"

#include <chrono>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace backlinedsp::scan_detail
{
/// Qué se sabe de un archivo ya escaneado (para decidir si la caché vale sin tocar el catálogo desde otro hilo).
struct CacheInfo
{
    FileSignature signature;
    int plugins = 0;
};

class CatalogImpl final : public PluginCatalog
{
public:
    explicit CatalogImpl(std::filesystem::path dataDirectory);

    // --- PluginCatalog ---
    bool load() override;
    std::vector<PluginDescription> all() const override;
    std::optional<PluginDescription> find(PluginFormatId format, std::string_view uid) const override;
    std::vector<PluginDescription> substitutesFor(const PluginRef& missing) const override;
    bool isBlacklisted(const std::filesystem::path& file) const override;
    void unblacklist(const std::filesystem::path& file) override;
    std::vector<BlacklistedFile> blacklisted() const override;
    bool rememberEditorSize(PluginFormatId format, std::string_view uid, std::string_view version,
                            const EditorSize& size) override; // WS-115

    // --- uso del escáner (main) ---
    std::unordered_map<std::string, CacheInfo> cacheSnapshot() const;
    std::unordered_set<std::string> blacklistSnapshot() const;
    /// Guarda las descripciones de un archivo (vacío = "no es un plugin", también se cachea).
    void store(const std::filesystem::path& file, const FileSignature& signature,
               std::vector<PluginDescription> descriptions);
    /// Lista negra: quita la entrada de caché y persiste la lista en el acto (por si la app muere a continuación).
    void blacklist(const std::filesystem::path& file, ScanFailure reason);
    /// Quita de la caché los archivos que ya no existen. Devuelve cuántos.
    int pruneMissingFiles();
    /// WS-089: quita de la caché las entradas de `formats` (vacío = todos) cuya clave no está en `keep`. Devuelve
    /// cuántas.
    int purgeOutside(const std::unordered_set<std::string>& keep, const std::vector<PluginFormatId>& formats);
    /// WS-089: quita de la lista negra los archivos que ya no existen y persiste. Devuelve cuántos.
    int pruneBlacklistMissing();
    /// Escribe catalog.json firmado. false si no se pudo escribir.
    bool save();
    bool dirty() const noexcept
    {
        return dirty_;
    }

    /// WS-189: avisos del último load() (archivo ignorado, entradas saltadas). También salen por stderr como "[motor]".
    const std::vector<std::string>& loadWarnings() const noexcept
    {
        return warnings_;
    }

    std::filesystem::path catalogFile() const;
    std::filesystem::path keyFile() const;
    std::filesystem::path blacklistFile() const;

private:
    struct Entry
    {
        std::string path; ///< UTF-8 tal como se enumeró
        FileSignature signature;
        std::vector<PluginDescription> descriptions;
    };
    struct BlacklistEntry
    {
        std::string path;
        std::string reason;
        std::string when;
    };

    std::string installKey();
    bool saveBlacklist();
    void loadBlacklist();
    bool loadCatalogFile();
    void warn(std::string message);
    /// WS-193: si `damaged` está activo, deja una copia `.damaged-<fecha>` de `file` antes de sobrescribirlo (una vez).
    void preserveDamaged(const std::filesystem::path& file, bool& damaged);

    std::filesystem::path dir_;
    bool catalogDamaged_ = false;   ///< WS-193: catalog.json existía y load() no pudo leerlo; aún sin copia
    bool blacklistDamaged_ = false; ///< WS-193: igual para blacklist.json
    std::vector<std::string> warnings_;
    std::map<std::string, Entry> entries_; ///< por pathKey; orden estable
    std::map<std::string, BlacklistEntry> blacklist_;
    bool dirty_ = false;
};

/// HMAC-SHA256 en hexadecimal (RFC 2104). Expuesto para los tests.
std::string hmacSha256Hex(std::string_view key, std::string_view message);
} // namespace backlinedsp::scan_detail
