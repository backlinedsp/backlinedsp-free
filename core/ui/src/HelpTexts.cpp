#include "backlinedsp/ui/HelpTexts.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>

namespace backlinedsp::ui::help
{
namespace
{
const juce::Identifier kProperty{"wsHelp"};

// Cada frase se comprobó contra el onClick / la orden que ejecuta el control (WS-154). El modo SHOW
// bloquea el routing y los plugins (invariante 5): sólo se dice «bloqueado en SHOW» donde el código de verdad lo
// bloquea.
/// Ids de las ayudas de core, en el orden de la tabla. El texto de cada una vive en el catálogo
/// (`i18n/help/<idioma>.json`, clave `help.<id>`; WS-346) y se resuelve en el idioma actual.
const std::vector<std::string_view>& ids()
{
    static const std::vector<std::string_view> t = {
        // ---- Barra superior
        "topbar.cue-prev",
        "topbar.cue-next",
        "topbar.cue-block",
        "topbar.show",
        "topbar.panic",
        "topbar.status",
        "topbar.solo-listen",
        "topbar.solo-pa",
        "notice.solo-cleared",
        "mode.reason",
        "topbar.xruns",
        // ---- Franja de modos
        "mode.rack",
        "mode.chain",
        "mode.cues",
        "mode.channels",
        "mode.mapping",
        "mode.library",
        "mode.palette",
        "mode.settings",
        "mode.help",
        "mode.counter",
        "mode.latency",
        // ---- Rack
        "rack.channel-chain",
        "rack.channel-open-panel",
        "rack.channel-menu",
        "rack.channel-route",
        "rack.channel-sends",
        "rack.add-plugin",
        "rack.meter-in",
        "rack.meter-out",
        "rack.trim",
        "rack.mute",
        "rack.solo",
        "rack.bypass-chain",
        "rack.card",
        "rack.card-bypass",
        // WS-155: el ojo (Rack y Cadena comparten texto)
        "plugin.eye",
        "plugin.eye-noeditor",
        "plugin.eye-unavailable",
        "plugin.eye-panic-hidden",
        "plugin.eye-panic-over",
        "topbar.panic-hidden",
        "rack.more-card",
        "rack.mini-more",
        "rack.mini-open-all",
        "rack.param",
        "rack.output",
        "rack.bank",
        "rack.overview",
        "rack.overview-tile",
        "rack.overview-clear",
        "rack.bank-all",
        "notice.action",
        "notice.close",
        "notice.copy",
        "notice.done",
        "notice.panel", // ---- Cadena
        "chain.canvas",
        "chain.node-bypass",
        "chain.prev",
        "chain.next",
        "chain.back",
        "chain.to-linear",
        "chain.zoom-out",
        "chain.zoom-in",
        "chain.fit",
        "chain.thumbs",
        "chain.help",
        "chain.remove-channel",
        "chain.add-plugin",
        "chain.column",
        "chain.col-route",
        "chain.route-group",
        "chain.route-group-off",
        "chain.route-new-group",
        "chain.col-fader",
        "chain.col-fader-value",
        "chain.col-send-fader",
        "chain.col-send-value",
        "chain.col-send-tap",
        "chain.col-send-more",
        "chain.col-send-mute",
        "chain.col-send-open",
        "chain.col-send-remove",
        "chain.col-key-remove",
        "chain.add-effect-bus",
        "chain.receives",
        "chain.receives-close",
        "chain.recv-send-open",
        "chain.side-open",
        "chain.side-connect",
        "chain.side-options",
        "chain.side-edge-remove",
        "chain.node-parallel",
        "chain.node-after",
        "chain.node-key",
        "chain.node-patch",
        "chain.key-port",
        "chain.key-option",
        "chain.key-option-off",
        "chain.choice-option",
        "chain.tap-option",
        "chain.choice-option-off",
        "chain.choice-cancel",
        "chain.help-close",
        // ---- Cues
        "cues.save",
        "cues.rename",
        "cues.rename-ok",
        "cues.rename-cancel",
        "cues.rename-editor",
        "cues.prev",
        "cues.next",
        "cues.recall",
        "cues.update",
        "cues.delete",
        "cues.colour",
        "cues.no-colour",
        "cues.channel",
        "cues.program",
        "cues.assign",
        "cues.clear",
        "cues.show-all",
        "cues.triggers",
        "cues.key",
        "cues.key-clear",
        "cues.key-reassign",
        "cues.key-cancel",
        "cues.row",
        "cues.row-recall",
        // ---- Canales
        "channels.row",
        "channels.tab-channels",
        "channels.tab-device",
        "channels.add-channel",
        "channels.add-bus",
        "channels.rename",
        "channels.colour",
        "channels.colour-custom",
        "channels.trim-down",
        "channels.trim-up",
        "channels.trim-reset",
        "channels.mute",
        "channels.solo",
        "channels.input",
        "channels.output",
        "channels.open-chain",
        "channels.move-up",
        "channels.move-down",
        "channels.remove",
        // ---- Dispositivo
        "io.back",
        "io.device-row",
        "io.backend",
        "io.rescan",
        "io.detail",
        "io.rate",
        "io.buffer",
        "io.budget",
        "io.xruns",
        "io.reset",
        "io.loopback",
        "io.cancel-loopback",
        "io.export",
        "io.export-as",
        // ---- WS-252 (c): bus de escucha (por dónde suenan los solos)
        "io.listen",
        "io.listen-output",
        "io.listen-point",
        "io.listen-level",
        "io.patch-in",
        "io.patch-out",
        // ---- Mapping
        "mapping.filter",
        "mapping.all-sources",
        "mapping.source-chip",
        "mapping.unassigned",
        "mapping.settings-link",
        "mapping.channel-select",
        "mapping.source-select",
        "mapping.add",
        "mapping.cancel-learn",
        "mapping.reassign",
        "mapping.reassign-cancel",
        "mapping.row-learn",
        "mapping.row-remove",
        "mapping.row-range",
        "mapping.range-from",
        "mapping.range-to",
        "mapping.range-inverted",
        "mapping.range-accept",
        "mapping.range-cancel",
        "mapping.add-back",
        "mapping.add-cancel",
        "mapping.add-search",
        "mapping.add-action",
        "mapping.add-target",
        "mapping.add-midi-channel",
        "mapping.add-number",
        "mapping.add-kind-cc",
        "mapping.add-kind-note",
        "mapping.add-kind-pc",
        "mapping.add-learn",
        "mapping.add-manual",
        // ---- Pantalla de plugin
        "plugin.back",
        "plugin.previous",
        "plugin.next",
        "plugin.bypass",
        "plugin.editor",
        "plugin.params",
        "plugin.float",
        "plugin.close-all",
        "plugin.more",
        "plugin.reset-keys",
        "plugin.listen",
        "plugin.ab-a",
        "plugin.ab-b",
        "plugin.copy-ab",
        "plugin.open-all",
        "plugin.clear-search",
        "plugin.search",
        "plugin.add-first",
        "plugin.dock-back",
        "panel.chain-column",
        "panel.chain-fold-auto",
        "panel.channel-fold",
        "panel.channel-fold-auto",
        "panel.fader-edge",
        "panel.input-listen",
        "panel.input-strip",
        "panel.input-strip-value",
        "panel.input-strip-fader",
        "panel.input-strip-meter",
        "chain.node-gain-line",
        "chain.node-route",
        "chain.col-gain",
        "chain.col-gain-value",
        "panel.chain-card",
        "panel.chain-card-bypass",
        "panel.chain-fold",
        "panel.chain-rail",
        "panel.chain-add",
        "panel.channel-column",
        "panel.channel-meters",
        "panel.channel-fader",
        "panel.channel-mute",
        "plugin.tab",
        "plugin.channel-tab",
        "plugin.tab-more",
        "plugin.tab-add",
        "plugin.param",
        "plugin.section-key",
        "plugin.section-group",
        // ---- Biblioteca de plugins
        "library.close",
        "library.search",
        "library.clear-search",
        "library.filters",
        "library.clear-filters",
        "library.tab-plugins",
        "library.tab-failed",
        "library.tab-templates",
        "library.collection",
        "library.preview-collection",
        "library.choose",
        "library.choose-stay",
        "library.cancel-insert",
        "library.add-to-channel",
        "library.scan",
        "library.scan-all",
        "library.cancel-scan",
        "library.folders",
        "library.card",
        "library.chip-format",
        "library.chip-vendor",
        "library.chip-category",
        "library.chip-favorites",
        "library.chip-recent",
        "library.chip-latency",
        "library.chip-sort",
        "library.template-apply",
        // ---- Panel de cortes de audio (WS-153 c)
        "cortes.panel",
        "cortes.avisos",
        "cortes.cerrar",
        "cortes.reset",
        "cortes.desde",
        "cortes.causa.overload",
        "cortes.causa.late",
        "cortes.causa.driver",
        "cortes.startup",
        "cortes.interrupciones",
        "cortes.ultimo",
        "cortes.consejo",
        "cortes.historial",
        "cortes.filtro",
        "cortes.exportar",
        "cortes.copiar",
        "cortes.irdispositivo",
        // ---- Pestañas del panel de cortes (los textos de «Procesos» son de la edición de pago)
        "cortes.pestana",
        // ---- Descripciones de sección
        "rack.channel-header",
        "rack.plugin-zone",
        "chain.inspector",
        "cues.list",
        "mapping.table",
        "io.panel",
        "stepper.minus10",
        "stepper.minus1",
        "stepper.plus1",
        "stepper.plus10",
        // ---- Texto
        "entry.name",
        "entry.description",
        "entry.confirm",
        "entry.cancel",
        // ---- WS-160: Ajustes, paleta de comandos, emparejado del remoto, diálogo de cierre y franja de conexión
        "settings.close",
        "settings.section-midi",
        "settings.section-tablet",
        "settings.section-appearance",
        "settings.section-language",
        "settings.section-plugins",
        "settings.section-data",
        "settings.midi-none",
        "settings.midi-device",
        "settings.midi-refresh",
        "settings.midi-mapping",
        "settings.tablet-pairing",
        "settings.language-option",
        "settings.language-confirm",
        "settings.language-cancel",
        "settings.density-compact",
        "settings.density-normal",
        "settings.density-touch",
        "settings.theme-estudio",
        "settings.theme-escenario",
        "settings.theme-consola",
        "settings.theme-dark",
        "settings.theme-light",
        "settings.scale-normal",
        "settings.scale-large",
        "settings.scale-xlarge",
        "settings.thumbs-yes",
        "settings.thumbs-no",
        "settings.motion-yes",
        "settings.motion-no",
        "settings.compact-yes",
        "settings.compact-no",
        "settings.folder-remove",
        "settings.folder-add",
        "settings.folder-scan",
        "settings.collection-rename",
        "settings.collection-remove",
        "settings.collection-item-remove",
        "settings.collection-new",
        "settings.template-rename",
        "settings.template-remove",
        "settings.template-import",
        "settings.template-reveal",
        "settings.data-copy-dir",
        "settings.data-copy-session",
        "settings.data-notices",
        "settings.diag-export",
        "settings.diag-save-as",
        "palette.search",
        "palette.rows",
        "pairing.close",
        "pairing.toggle",
        "pairing.address",
        "pairing.token",
        "close.save",
        "close.discard",
        "close.quit",
        "close.cancel",
        "close.session-save",
        "close.session-discard",
        "close.revert",
        "close.restart",
        "shell.menubar",
        "settings.data-reveal-session",
        "shell.retry",
        "shell.report-folder",
    };
    return t;
}

/// La tabla con el texto resuelto. El vector no cambia de tamaño (las posiciones y los punteros a sus entradas valen
/// siempre); `refresh` vuelve a leer el texto del catálogo, así un cambio de idioma o de carpeta de usuario se ve en la
/// siguiente consulta. Sólo reasigna el texto si cambió: las vistas ya entregadas siguen siendo válidas mientras el
/// idioma no cambie. Sólo el hilo de mensajes (como toda la biblioteca de idiomas).
struct Table
{
    std::vector<std::string> texts;
    std::vector<Entry> entries;
};

Table& storage()
{
    static Table t = []
    {
        Table built;
        const auto& all = ids();
        built.texts.assign(all.size(), std::string());
        built.entries.reserve(all.size());
        for (std::size_t i = 0; i < all.size(); ++i)
            built.entries.push_back({all[i], std::string_view()});
        return built;
    }();
    return t;
}

void refresh(std::size_t index)
{
    auto& t = storage();
    // i18n-keys: help.*
    auto text = i18n::tr("help." + std::string(t.entries[index].id));
    if (text != t.texts[index] || t.entries[index].text.data() != t.texts[index].data())
    {
        t.texts[index] = std::move(text);
        t.entries[index].text = t.texts[index];
    }
}

const std::vector<Entry>& table()
{
    for (std::size_t i = 0; i < storage().entries.size(); ++i)
        refresh(i);
    return storage().entries;
}
} // namespace

const std::vector<Entry>& entries()
{
    return table();
}

namespace
{
/// Núcleo de la tabla: índice por id de las entradas de core.
const std::unordered_map<std::string_view, const Entry*>& coreIndex()
{
    static const std::unordered_map<std::string_view, const Entry*> index = []
    {
        std::unordered_map<std::string_view, const Entry*> m;
        for (const auto& e : table())
            m.emplace(e.id, &e);
        return m;
    }();
    return index;
}

/// Entradas contribuidas por las extensiones (WS-190 b). unordered_map: los punteros a sus valores sobreviven a un
/// rehash. Sólo el hilo de mensajes.
std::unordered_map<std::string_view, Entry>& contributed()
{
    static std::unordered_map<std::string_view, Entry> m;
    return m;
}
} // namespace

const Entry* find(std::string_view id)
{
    const auto& index = coreIndex();
    if (const auto it = index.find(id); it != index.end())
    {
        refresh(static_cast<std::size_t>(it->second - storage().entries.data()));
        return it->second;
    }
    const auto& extra = contributed();
    const auto it = extra.find(id);
    return it == extra.end() ? nullptr : &it->second;
}

bool registerEntries(const std::vector<Entry>& entries)
{
    std::vector<std::string_view> batch;
    for (const auto& e : entries)
    {
        const bool repeated = std::find(batch.begin(), batch.end(), e.id) != batch.end();
        if (e.id.empty() || repeated || find(e.id) != nullptr)
        {
            juce::Logger::writeToLog("ui.help: texto de ayuda rechazado, el id «" +
                                     juce::String::fromUTF8(e.id.data(), static_cast<int>(e.id.size())) +
                                     "» ya existe o se repite: no se añade ninguna entrada del lote");
            return false;
        }
        batch.push_back(e.id);
    }
    for (const auto& e : entries)
        contributed().emplace(e.id, e);
    return true;
}

void unregisterEntries(const std::vector<Entry>& entries)
{
    for (const auto& e : entries)
        contributed().erase(e.id);
}

std::vector<Entry> registeredEntries()
{
    std::vector<Entry> out;
    for (const auto& [id, entry] : contributed())
        out.push_back(entry);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
    return out;
}

void set(juce::Component& c, std::string_view id)
{
    c.getProperties().set(kProperty, juce::String(std::string(id)));
}

void clear(juce::Component& c)
{
    c.getProperties().remove(kProperty);
}

juce::String idOf(const juce::Component& c)
{
    return c.getProperties()[kProperty].toString();
}

juce::Component* ownerOf(juce::Component* c)
{
    for (; c != nullptr; c = c->getParentComponent())
        if (c->getProperties().contains(kProperty))
            return c;
    return nullptr;
}

juce::String textFor(const juce::Component* c)
{
    auto* owner = ownerOf(const_cast<juce::Component*>(c));
    if (owner == nullptr)
        return {};
    const auto id = idOf(*owner).toStdString();
    const auto* entry = find(id);
    return entry == nullptr ? juce::String()
                            : juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size()));
}
} // namespace backlinedsp::ui::help
