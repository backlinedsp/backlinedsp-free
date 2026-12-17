#pragma once

// Lógica pura (sin JUCE) de la pantalla Ajustes (WS-061): qué enseña la sección MIDI (dispositivos, estado de la
// entrada y una fila por snapshot con su Program Change), el seguimiento del MIDI learn, la política del modo SHOW, las
// preferencias de apariencia (ui-prefs.json) y los textos de "Datos y sesión". Probada sin ventanas.

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
enum class SettingsSection : std::uint8_t
{
    Midi,
    Tablet,
    Appearance,
    Language, ///< WS-344: idioma de la interfaz (debajo de Apariencia)
    Plugins,  ///< WS-087: carpetas de escaneo
    Data
};
inline constexpr std::size_t kSettingsSectionCount = 6;

/// "MIDI", "Tablet", "Apariencia", "Idioma", "Plugins", "Datos y sesión". Pura.
[[nodiscard]] std::string settingsSectionTitle(SettingsSection section);
/// WS-344: nombre estable de la sección para la línea de comandos (`--settings=language`): «midi», «tablet»,
/// «appearance», «language», «plugins», «data». No se traduce. Pura.
[[nodiscard]] const char* settingsSectionName(SettingsSection section) noexcept;
[[nodiscard]] std::optional<SettingsSection> settingsSectionFromName(std::string_view name) noexcept;

/// Ajustes sólo es editable fuera del modo SHOW (ShowModePolicy); el indicador MIDI siempre se ve. Pura.
[[nodiscard]] bool settingsEditable(bool showMode) noexcept;
/// Texto bajo el título cuando está en sólo lectura; vacío si es editable. Pura.
[[nodiscard]] std::string settingsLockText(bool showMode);

// ---- MIDI ----------------------------------------------------------------------------------------------------------

/// Una fila de la tabla de snapshots: el Program Change (u otro mensaje) que hace su recall.
struct SnapshotBindingRow
{
    enum class Origin : std::uint8_t
    {
        None,    ///< sin asignar
        Trigger, ///< el `trigger.midi` del snapshot (el que se asigna en la pantalla Snapshots)
        Binding  ///< un binding `recallSnapshot` del control externo (el que crea "Aprender")
    };
    SnapshotId snapshot;
    std::string name;
    std::string text; ///< "PC 5 · canal 1" o "Sin asignar"
    Origin origin = Origin::None;
    bool learning = false; ///< esta fila espera el próximo mensaje MIDI

    [[nodiscard]] bool assigned() const noexcept
    {
        return origin != Origin::None;
    }
    friend bool operator==(const SnapshotBindingRow&, const SnapshotBindingRow&) = default;
};

/// "PC 5 · canal 1", "PC 5 · cualquier canal · banco 129", "Nota 36 · canal 10", "CC 7 · cualquier canal". Pura.
[[nodiscard]] std::string describeMidiSource(const MidiSource& source);

/// Una fila por snapshot, en el orden de la sesión. Un binding `recallSnapshot` manda sobre el `trigger.midi`. Pura.
[[nodiscard]] std::vector<SnapshotBindingRow> snapshotBindingRows(const RackState& state,
                                                                  std::optional<SnapshotId> learning = std::nullopt);

/// Ids de los bindings `recallSnapshot` de ese snapshot (para quitarlos o sustituirlos). Pura.
[[nodiscard]] std::vector<std::uint32_t> snapshotBindingIds(const ControlInfo& control, SnapshotId snapshot);

struct MidiDeviceRow
{
    std::string id;
    std::string name;
    bool active = false;
    friend bool operator==(const MidiDeviceRow&, const MidiDeviceRow&) = default;
};

enum class MidiIndicator : std::uint8_t
{
    Idle,    ///< sin dispositivo elegido
    Ok,      ///< entrada abierta
    Warning, ///< dispositivo elegido que no está disponible, fallo o sin enlace con el motor
};

struct MidiSectionView
{
    std::vector<MidiDeviceRow> devices;
    MidiIndicator indicator = MidiIndicator::Idle;
    std::string status;    ///< "Conectado: Mi Controlador", "No encontrado: …", "Sin dispositivo MIDI"
    std::string error;     ///< último fallo del control externo; vacío = ninguno
    std::string learnLine; ///< "Esperando MIDI… envía el Program Change"; vacío si no se está aprendiendo
    bool learnArmed = false;
    bool noDevices = false; ///< la lista está vacía: se dice en vez de enseñar una lista vacía
    std::vector<SnapshotBindingRow> rows;
    friend bool operator==(const MidiSectionView&, const MidiSectionView&) = default;
};

/// Lo que se ve en la sección MIDI. `linked` = enlace vivo con el motor. Pura.
[[nodiscard]] MidiSectionView describeMidi(const RackState& state, const std::vector<MidiDeviceInfo>& devices,
                                           bool linked, std::optional<SnapshotId> learning);

/// Seguimiento del MIDI learn desde la vista. El comando sale de inmediato pero `learn.armed` tarda un delta: hasta
/// verlo armado se espera como mucho `kArmGraceMs`; cuando se ve armado y vuelve a `false` (llegó el mensaje, se
/// canceló o caducó a los 30 s) la fila deja de aprender. Pura.
class LearnTracker
{
public:
    static constexpr std::uint32_t kArmGraceMs = 5000;

    void start(SnapshotId snapshot, std::uint32_t nowMs) noexcept;
    void cancel() noexcept;
    /// Devuelve true si el objetivo cambió (la vista tiene que repintar la fila).
    bool update(bool armed, std::uint32_t nowMs) noexcept;
    [[nodiscard]] std::optional<SnapshotId> target() const noexcept
    {
        return target_;
    }

private:
    std::optional<SnapshotId> target_;
    bool seenArmed_ = false;
    std::uint32_t startedMs_ = 0;
};

// ---- Apariencia ----------------------------------------------------------------------------------------------------

[[nodiscard]] std::string densityLabel(Density density);
[[nodiscard]] std::string textScaleLabel(TextScale scale); ///< WS-085: "Normal" / "Grande" / "Muy grande"
[[nodiscard]] std::string themeLabel(ThemeMode mode);
/// WS-180 (e): rótulo del tema en el selector de Ajustes. El tema antiguo «Consola» choca de nombre con la dirección
/// visual «Consola» (que vive en los dos Clásicos), así que se muestra «Consola (v2)»; los demás, como `themeLabel`. La
/// clave interna (`themeName`, `ui-prefs.json`) no cambia.
[[nodiscard]] std::string themeSettingsLabel(ThemeMode mode);
[[nodiscard]] const char* themeName(ThemeMode mode) noexcept;
[[nodiscard]] std::optional<ThemeMode> themeFromName(std::string_view name) noexcept;

/// Posición y tamaño de la ventana principal guardados (WS-085), en píxeles de escritorio.
struct SavedWindow
{
    int x = 0, y = 0, width = 0, height = 0;
    friend bool operator==(const SavedWindow&, const SavedWindow&) = default;
};

/// Preferencias de la interfaz del usuario (no de la sesión): densidad, tema, tamaño de texto y ventana. Con carpeta,
/// `<carpeta>/ui-prefs.json`, escrito de forma atómica (temporal + renombrar); sin carpeta viven sólo en memoria.
class UiPrefs
{
public:
    static constexpr const char* kFileName = "ui-prefs.json";

    explicit UiPrefs(std::filesystem::path directory = {});

    /// Lee el archivo; false si no existe o está dañado (los valores quedan sin fijar). Un valor desconocido se ignora.
    bool load();
    /// Escritura atómica. Sin carpeta no hace nada y devuelve true.
    bool save() const;
    [[nodiscard]] bool persistent() const noexcept
    {
        return !directory_.empty();
    }
    [[nodiscard]] std::filesystem::path file() const;
    /// WS-180 (e): el archivo existía al cargar (aunque estuviera dañado o sin clave `theme`). Distingue una
    /// instalación nueva (sin archivo: tema «Clásico oscuro») de una actualización (con archivo: se mantiene el tema de
    /// antes).
    [[nodiscard]] bool fileExisted() const noexcept
    {
        return fileExisted_;
    }
    /// Tema por defecto de las instalaciones anteriores a WS-180 (Estudio): lo conserva quien actualiza sin haber
    /// elegido nunca un tema.
    static constexpr ThemeMode kLegacyDefaultTheme = ThemeMode::Estudio;
    /// Tema de una instalación nueva (sin archivo de preferencias).
    static constexpr ThemeMode kFreshInstallTheme = ThemeMode::Dark;

    std::optional<Density> density;
    std::optional<ThemeMode> theme;
    std::optional<TextScale> textScale; ///< WS-085
    std::optional<SavedWindow> window;  ///< WS-085: última posición y tamaño de la ventana
    std::optional<bool> showThumbnails; ///< WS-073: «Miniaturas en el rack»; sin fijar = Sí
    std::optional<bool> reduceMotion;   ///< WS-093: «Reducir movimiento»; sin fijar = No
    std::optional<bool> compactModeBar; ///< WS-114 (b): «Barra de modos compacta (sólo iconos)»; sin fijar = No
    std::optional<bool>
        chainThumbnails; ///< WS-210: botón «Miniaturas» de la Cadena (clave `chainThumbnails`); sin fijar = apagado
    /// WS-209 (c): columna izquierda (cadena en tarjetas) plegada a mano (clave `pluginSideCollapsed`); sin fijar =
    /// desplegada. Sólo la escribe un toque del usuario, nunca el plegado automático.
    std::optional<bool> pluginSideCollapsed;
    /// WS-209 (c): columna derecha del canal plegada a mano (clave `pluginChannelCollapsed`); sin fijar = desplegada.
    std::optional<bool> pluginChannelCollapsed;
    /// WS-219 (a): tamaño de las columnas de fader de la pantalla de plugin (0 de serie, 1 medio, 2 grande), por
    /// separado para Normal y Táctil (clave `pluginFaderSize` = {"normal": n, "touch": n}); sin fijar o fuera de 0..2 =
    /// de serie. Sólo lo escribe un gesto del usuario, nunca el plegado automático.
    std::optional<int> pluginFaderSizeNormal, pluginFaderSizeTouch;
    /// WS-225 (a): banco elegido en la barra de bancos del Rack (clave `rackBank`: `num:1`, `grp:<id>:<parte>`,
    /// `buses:1`, `all`). Sin fijar, vacío o que ya no exista = el primero. Sólo lo escribe un toque del usuario.
    std::optional<std::string> rackBank;
    /// WS-295 (d): idioma elegido (clave `language`, código BCP 47); sin fijar = el del sistema. Lo escribe el selector
    /// de Ajustes › Idioma (WS-344) al confirmar; se lee al arrancar. Un archivo antiguo sin la clave carga igual.
    std::optional<std::string> language;

    /// WS-073: plugins fijados en la tira, por `session.id` (preferencia de UI: no va a la sesión ni al remoto).
    [[nodiscard]] bool isPinned(const std::string& sessionId, PluginId plugin) const;
    /// Fija o suelta; true si cambió algo. Se guardan como mucho `kMaxPinSessions` sesiones (las más antiguas caen).
    bool setPinned(const std::string& sessionId, PluginId plugin, bool pinned);
    [[nodiscard]] std::vector<PluginId> pinnedIn(const std::string& sessionId) const;
    static constexpr std::size_t kMaxPinSessions = 64;

    /// WS-113: última posición de cada ventana flotante de plugin, por clave estable (`floatingKey`: formato, uid,
    /// canal e índice). Preferencia de UI: no va a la sesión. Se guardan como mucho `kMaxFloatPositions` (caen las más
    /// viejas).
    [[nodiscard]] std::optional<SavedWindow> floatPosition(const std::string& key) const;
    /// true si cambió algo (posición nueva o distinta).
    bool setFloatPosition(const std::string& key, const SavedWindow& window);
    static constexpr std::size_t kMaxFloatPositions = 128;

private:
    std::filesystem::path directory_;
    bool fileExisted_ = false;
    std::vector<std::pair<std::string, SavedWindow>> floats_;              ///< la más reciente al final
    std::vector<std::pair<std::string, std::vector<std::uint32_t>>> pins_; ///< sesión -> ids; la más reciente al final
};

struct AppearanceRequest
{
    std::optional<Density> density;     ///< `--density=` si se pasó
    std::optional<ThemeMode> theme;     ///< `--theme=` si se pasó
    std::optional<TextScale> textScale; ///< `--text-scale=` si se pasó (WS-085)
};

struct Appearance
{
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    TextScale textScale = TextScale::Normal; ///< WS-085
    bool showThumbnails = true;              ///< WS-073: «Miniaturas en el rack»
    bool reduceMotion = false;               ///< WS-093: «Reducir movimiento» (sin transiciones)
    bool compactModeBar = false;             ///< WS-114 (b): franja de modos sólo con iconos (mismo alto)
    friend bool operator==(const Appearance&, const Appearance&) = default;
};

/// WS-180 (e): tema por defecto según las preferencias cargadas: `freshDefault` («Clásico oscuro») sólo si no había
/// archivo (instalación nueva); con archivo, aunque no traiga tema, la clave sea desconocida o esté dañado, el de antes
/// de WS-180.
[[nodiscard]] ThemeMode defaultThemeFor(const UiPrefs& prefs, ThemeMode freshDefault) noexcept;

/// La línea de comandos manda; si no se pasó, las preferencias; si tampoco, `defaults`. Pura.
[[nodiscard]] Appearance resolveAppearance(const AppearanceRequest& commandLine, const UiPrefs& prefs,
                                           Appearance defaults = {});

/// WS-295 (d): idioma con el que arranca la interfaz: `--lang=` > `language` de ui-prefs.json > idiomas del sistema
/// («es-ES» y «es_ES» valen) > `en` > `es` (ADR-0019 §14). Sólo elige idiomas con catálogo publicado o en la carpeta de
/// usuario, más `qps-ploc` si se pide por `--lang=`. Pura: no cambia el idioma de la biblioteca.
[[nodiscard]] std::string resolveStartupLanguage(std::optional<std::string_view> commandLine, const UiPrefs& prefs,
                                                 std::span<const std::string> systemLanguages);

// ---- Datos y sesión ------------------------------------------------------------------------------------------------

struct DataInfo
{
    std::string dataDir;       ///< carpeta de datos del usuario
    std::string sessionPath;   ///< vacío = sesión nueva sin guardar
    std::string appVersion;    ///< "0.1.0"
    std::string engineVersion; ///< `welcome.engineVersion`; vacío = aún sin conexión
    std::string noticesPath;   ///< THIRD_PARTY_NOTICES.md; vacío = no se encontró
};

/// "0.1.0" -> "Aplicación 0.1.0 · motor 0.1.0"; con versiones vacías dice "desconocida". Pura.
[[nodiscard]] std::string describeVersions(const DataInfo& info);
/// Ruta de la sesión para enseñarla: la ruta, o "Sesión nueva, sin guardar". Pura.
[[nodiscard]] std::string describeSessionPath(const DataInfo& info);

/// La ruta tal como la escribe el sistema (N7): el motor las da con «/», pero en Windows se leen y se pegan con «\».
/// Cambia cualquier separador por `separator`. Sólo para mostrar y copiar. Pura.
[[nodiscard]] std::string nativePathText(const std::string& path, char separator);
} // namespace backlinedsp::ui
