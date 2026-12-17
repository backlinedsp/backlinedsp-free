#pragma once

// Pantalla Ajustes (WS-061): MIDI (dispositivo de entrada y un Program Change por snapshot con "Aprender"), Tablet
// (resumen de la red local y acceso al panel de emparejamiento de WS-037), Apariencia (densidad y tema), Idioma
// (WS-344) y Datos y sesión. Capa a pantalla completa de AppShell, sin velo modal: nada abre diálogos del sistema.
// Habla con el motor sólo por IRackSource; la lógica (qué filas, qué texto, qué política del modo SHOW) está en
// rack/SettingsLogic.h.
//
// Objetivos táctiles de 44/56 px (WsButton a controlHeight de la densidad) y nada depende de hover ni de clic derecho.
// Con el modo SHOW activo todo queda en sólo lectura salvo el indicador de la entrada MIDI.

#include "backlinedsp/ui/SystemDialogGate.h"
#include "backlinedsp/ui/TextEntryPanel.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/extension/UiExtension.h"
#include "backlinedsp/ui/rack/LanguageLogic.h"
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
/// Lo que la pantalla muestra en "Datos y sesión" y no sale del estado del motor. Lo rellena quien monta la app.
struct SettingsInfo
{
    std::string dataDir; ///< carpeta de datos del usuario
    std::string appVersion;
    std::string engineVersion; ///< `welcome.engineVersion`
    std::string noticesPath;   ///< THIRD_PARTY_NOTICES.md; vacío = no se encontró (el botón queda atenuado)
    /// WS-261: línea opcional bajo «Versiones» que aporta la edición (la Free dice que existe la Pro). core/ui sólo
    /// ofrece el hueco: no contiene la frase. Vacío = nada (la Pro no la pone).
    std::string editionNote;
};

/// WS-087: una fila de "Tus carpetas" en Ajustes › Plugins.
struct ScanFolderRow
{
    std::string path;
    FolderStatus status = FolderStatus::Ok;
    std::string found; ///< "12 VST3 · 3 CLAP" según el catálogo; vacío = nada todavía

    friend bool operator==(const ScanFolderRow&, const ScanFolderRow&) = default;
};

/// WS-269 (d2b): sección de Ajustes aportada por una extensión, tras las de core. `core/ui` no sabe qué es: sólo la
/// lista y crea su vista. @thread main @owner valor @blocking no
struct SettingsExtSection
{
    std::string id, title, helpId;
    bool locked = false; ///< Locked: el botón se atenúa y la vista se crea en sólo lectura
    /// Crea la vista; `editable` = Ajustes es editable (fuera de SHOW y con enlace) y la sección no está bloqueada.
    std::function<std::unique_ptr<ext::ExtensionView>(bool editable)> create;
};

class SettingsView final : public WsComponent, public juce::FileDragAndDropTarget
{
public:
    explicit SettingsView(IRackSource& source);
    ~SettingsView() override;

    void setSection(SettingsSection section);
    [[nodiscard]] SettingsSection section() const noexcept
    {
        return section_;
    }
    void setInfo(const SettingsInfo& info);
    // ---- WS-269 (d2b): secciones aportadas por extensiones (botones tras «Datos y sesión»; en Táctil, en la misma
    // fila)
    /// Sustituye la lista. Si no cambió nada visible (id, título, ayuda, bloqueo) sólo se renuevan los `create`. Si la
    /// sección elegida ya no existe, vuelve a una de core. Los botones y la vista que se quitan mueren con diferido
    /// (por si el cambio llega dentro de un clic suyo). @thread main
    void setExtensionSections(std::vector<SettingsExtSection> sections);
    /// Elige la sección aportada `id`; false si no existe (se queda donde estaba). @thread main
    bool showExtensionSection(std::string_view id);
    /// La sección aportada a la vista; "" = una de core.
    [[nodiscard]] const std::string& extensionSection() const noexcept
    {
        return extSection_;
    }
    /// La vista de la sección aportada a la vista (nullptr si es una de core). Pruebas y capturas.
    ext::ExtensionView* extensionView() noexcept
    {
        return extView_.get();
    }
    WsButton* extensionSectionButton(std::string_view id) noexcept;
    /// WS-087: preferencias de la biblioteca (carpetas de escaneo) y su fuente. Los punteros valen hasta la siguiente
    /// llamada; nullptr = sin biblioteca (la sección lo dice). AppShell lo fija al abrir Ajustes.
    void setPluginFolders(LibraryPrefs* prefs, IPluginLibrarySource* library);
    /// WS-083: plantillas de canal del usuario (carpeta `<datos>/templates`); nullptr = sin plantillas. Los punteros
    /// valen hasta la siguiente llamada.
    void setTemplates(TemplateStore* store);
    // ---- WS-083: colecciones y plantillas (Ajustes › Plugins). Todo se bloquea con SHOW; cada cambio se guarda solo.
    CollectionResult createCollection(const std::string& name);
    CollectionResult renameCollection(const std::string& id, const std::string& name);
    bool removeCollection(const std::string& id);
    bool removeCollectionItem(const std::string& id, const PluginKey& key);
    TemplateResult renameTemplate(const std::string& name, const std::string& newName);
    TemplateResult removeTemplate(const std::string& name);
    /// Copia un `.RfxChain` a la carpeta de plantillas (la usan el selector de archivo y las pruebas).
    TemplateResult importTemplate(const std::string& path);
    /// Abre la carpeta de plantillas en el explorador (por `onRevealFolder`).
    void revealTemplates();
    /// WS-087: añade una carpeta (la usan el diálogo, arrastrar y las pruebas). Sin efecto con SHOW activo.
    AddFolderResult addScanFolder(const std::string& path);
    /// WS-087: carpetas soltadas desde el explorador. Devuelve cuántas se añadieron.
    int dropFolders(const std::vector<std::string>& paths);
    bool removeScanFolder(const std::string& path);
    /// WS-087: "Escanear ahora": manda las carpetas válidas y lanza el escaneo.
    CommandResult scanNow();
    /// Densidad y tema aplicados ahora (marca los botones de Apariencia).
    void setAppearance(Appearance appearance);
    /// Relee el estado de la fuente y reconstruye lo que cambió. AppShell lo llama en cada refresco mientras está
    /// visible.
    void refresh(juce::uint32 nowMs);

    // ---- Lo que el usuario toca; AppShell lo conecta
    // ------------------------------------------------------------------
    std::function<void()> onClose;
    std::function<void()> onOpenPairing;
    std::function<void()> onOpenNotices; ///< sólo se llama desde un clic en "Ver avisos de terceros"
    /// WS-051 (b): sólo se llama desde un clic en "Guardar como…" del informe de diagnóstico (abre el diálogo nativo).
    std::function<void()> onSaveDiagnosticsAs;
    std::function<void(Density)> onDensity;
    std::function<void(ThemeMode)> onTheme;
    std::function<void(TextScale)> onTextScale; ///< WS-085
    std::function<void(bool)> onThumbnails;     ///< WS-073: «Miniaturas en el rack» Sí / No
    std::function<void(bool)> onReduceMotion;   ///< WS-093: «Reducir movimiento» Sí / No
    std::function<void(bool)> onCompactModeBar; ///< WS-114 (b): «Barra de modos compacta (sólo iconos)» Sí / No
    /// WS-344: «Confirmar / Confirm» del apartado Idioma, con el código del idioma elegido. Sólo se llama desde un clic
    /// en el botón de confirmar (nunca al elegir). Quien lo conecta guarda el idioma y reinicia la interfaz.
    std::function<void(const std::string& language)> onLanguage;
    /// Copiar al portapapeles. Por defecto `juce::SystemClipboard`; las pruebas lo sustituyen para no tocar el del
    /// usuario.
    std::function<void(const std::string&)> onCopy;
    /// Resultado de un comando al motor (AppShell avisa si no fue bien).
    std::function<void(CommandResult)> onResult;
    /// WS-249 (b), ronda 3: la guarda única de diálogos del sistema (AppShell pone la suya; sola tiene una propia).
    void setDialogGate(std::shared_ptr<SystemDialogGate> gate)
    {
        dialogGate_ = std::move(gate);
    }
    [[nodiscard]] const std::shared_ptr<SystemDialogGate>& dialogGate() const noexcept
    {
        return dialogGate_;
    }
    /// «Añadir carpeta…» y «Importar .RfxChain…»: abren el selector (el inyectado o el nativo) por la guarda única de
    /// diálogos del sistema; con otro diálogo abierto no hacen nada. Los llaman sus botones; públicas para pruebas.
    void pickFolder();
    void pickRfxFile();
    /// WS-087: "Añadir carpeta…". Sólo se llama desde un clic. Recibe la función a la que entregar la carpeta elegida.
    /// Sin él se abre el diálogo nativo de carpeta; las pruebas y las capturas lo sustituyen con una ruta inyectada.
    std::function<void(std::function<void(const std::string&)>)> onPickFolder;
    /// WS-083: «Importar .RfxChain…». Misma idea que `onPickFolder`: sin él se abre el selector nativo (sólo desde un
    /// clic); las pruebas y las capturas lo sustituyen con una ruta inyectada.
    std::function<void(std::function<void(const std::string&)>)> onPickRfxFile;
    /// WS-083: «Mostrar en el explorador». Recibe la carpeta; sin él se llama a `revealToUser` (sólo desde un clic).
    std::function<void(const std::string& folder)> onRevealFolder;
    /// WS-083: se cambió una colección o una plantilla (el cajón de la biblioteca debe releerlas).
    std::function<void()> onLibraryChanged;
    /// WS-114 (d): «Abrir Mapping» (Program Change por snapshot, pánico y mandos MIDI viven en el modo Mapping).
    std::function<void()> onOpenMapping;

    // ---- Para las pruebas y las capturas
    // -------------------------------------------------------------------------------
    [[nodiscard]] const MidiSectionView& midiView() const noexcept
    {
        return midi_;
    }
    [[nodiscard]] bool editable() const noexcept
    {
        return editable_;
    }
    [[nodiscard]] bool sidebarLayout() const noexcept
    {
        return sidebar_;
    }
    WsButton& closeButton() noexcept
    {
        return close_;
    }
    WsButton* sectionButton(SettingsSection section) noexcept;
    WsButton* noDeviceButton() noexcept;
    WsButton* deviceButton(std::size_t index) noexcept;
    WsButton* refreshDevicesButton() noexcept;
    /// WS-114 (d): «Abrir Mapping» de la sección MIDI (las asignaciones ya no se editan aquí); nullptr fuera de ella.
    WsButton* openMappingButton() noexcept;
    WsButton* densityButton(Density density) noexcept;
    WsButton* themeButton(ThemeMode mode) noexcept;
    WsButton* textScaleButton(TextScale scale) noexcept; ///< WS-085
    WsButton* thumbnailsButton(bool show) noexcept;      ///< WS-073: el botón «Sí» (true) o «No» (false)
    /// WS-210: todos los textos del contenido actual, en orden (rótulos y explicaciones); las pruebas comprueban el
    /// rótulo «Miniaturas de los plugins» y que su explicación nombra la Cadena.
    [[nodiscard]] std::vector<juce::String> contentTexts() const;
    WsButton* reduceMotionButton(bool reduce) noexcept;       ///< WS-093: el botón «Sí» (true) o «No» (false)
    WsButton* compactModeBarButton(bool compact) noexcept;    ///< WS-114 (b): el botón «Sí» (true) o «No» (false)
    WsButton* languageButton(std::string_view code) noexcept; ///< WS-344: «Español» / «English» (nullptr si no está)
    WsButton*
    languageConfirmButton() noexcept;          ///< WS-344: «Confirmar / Confirm» (nullptr si no hay elección pendiente)
    WsButton* languageCancelButton() noexcept; ///< WS-344: «Cancelar / Cancel»
    /// WS-344: la elección de idioma pendiente de confirmar (nullopt = ninguna).
    [[nodiscard]] const std::optional<std::string>& pendingLanguage() const noexcept
    {
        return languageChoice_.pending();
    }
    WsButton* pairingButton() noexcept;
    WsButton* copyDataButton() noexcept;
    WsButton* copySessionButton() noexcept;
    /// WS-249 (b): «Mostrar en el explorador» de la sesión actual en «Datos y sesión» (nullptr fuera de esa sección).
    WsButton* revealSessionButton() noexcept
    {
        return revealSession_;
    }
    /// WS-249 (b): muestra un archivo en el explorador (se llama con la ruta de la sesión; sólo desde un clic).
    std::function<void(const std::string& path)> onRevealFile;
    WsButton* noticesButton() noexcept;
    WsButton* exportButton() noexcept;                          ///< WS-051 (b): "Exportar informe de diagnóstico"
    WsButton* exportAsButton() noexcept;                        ///< WS-051 (b): "Guardar como…"
    WsButton* addFolderButton() noexcept;                       ///< WS-087: "Añadir carpeta…"
    WsButton* scanNowButton() noexcept;                         ///< WS-087: "Escanear ahora"
    WsButton* removeFolderButton(std::size_t row) noexcept;     ///< WS-087: "Quitar" de la carpeta `row`
    WsButton* newCollectionButton() noexcept;                   ///< WS-083: "Nueva colección…"
    WsButton* renameCollectionButton(std::size_t row) noexcept; ///< WS-083
    WsButton* removeCollectionButton(std::size_t row) noexcept; ///< WS-083 (dos toques: pide confirmar)
    WsButton*
    removeCollectionItemButton(std::size_t index) noexcept;   ///< WS-083: "Quitar" del plugin `index` (en orden)
    WsButton* renameTemplateButton(std::size_t row) noexcept; ///< WS-083
    WsButton* removeTemplateButton(std::size_t row) noexcept; ///< WS-083 (dos toques: pide confirmar)
    WsButton* importTemplateButton() noexcept;                ///< WS-083: "Importar .RfxChain…"
    WsButton* revealTemplatesButton() noexcept;               ///< WS-083: "Mostrar en el explorador"
    TextEntryPanel& entryPanel() noexcept                     ///< WS-083: panel de nombre (crear y renombrar)
    {
        return entry_;
    }
    [[nodiscard]] const std::string&
    libraryMessage() const noexcept ///< WS-083: último aviso de colecciones y plantillas
    {
        return libraryMessage_;
    }
    [[nodiscard]] const std::vector<ScanFolderRow>& folderRows() const noexcept
    {
        return folderRows_;
    }
    [[nodiscard]] const std::string& folderMessage() const noexcept ///< WS-087: último aviso de la sección
    {
        return folderMessage_;
    }
    [[nodiscard]] bool offersScan() const noexcept ///< WS-087: tras añadir se destaca "Escanear ahora"
    {
        return offerScan_;
    }
    /// Todos los botones que hay ahora (cabecera, secciones y contenido), para auditar el tamaño táctil.
    [[nodiscard]] std::vector<WsButton*> allButtons();
    /// Desplaza el contenido hasta el final (capturas de listas largas).
    void scrollToEnd();
    /// Altura que ocupa el contenido de la sección (para comprobar que hace scroll y no se corta).
    [[nodiscard]] int contentHeight() const noexcept;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

    // ---- juce::FileDragAndDropTarget (WS-087): arrastrar una carpeta desde el explorador a la lista
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

protected:
    void styleChanged() override;
    void visibilityChanged() override;

private:
    class Content;
    void rebuild();
    void rebuildExtension();    ///< WS-269: el contenido es la vista de la sección aportada
    void retireExtensionView(); ///< WS-269: quita la vista aportada (la destruye con diferido)
    void retire(std::unique_ptr<juce::Component> component);
    void updateSectionSelection();
    void applyHelp(); ///< WS-160: ayuda de los botones del contenido actual
    void layoutChrome();
    std::string signature() const;
    void report(CommandResult result);
    void chooseLanguage(const std::string& code); ///< WS-344
    void copy(const std::string& text);
    void refreshFolders(juce::uint32 nowMs, bool force); ///< WS-087
    void scheduleRefresh();
    /// Abre un selector (el inyectado o el nativo) por la guarda única de diálogos del sistema. `holder` mantiene vivo
    /// el `FileChooser` nativo mientras está abierto.
    void runPicker(const std::function<void(std::function<void(const std::string&)>)>& injected,
                   std::shared_ptr<juce::FileChooser>& holder, const std::string& title, const char* filters,
                   bool folder, std::function<void(const std::string&)> chosen);
    void syncExtraPaths();
    void libraryChanged(const std::string& message, bool ok); ///< WS-083
    void openNameEntry(const juce::String& title, const juce::String& confirm, const juce::String& initial,
                       std::function<juce::String(const juce::String&)> accept);

    IRackSource& source_;
    SettingsSection section_ = SettingsSection::Midi;
    SettingsInfo info_;
    Appearance appearance_;
    MidiSectionView midi_;
    bool editable_ = true;
    bool linked_ = true;
    bool showMode_ = false;
    bool sidebar_ = true;
    LanguageChoice languageChoice_; ///< WS-344: idioma elegido que espera «Confirmar»
    std::string signature_;
    int width_ = 0;
    int contentHeight_ = 0;

    // WS-087: carpetas de escaneo
    LibraryPrefs* folderPrefs_ = nullptr;
    IPluginLibrarySource* folderLibrary_ = nullptr;
    std::vector<ScanFolderRow> folderRows_;
    std::vector<StandardScanFolder> standardFolders_;
    std::vector<bool> standardPresent_;
    ScannerState folderScanner_;
    std::string folderMessage_;
    bool folderMessageOk_ = true;
    bool offerScan_ = false;
    bool folderDrag_ = false;
    bool foldersDirty_ = true;
    juce::uint32 lastFolderCheckMs_ = 0;
    std::shared_ptr<juce::FileChooser> folderChooser_;
    std::shared_ptr<SystemDialogGate> dialogGate_ = std::make_shared<SystemDialogGate>();

    // WS-083: colecciones y plantillas
    TemplateStore* templates_ = nullptr;
    std::string pendingRemove_; ///< fila con la confirmación abierta: "c:<id>" o "t:<nombre>"
    std::string libraryMessage_;
    bool libraryMessageOk_ = true;
    std::shared_ptr<juce::FileChooser> rfxChooser_;
    TextEntryPanel entry_;

    WsButton close_;
    std::vector<std::unique_ptr<WsButton>> sectionButtons_;
    // WS-269 (d2b): secciones aportadas por extensiones
    std::vector<SettingsExtSection> extSections_;
    std::vector<std::unique_ptr<WsButton>> extButtons_;
    std::string extSection_; ///< "" = una de core
    std::unique_ptr<ext::ExtensionView> extView_;
    bool extViewEditable_ = false;
    std::vector<std::unique_ptr<juce::Component>> retired_;
    juce::Viewport viewport_;
    std::unique_ptr<Content> content_;
    juce::Rectangle<int> titleArea_, lockArea_, sidebarArea_, bodyArea_;

    // Botones del contenido actual (los posee Content; válidos hasta el siguiente rebuild).
    WsButton* noDevice_ = nullptr;
    WsButton* refreshDevices_ = nullptr;
    std::vector<WsButton*> devices_;
    WsButton* openMapping_ = nullptr; ///< WS-114 (d)
    WsButton* density_[3] = {nullptr, nullptr, nullptr};
    WsButton* theme_[gen::kThemeCount] = {nullptr, nullptr, nullptr, nullptr, nullptr}; ///< por `themeIndex` (WS-116 b)
    WsButton* textScale_[3] = {nullptr, nullptr, nullptr};                              // WS-085
    WsButton* thumbnails_[2] = {nullptr, nullptr};                                      // WS-073: [0] = No, [1] = Sí
    WsButton* reduceMotion_[2] = {nullptr, nullptr};                                    // WS-093: [0] = No, [1] = Sí
    WsButton* compactModeBar_[2] = {nullptr, nullptr};        // WS-114 (b): [0] = No, [1] = Sí
    std::vector<std::pair<std::string, WsButton*>> language_; ///< WS-344: por código
    WsButton* languageConfirm_ = nullptr;                     ///< WS-344
    WsButton* languageCancel_ = nullptr;                      ///< WS-344
    WsButton* pairing_ = nullptr;
    WsButton* copyData_ = nullptr;
    WsButton* copySession_ = nullptr;
    WsButton* revealSession_ = nullptr; ///< WS-249 (b)
    WsButton* notices_ = nullptr;
    WsButton* export_ = nullptr;    ///< WS-051 (b)
    WsButton* exportAs_ = nullptr;  ///< WS-051 (b)
    WsButton* addFolder_ = nullptr; ///< WS-087
    WsButton* scanNow_ = nullptr;
    std::vector<WsButton*> removeFolder_;
    WsButton* newCollection_ = nullptr; ///< WS-083
    std::vector<WsButton*> renameCollection_, removeCollection_, removeItem_, renameTemplate_, removeTemplate_;
    WsButton* importTemplate_ = nullptr;
    WsButton* revealTemplates_ = nullptr;
};
} // namespace backlinedsp::ui
