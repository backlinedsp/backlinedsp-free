#include "backlinedsp/ui/rack/SettingsLogic.h"

#include "backlinedsp/ui/rack/ShowModePolicy.h"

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
        return "MIDI";
    case SettingsSection::Tablet:
        return "Tablet";
    case SettingsSection::Appearance:
        return "Apariencia";
    case SettingsSection::Plugins:
        return "Plugins";
    case SettingsSection::Data:
        return "Datos y sesión";
    }
    return {};
}

bool settingsEditable(bool showMode) noexcept
{
    return ShowModePolicy{showMode}.isAllowed(RackCommand::ChangeAppearance);
}

std::string settingsLockText(bool showMode)
{
    return settingsEditable(showMode) ? std::string{}
                                      : std::string("Modo SHOW activo: Ajustes está en sólo lectura. "
                                                    "Desactiva el modo SHOW para cambiar algo.");
}

// ---- MIDI ----------------------------------------------------------------------------------------------------------

std::string describeMidiSource(const MidiSource& source)
{
    std::string kind;
    switch (source.kind)
    {
    case MidiSourceKind::ProgramChange:
        kind = "PC ";
        break;
    case MidiSourceKind::Note:
        kind = "Nota ";
        break;
    case MidiSourceKind::ControlChange:
        kind = "CC ";
        break;
    }
    std::string text = kind + std::to_string(source.number) + " · ";
    text += source.channel == 0 ? std::string("cualquier canal") : "canal " + std::to_string(source.channel);
    if (source.bank)
        text += " · banco " + std::to_string(*source.bank);
    return text;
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
            row.text = "PC " + std::to_string(snapshot.trigger->program) + " · canal " +
                       std::to_string(snapshot.trigger->channel);
        }
        else
        {
            row.text = "Sin asignar";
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
        view.status = "Sin enlace con el motor: no se sabe el estado de la entrada MIDI.";
    }
    else if (control.midiDevice.empty())
    {
        view.indicator = MidiIndicator::Idle;
        view.status = "Sin dispositivo MIDI. Elige uno de la lista para recibir Program Change.";
    }
    else if (control.midiOpen)
    {
        view.indicator = MidiIndicator::Ok;
        view.status = "Conectado: " + shown;
    }
    else
    {
        view.indicator = MidiIndicator::Warning;
        view.status = "No encontrado: " + shown + ". Conéctalo y pulsa «Buscar dispositivos».";
    }
    view.error = control.lastError;
    view.learnArmed = control.learnArmed;
    if (control.learnArmed)
        view.learnLine = learning ? "Esperando MIDI… envía el Program Change que quieres para este cue."
                                  : "Hay un aprendizaje MIDI en curso (30 s como máximo).";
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
        return "Normal";
    case TextScale::Large:
        return "Grande";
    case TextScale::XLarge:
        return "Muy grande";
    }
    return "Normal";
}

std::string densityLabel(Density density)
{
    switch (density)
    {
    case Density::Compact:
        return "Compacto";
    case Density::Normal:
        return "Normal";
    case Density::Touch:
        return "Táctil";
    }
    return "Normal";
}

std::string themeLabel(ThemeMode mode)
{
    // Los nombres salen de tools/themes/themes.json (los dos clásicos: «Clásico oscuro» y «Clásico claro»).
    return gen::kThemeLabels[themeIndex(mode)];
}

std::string themeSettingsLabel(ThemeMode mode)
{
    return mode == ThemeMode::Consola ? themeLabel(mode) + " (v2)" : themeLabel(mode);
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
            rackBank = it->get<std::string>();                                          // WS-225 (a)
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
    fs::rename(temp, target, ec);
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
    const auto app = info.appVersion.empty() ? std::string("desconocida") : info.appVersion;
    const auto engine = info.engineVersion.empty() ? std::string("desconocida") : info.engineVersion;
    return "Aplicación " + app + " · motor " + engine;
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
    return info.sessionPath.empty() ? std::string("Sesión nueva, sin guardar") : info.sessionPath;
}
} // namespace backlinedsp::ui
