#include "backlinedsp/ui/rack/SettingsLogic.h"

#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "session/RenameRetry.h" // WS-365

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace backlinedsp::ui
{
std::string settingsSectionTitle(SettingsSection section)
{
    switch (section)
    {
    case SettingsSection::Midi:
        return i18n::tr("app.settings.section.midi");
    case SettingsSection::Tablet:
        return i18n::tr("app.settings.section.tablet");
    case SettingsSection::Appearance:
        return i18n::tr("app.settings.section.appearance");
    case SettingsSection::Language:
        return i18n::tr("app.settings.section.language");
    case SettingsSection::Plugins:
        return i18n::tr("app.settings.section.plugins");
    case SettingsSection::Data:
        return i18n::tr("app.settings.section.data");
    }
    return {};
}

const char* settingsSectionName(SettingsSection section) noexcept
{
    switch (section)
    {
    case SettingsSection::Midi:
        return "midi";
    case SettingsSection::Tablet:
        return "tablet";
    case SettingsSection::Appearance:
        return "appearance";
    case SettingsSection::Language:
        return "language";
    case SettingsSection::Plugins:
        return "plugins";
    case SettingsSection::Data:
        return "data";
    }
    return "midi";
}

std::optional<SettingsSection> settingsSectionFromName(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < kSettingsSectionCount; ++i)
    {
        const auto section = static_cast<SettingsSection>(i);
        if (name == settingsSectionName(section))
            return section;
    }
    return std::nullopt;
}

bool settingsEditable(bool showMode) noexcept
{
    return ShowModePolicy{showMode}.isAllowed(RackCommand::ChangeAppearance);
}

std::string settingsLockText(bool showMode)
{
    return settingsEditable(showMode) ? std::string{} : i18n::tr("app.settings.lock");
}

// ---- MIDI ----------------------------------------------------------------------------------------------------------

std::string describeMidiSource(const MidiSource& source)
{
    // Una clave por forma (tipo × canal concreto o cualquiera × con o sin banco): nada de trozos unidos.
    const bool anyChannel = source.channel == 0;
    const bool withBank = source.bank.has_value();
    std::string_view key;
    switch (source.kind)
    {
    case MidiSourceKind::ProgramChange:
        key = anyChannel
                  ? (withBank ? "app.settings.midi.source.pc.anyChannelBank" : "app.settings.midi.source.pc.anyChannel")
                  : (withBank ? "app.settings.midi.source.pc.channelBank" : "app.settings.midi.source.pc.channel");
        break;
    case MidiSourceKind::Note:
        key = anyChannel
                  ? (withBank ? "app.settings.midi.source.note.anyChannelBank"
                              : "app.settings.midi.source.note.anyChannel")
                  : (withBank ? "app.settings.midi.source.note.channelBank" : "app.settings.midi.source.note.channel");
        break;
    case MidiSourceKind::ControlChange:
        key = anyChannel
                  ? (withBank ? "app.settings.midi.source.cc.anyChannelBank" : "app.settings.midi.source.cc.anyChannel")
                  : (withBank ? "app.settings.midi.source.cc.channelBank" : "app.settings.midi.source.cc.channel");
        break;
    }
    // i18n-keys: app.settings.midi.source.*
    return i18n::tr(key, {{"number", source.number}, {"channel", source.channel}, {"bank", source.bank.value_or(0)}});
}

std::vector<std::uint32_t> snapshotBindingIds(const ControlInfo& control, SnapshotId snapshot)
{
    std::vector<std::uint32_t> ids;
    for (const auto& b : control.bindings)
        if (b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == snapshot)
            ids.push_back(b.id);
    return ids;
}

std::vector<SnapshotBindingRow> snapshotBindingRows(const RackState& state, std::optional<SnapshotId> learning)
{
    std::vector<SnapshotBindingRow> rows;
    rows.reserve(state.snapshots.size());
    for (const auto& snapshot : state.snapshots)
    {
        SnapshotBindingRow row;
        row.snapshot = snapshot.id;
        row.name = snapshot.name;
        row.learning = learning && *learning == snapshot.id;
        const Binding* found = nullptr;
        for (const auto& b : state.control.bindings)
            if (b.action.kind == ControlActionKind::RecallSnapshot && b.action.snapshot == snapshot.id)
            {
                found = &b;
                break;
            }
        if (found != nullptr)
        {
            row.origin = SnapshotBindingRow::Origin::Binding;
            row.text = describeMidiSource(found->source);
        }
        else if (snapshot.trigger)
        {
            row.origin = SnapshotBindingRow::Origin::Trigger;
            row.text = i18n::tr("app.settings.midi.trigger",
                                {{"program", snapshot.trigger->program}, {"channel", snapshot.trigger->channel}});
        }
        else
        {
            row.text = i18n::tr("app.settings.midi.unassigned");
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

MidiSectionView describeMidi(const RackState& state, const std::vector<MidiDeviceInfo>& devices, bool linked,
                             std::optional<SnapshotId> learning)
{
    MidiSectionView view;
    const auto& control = state.control;
    for (const auto& d : devices)
    {
        MidiDeviceRow row;
        row.id = d.id;
        row.name = d.name;
        row.active = !control.midiDevice.empty() && (control.midiDevice == d.id || control.midiDevice == d.name);
        view.devices.push_back(std::move(row));
    }
    view.noDevices = devices.empty();

    std::string shown = control.midiDevice;
    for (const auto& d : view.devices)
        if (d.active)
            shown = d.name;

    if (!linked)
    {
        view.indicator = MidiIndicator::Warning;
        view.status = i18n::tr("app.mapping.midi.noLink");
    }
    else if (control.midiDevice.empty())
    {
        view.indicator = MidiIndicator::Idle;
        view.status = i18n::tr("app.mapping.midi.noDevice");
    }
    else if (control.midiOpen)
    {
        view.indicator = MidiIndicator::Ok;
        view.status = i18n::tr("app.mapping.midi.connected", {{"device", std::string_view(shown)}});
    }
    else
    {
        view.indicator = MidiIndicator::Warning;
        view.status = i18n::tr("app.mapping.midi.notFound", {{"device", std::string_view(shown)}});
    }
    // WS-334 (3b): sólo se muestra; la causa del motor en el idioma de la interfaz o, sin ella, su texto tal cual
    view.error = composeStatusText("control.lastError", control.lastErrorCause, control.lastError);
    view.learnArmed = control.learnArmed;
    if (control.learnArmed)
        view.learnLine =
            learning ? i18n::tr("app.settings.midi.learn.waiting") : i18n::tr("app.settings.midi.learn.running");
    view.rows = snapshotBindingRows(state, learning);
    return view;
}

void LearnTracker::start(SnapshotId snapshot, std::uint32_t nowMs) noexcept
{
    target_ = snapshot;
    seenArmed_ = false;
    startedMs_ = nowMs;
}

void LearnTracker::cancel() noexcept
{
    target_.reset();
    seenArmed_ = false;
}

bool LearnTracker::update(bool armed, std::uint32_t nowMs) noexcept
{
    if (!target_)
        return false;
    if (armed)
    {
        seenArmed_ = true;
        return false;
    }
    const bool expired = static_cast<std::int32_t>(nowMs - startedMs_) >= static_cast<std::int32_t>(kArmGraceMs);
    if (seenArmed_ || expired)
    {
        cancel();
        return true;
    }
    return false;
}

// ---- Apariencia ----------------------------------------------------------------------------------------------------

std::string textScaleLabel(TextScale scale)
{
    switch (scale)
    {
    case TextScale::Normal:
        return i18n::tr("app.settings.textScale.normal");
    case TextScale::Large:
        return i18n::tr("app.settings.textScale.large");
    case TextScale::XLarge:
        return i18n::tr("app.settings.textScale.xlarge");
    }
    return i18n::tr("app.settings.textScale.normal");
}

std::string densityLabel(Density density)
{
    switch (density)
    {
    case Density::Compact:
        return i18n::tr("app.settings.density.compact");
    case Density::Normal:
        return i18n::tr("app.settings.density.normal");
    case Density::Touch:
        return i18n::tr("app.settings.density.touch");
    }
    return i18n::tr("app.settings.density.normal");
}

std::string themeLabel(ThemeMode mode)
{
    // Los nombres van al catálogo (`app.theme.*`, en el orden de `enum class ThemeMode`); `gen::kThemeLabels`
    // (themes.json) conserva el nombre en español para la galería de diseño y las herramientas.
    switch (mode)
    {
    case ThemeMode::Dark:
        return i18n::tr("app.theme.dark");
    case ThemeMode::Light:
        return i18n::tr("app.theme.light");
    case ThemeMode::Estudio:
        return i18n::tr("app.theme.estudio");
    case ThemeMode::Escenario:
        return i18n::tr("app.theme.escenario");
    case ThemeMode::Consola:
        return i18n::tr("app.theme.consola");
    }
    return i18n::tr("app.theme.dark");
}

std::string themeSettingsLabel(ThemeMode mode)
{
    return mode == ThemeMode::Consola ? i18n::tr("app.theme.consolaV2") : themeLabel(mode);
}

const char* themeName(ThemeMode mode) noexcept
{
    // `dark` y `light` siguen siendo los valores de ui-prefs.json de siempre (compatibilidad, WS-116 b).
    return gen::kThemeIds[themeIndex(mode)];
}

std::optional<ThemeMode> themeFromName(std::string_view name) noexcept
{
    for (const auto mode : kAllThemes)
        if (name == gen::kThemeIds[themeIndex(mode)])
            return mode;
    return std::nullopt;
}

UiPrefs::UiPrefs(fs::path directory) : directory_(std::move(directory))
{
}

fs::path UiPrefs::file() const
{
    return directory_.empty() ? fs::path{} : directory_ / kFileName;
}

bool UiPrefs::load()
{
    density.reset();
    theme.reset();
    textScale.reset();
    window.reset();
    showThumbnails.reset();
    reduceMotion.reset();
    compactModeBar.reset();
    chainThumbnails.reset();
    pluginSideCollapsed.reset();
    pluginChannelCollapsed.reset();
    pluginFaderSizeNormal.reset();
    pluginFaderSizeTouch.reset();
    rackBank.reset();
    language.reset();
    pins_.clear();
    floats_.clear();
    fileExisted_ = false;
    if (directory_.empty())
        return false;
    std::ifstream in(file(), std::ios::binary);
    if (!in)
        return false;
    fileExisted_ = true;
    try
    {
        const auto json = nlohmann::json::parse(in);
        if (!json.is_object())
            return false;
        if (const auto it = json.find("density"); it != json.end() && it->is_string())
            density = densityFromName(it->get<std::string>());
        if (const auto it = json.find("theme"); it != json.end() && it->is_string())
            theme = themeFromName(it->get<std::string>());
        if (const auto it = json.find("textScale"); it != json.end() && it->is_string())
            textScale = textScaleFromName(it->get<std::string>());
        if (const auto it = json.find("window"); it != json.end() && it->is_object())
        {
            const auto get = [&](const char* key, int& out)
            {
                const auto v = it->find(key);
                if (v == it->end() || !v->is_number_integer())
                    return false;
                out = v->get<int>();
                return true;
            };
            SavedWindow w;
            if (get("x", w.x) && get("y", w.y) && get("width", w.width) && get("height", w.height) && w.width > 0 &&
                w.height > 0)
                window = w;
        }
        if (const auto it = json.find("thumbnails"); it != json.end() && it->is_boolean())
            showThumbnails = it->get<bool>();
        // WS-113: `openEditorOnEnter` (WS-092) desapareció: el editor siempre se abre al entrar; si el archivo lo trae
        // se ignora y deja de escribirse al guardar.
        if (const auto it = json.find("reduceMotion"); it != json.end() && it->is_boolean())
            reduceMotion = it->get<bool>(); // WS-093
        if (const auto it = json.find("compactModeBar"); it != json.end() && it->is_boolean())
            compactModeBar = it->get<bool>(); // WS-114 (b)
        if (const auto it = json.find("chainThumbnails"); it != json.end() && it->is_boolean())
            chainThumbnails = it->get<bool>(); // WS-210
        if (const auto it = json.find("pluginSideCollapsed"); it != json.end() && it->is_boolean())
            pluginSideCollapsed = it->get<bool>(); // WS-209 (c)
        if (const auto it = json.find("pluginChannelCollapsed"); it != json.end() && it->is_boolean())
            pluginChannelCollapsed = it->get<bool>();                                          // WS-209 (c)
        if (const auto it = json.find("pluginFaderSize"); it != json.end() && it->is_object()) // WS-219 (a)
        {
            const auto get = [&](const char* key, std::optional<int>& out)
            {
                const auto v = it->find(key);
                if (v != it->end() && v->is_number_integer() && v->get<int>() >= 0 && v->get<int>() < 3)
                    out = v->get<int>();
            };
            get("normal", pluginFaderSizeNormal);
            get("touch", pluginFaderSizeTouch);
        }
        if (const auto it = json.find("rackBank");
            it != json.end() && it->is_string() && !it->get<std::string>().empty())
            rackBank = it->get<std::string>(); // WS-225 (a)
        if (const auto it = json.find("language");
            it != json.end() && it->is_string() && !it->get<std::string>().empty())
            language = it->get<std::string>();                                          // WS-295 (d)
        if (const auto it = json.find("floating"); it != json.end() && it->is_object()) // WS-113
            for (const auto& entry : it->items())
            {
                const auto& v = entry.value();
                if (!v.is_object())
                    continue;
                const auto get = [&](const char* key, int& out)
                {
                    const auto f = v.find(key);
                    if (f == v.end() || !f->is_number_integer())
                        return false;
                    out = f->get<int>();
                    return true;
                };
                SavedWindow w;
                if (get("x", w.x) && get("y", w.y))
                {
                    get("width", w.width);
                    get("height", w.height);
                    floats_.emplace_back(entry.key(), w);
                }
            }
        if (const auto it = json.find("pinned"); it != json.end() && it->is_object())
            for (const auto& entry : it->items())
            {
                if (!entry.value().is_array())
                    continue;
                std::vector<std::uint32_t> ids;
                for (const auto& id : entry.value())
                    if (id.is_number_unsigned() && id.get<std::uint64_t>() > 0 &&
                        id.get<std::uint64_t>() <= 0xFFFFFFFFULL)
                        ids.push_back(id.get<std::uint32_t>());
                if (!ids.empty())
                    pins_.emplace_back(entry.key(), std::move(ids));
            }
        return true;
    }
    catch (const nlohmann::json::exception&)
    {
        density.reset();
        theme.reset();
        textScale.reset();
        window.reset();
        showThumbnails.reset();
        reduceMotion.reset();
        compactModeBar.reset();
        chainThumbnails.reset();
        pluginSideCollapsed.reset();
        pluginChannelCollapsed.reset();
        pluginSideCollapsed.reset();
        pluginChannelCollapsed.reset();
        pluginFaderSizeNormal.reset();
        pluginFaderSizeTouch.reset();
        rackBank.reset();
        language.reset();
        pins_.clear();
        floats_.clear();
        return false;
    }
}

bool UiPrefs::save() const
{
    if (directory_.empty())
        return true;
    nlohmann::json json = {{"version", 1}};
    if (density)
        json["density"] = densityName(*density);
    // WS-180 (e): sin tema elegido, el primer guardado deja escrita la clave para que no vuelva a depender del valor
    // por defecto: el de antes (Estudio) si el archivo ya existía, «Clásico oscuro» si es una instalación nueva.
    json["theme"] = themeName(theme ? *theme : (fileExisted_ ? kLegacyDefaultTheme : kFreshInstallTheme));
    if (textScale)
        json["textScale"] = textScaleName(*textScale);
    if (window)
        json["window"] = {{"x", window->x}, {"y", window->y}, {"width", window->width}, {"height", window->height}};
    if (showThumbnails)
        json["thumbnails"] = *showThumbnails;
    if (reduceMotion)
        json["reduceMotion"] = *reduceMotion; // WS-093
    if (compactModeBar)
        json["compactModeBar"] = *compactModeBar; // WS-114 (b)
    if (chainThumbnails)
        json["chainThumbnails"] = *chainThumbnails; // WS-210
    if (pluginSideCollapsed)
        json["pluginSideCollapsed"] = *pluginSideCollapsed; // WS-209 (c)
    if (pluginChannelCollapsed)
        json["pluginChannelCollapsed"] = *pluginChannelCollapsed; // WS-209 (c)
    if (pluginFaderSizeNormal || pluginFaderSizeTouch)            // WS-219 (a)
    {
        nlohmann::json sizes = nlohmann::json::object();
        if (pluginFaderSizeNormal)
            sizes["normal"] = *pluginFaderSizeNormal;
        if (pluginFaderSizeTouch)
            sizes["touch"] = *pluginFaderSizeTouch;
        json["pluginFaderSize"] = std::move(sizes);
    }
    if (rackBank && !rackBank->empty())
        json["rackBank"] = *rackBank; // WS-225 (a)
    if (language && !language->empty())
        json["language"] = *language; // WS-295 (d)
    if (!floats_.empty())             // WS-113
    {
        nlohmann::json floating = nlohmann::json::object();
        for (const auto& [key, w] : floats_)
            floating[key] = {{"x", w.x}, {"y", w.y}, {"width", w.width}, {"height", w.height}};
        json["floating"] = std::move(floating);
    }
    if (!pins_.empty())
    {
        nlohmann::json pinned = nlohmann::json::object();
        for (const auto& [session, ids] : pins_)
            pinned[session] = ids;
        json["pinned"] = std::move(pinned);
    }
    std::error_code ec;
    fs::create_directories(directory_, ec);
    const auto target = file();
    auto temp = target;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << json.dump(2);
        if (!out.good())
            return false;
    }
    backlinedsp::session_detail::renameWithRetry(temp, target, ec); // WS-365
    if (ec)
    {
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

bool UiPrefs::isPinned(const std::string& sessionId, PluginId plugin) const
{
    for (const auto& [session, ids] : pins_)
        if (session == sessionId)
            return std::find(ids.begin(), ids.end(), plugin.value) != ids.end();
    return false;
}

std::vector<PluginId> UiPrefs::pinnedIn(const std::string& sessionId) const
{
    std::vector<PluginId> out;
    for (const auto& [session, ids] : pins_)
        if (session == sessionId)
            for (const auto id : ids)
                out.push_back(PluginId{id});
    return out;
}

bool UiPrefs::setPinned(const std::string& sessionId, PluginId plugin, bool pinned)
{
    if (plugin.value == 0)
        return false;
    auto it = std::find_if(pins_.begin(), pins_.end(), [&](const auto& e) { return e.first == sessionId; });
    if (it == pins_.end())
    {
        if (!pinned)
            return false;
        pins_.emplace_back(sessionId, std::vector<std::uint32_t>{plugin.value});
        while (pins_.size() > kMaxPinSessions)
            pins_.erase(pins_.begin());
        return true;
    }
    auto& ids = it->second;
    const auto at = std::find(ids.begin(), ids.end(), plugin.value);
    if (pinned == (at != ids.end()))
        return false;
    if (pinned)
        ids.push_back(plugin.value);
    else
        ids.erase(at);
    if (ids.empty())
        pins_.erase(it);
    else
    {
        auto entry = std::move(*it); // la sesión tocada pasa a ser la más reciente
        pins_.erase(it);
        pins_.push_back(std::move(entry));
    }
    return true;
}

std::optional<SavedWindow> UiPrefs::floatPosition(const std::string& key) const
{
    for (const auto& [k, w] : floats_)
        if (k == key)
            return w;
    return std::nullopt;
}

bool UiPrefs::setFloatPosition(const std::string& key, const SavedWindow& window)
{
    if (key.empty())
        return false;
    auto it = std::find_if(floats_.begin(), floats_.end(), [&](const auto& e) { return e.first == key; });
    if (it != floats_.end())
    {
        if (it->second == window)
            return false;
        floats_.erase(it);
    }
    floats_.emplace_back(key, window);
    while (floats_.size() > kMaxFloatPositions)
        floats_.erase(floats_.begin());
    return true;
}

ThemeMode defaultThemeFor(const UiPrefs& prefs, ThemeMode freshDefault) noexcept
{
    return prefs.fileExisted() ? UiPrefs::kLegacyDefaultTheme : freshDefault;
}

std::string resolveStartupLanguage(std::optional<std::string_view> commandLine, const UiPrefs& prefs,
                                   std::span<const std::string> systemLanguages)
{
    std::optional<std::string_view> preference;
    if (prefs.language)
        preference = std::string_view(*prefs.language);
    return i18n::resolveInitial(commandLine, preference, systemLanguages);
}

Appearance resolveAppearance(const AppearanceRequest& commandLine, const UiPrefs& prefs, Appearance defaults)
{
    Appearance out = defaults;
    if (commandLine.density)
        out.density = *commandLine.density;
    else if (prefs.density)
        out.density = *prefs.density;
    if (commandLine.textScale)
        out.textScale = *commandLine.textScale;
    else if (prefs.textScale)
        out.textScale = *prefs.textScale;
    if (commandLine.theme)
        out.theme = *commandLine.theme;
    else if (prefs.theme)
        out.theme = *prefs.theme;
    if (prefs.showThumbnails) // WS-073: sólo se elige en Ajustes (sin opción de línea de comandos)
        out.showThumbnails = *prefs.showThumbnails;
    if (prefs.reduceMotion) // WS-093: sólo se elige en Ajustes
        out.reduceMotion = *prefs.reduceMotion;
    if (prefs.compactModeBar) // WS-114 (b): sólo se elige en Ajustes
        out.compactModeBar = *prefs.compactModeBar;
    return out;
}

// ---- Datos y sesión ------------------------------------------------------------------------------------------------

std::string describeVersions(const DataInfo& info)
{
    // Una clave por combinación (versión conocida o desconocida de la aplicación y del motor).
    const bool appKnown = !info.appVersion.empty();
    const bool engineKnown = !info.engineVersion.empty();
    const std::string_view app = info.appVersion;
    const std::string_view engine = info.engineVersion;
    if (appKnown && engineKnown)
        return i18n::tr("app.settings.data.versions", {{"app", app}, {"engine", engine}});
    if (engineKnown)
        return i18n::tr("app.settings.data.versions.appUnknown", {{"engine", engine}});
    if (appKnown)
        return i18n::tr("app.settings.data.versions.engineUnknown", {{"app", app}});
    return i18n::tr("app.settings.data.versions.bothUnknown");
}

std::string nativePathText(const std::string& path, char separator)
{
    std::string out = path;
    for (auto& c : out)
        if (c == '/' || c == '\\')
            c = separator;
    return out;
}

std::string describeSessionPath(const DataInfo& info)
{
    return info.sessionPath.empty() ? i18n::tr("app.settings.data.newSession") : info.sessionPath;
}
} // namespace backlinedsp::ui
