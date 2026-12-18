#include "backlinedsp/ui/extension/ExtensionRegistry.h"

#include <algorithm>
#include <unordered_set>

namespace backlinedsp::ui::ext
{
namespace
{
template <class Contribution, class Getter>
std::vector<Resolved<Contribution>> resolve(const UiExtensions& extensions, const ExtensionRegistry& registry,
                                            Getter get, const std::function<void(std::string)>& reject,
                                            const char* kind)
{
    std::vector<Resolved<Contribution>> out;
    std::unordered_set<std::string> seen;
    for (const auto& extension : extensions)
    {
        const auto availability = registry.effectiveAvailability(*extension);
        if (availability == Availability::Hidden)
            continue;
        const auto lock = availability == Availability::Locked ? extension->lockInfo() : LockInfo{};
        for (auto& contribution : get(*extension))
        {
            if (!seen.insert(contribution.id).second)
            {
                reject(std::string(kind) + " repetida «" + contribution.id + "» (extensión «" +
                       std::string(extension->id()) + "»): se queda la primera");
                continue;
            }
            Resolved<Contribution> r;
            r.owner = extension.get();
            r.availability = availability;
            r.lock = lock;
            r.contribution = std::move(contribution);
            out.push_back(std::move(r));
        }
    }
    return out;
}
} // namespace

ExtensionRegistry::ExtensionRegistry(UiExtensions extensions)
{
    std::unordered_set<std::string> ids;
    for (auto& extension : extensions)
    {
        if (!extension)
        {
            reject("extensión nula: se ignora");
            continue;
        }
        if (!ids.insert(std::string(extension->id())).second)
        {
            reject("extensión repetida «" + std::string(extension->id()) + "»: se queda la primera");
            continue;
        }
        extensions_.push_back(std::move(extension));
    }
}

ExtensionRegistry::~ExtensionRegistry()
{
    detach();
}

void ExtensionRegistry::rejectOnce(std::string message)
{
    if (std::find(rejected_.begin(), rejected_.end(), message) == rejected_.end())
        reject(std::move(message));
}

void ExtensionRegistry::reject(std::string message)
{
    juce::Logger::writeToLog("ui.extension: " + juce::String::fromUTF8(message.c_str()));
    rejected_.push_back(std::move(message));
}

UiExtension* ExtensionRegistry::find(std::string_view id) const noexcept
{
    for (const auto& extension : extensions_)
        if (extension->id() == id)
            return extension.get();
    return nullptr;
}

void ExtensionRegistry::attach(ExtensionContext& context)
{
    if (attached_)
        return;
    attached_ = true;
    context_ = &context;
    hiddenAtAttach_.assign(extensions_.size(), false);
    hotHiddenNoted_.assign(extensions_.size(), false);
    attachedExt_.assign(extensions_.size(), false);
    helpOf_.assign(extensions_.size(), {});
    for (std::size_t i = 0; i < extensions_.size(); ++i)
        hiddenAtAttach_[i] = extensions_[i]->availability() == Availability::Hidden;
    for (std::size_t i = 0; i < extensions_.size(); ++i)
        if (!hiddenAtAttach_[i])
            attachOne(i);
    signature_ = signature(); // WS-269: lo que se ve tras adjuntar es el punto de partida de handleChange
}

void ExtensionRegistry::detach()
{
    if (!attached_)
        return;
    attached_ = false;
    for (std::size_t i = 0; i < attachedExt_.size(); ++i)
        detachOne(i); // cada extensión adjuntada, una sola vez, también si ahora dice Hidden
    context_ = nullptr;
}

void ExtensionRegistry::attachOne(std::size_t i)
{
    const auto& extension = extensions_[i];
    // Los textos de ayuda entran antes de que se cree ninguna vista (las vistas los usan al marcarse).
    auto entries = extension->helpEntries();
    if (!entries.empty())
    {
        if (help::registerEntries(entries))
            helpOf_[i] = std::move(entries);
        else
            reject("ayuda rechazada de la extensión «" + std::string(extension->id()) +
                   "»: algún id ya existe o se repite");
    }
    attachedExt_[i] = true;
    extension->attach(*context_);
}

void ExtensionRegistry::detachOne(std::size_t i)
{
    if (!attachedExt_[i])
        return;
    attachedExt_[i] = false;
    extensions_[i]->detach();
    help::unregisterEntries(helpOf_[i]);
    helpOf_[i].clear();
}

Availability ExtensionRegistry::effectiveAvailability(const UiExtension& extension) const noexcept
{
    const auto live = extension.availability();
    if (!attached_)
        return live;
    std::size_t index = 0;
    for (; index < extensions_.size(); ++index)
        if (extensions_[index].get() == &extension)
            break;
    if (index >= hiddenAtAttach_.size())
        return live;
    if (hiddenAtAttach_[index])
        return Availability::Hidden; // se decidió al adjuntar
    return live == Availability::Hidden ? Availability::Locked : live;
}

std::string ExtensionRegistry::signature() const
{
    std::string out;
    for (const auto& extension : extensions_)
    {
        const auto availability = effectiveAvailability(*extension);
        out += std::to_string(static_cast<int>(availability));
        out += '\x1f';
        if (availability == Availability::Locked)
        {
            const auto lock = extension->lockInfo();
            for (const auto* field : {&lock.title, &lock.reason, &lock.actionLabel, &lock.actionId, &lock.line,
                                      &lock.badge, &lock.actionHelpId})
            {
                out += *field;
                out += '\x1f';
            }
        }
        out += '\x1e';
    }
    return out;
}

void ExtensionRegistry::redecideHidden()
{
    if (!attached_ || context_ == nullptr)
        return;
    for (std::size_t i = 0; i < extensions_.size(); ++i)
    {
        const bool nowHidden = extensions_[i]->availability() == Availability::Hidden;
        if (nowHidden == hiddenAtAttach_[i])
            continue;
        if (nowHidden) // adjuntada que pasa a oculta: `detach` y fuera su ayuda
        {
            hiddenAtAttach_[i] = true;
            detachOne(i);
        }
        else // oculta que pasa a visible: ayuda y `attach` antes de que se cree ninguna vista suya
        {
            hiddenAtAttach_[i] = false;
            attachOne(i);
        }
    }
    hotHiddenNoted_.assign(extensions_.size(), false);
    signature_ = signature();
}

bool ExtensionRegistry::handleChange(const RackChange& change)
{
    for (std::size_t i = 0; i < extensions_.size(); ++i)
    {
        const bool tracked = attached_ && i < hiddenAtAttach_.size();
        if (tracked && hiddenAtAttach_[i])
        {
            // Oculta al adjuntar: no recibe nada y sigue oculta; si ahora dice otra cosa, se anota una vez.
            if (!hotHiddenNoted_[i] && extensions_[i]->availability() != Availability::Hidden)
            {
                hotHiddenNoted_[i] = true;
                reject("extensión «" + std::string(extensions_[i]->id()) +
                       "»: estaba oculta al adjuntar y sigue oculta (Hidden se decide al adjuntar)");
            }
            continue;
        }
        extensions_[i]->handleChange(change);
        if (tracked && !hotHiddenNoted_[i] && extensions_[i]->availability() == Availability::Hidden)
        {
            hotHiddenNoted_[i] = true;
            reject("extensión «" + std::string(extensions_[i]->id()) +
                   "»: pasó a Hidden en caliente; se trata como Locked (Hidden se decide al adjuntar)");
        }
    }
    auto next = signature();
    if (next == signature_)
        return false;
    signature_ = std::move(next);
    return true;
}

std::vector<Resolved<CutsTabContribution>> ExtensionRegistry::cutsTabs()
{
    return resolve<CutsTabContribution>(
        extensions_, *this, [](UiExtension& e) { return e.cutsTabs(); },
        [this](std::string m) { reject(std::move(m)); }, "pestaña");
}

std::vector<Resolved<LayerContribution>> ExtensionRegistry::layers()
{
    return resolve<LayerContribution>(
        extensions_, *this, [](UiExtension& e) { return e.layers(); }, [this](std::string m) { reject(std::move(m)); },
        "capa");
}

std::vector<Resolved<SettingsContribution>> ExtensionRegistry::settingsSections()
{
    return resolve<SettingsContribution>(
        extensions_, *this, [](UiExtension& e) { return e.settingsSections(); },
        [this](std::string m) { reject(std::move(m)); }, "sección de Ajustes");
}

std::vector<PaletteCommand> ExtensionRegistry::paletteCommands(bool linkAlive, bool showMode)
{
    std::vector<PaletteCommand> out;
    const auto all = resolve<PaletteContribution>(
        extensions_, *this, [](UiExtension& e) { return e.paletteCommands(); },
        [this](std::string m) { reject(std::move(m)); }, "entrada de paleta");
    for (const auto& r : all)
    {
        if (r.contribution.needsLink && !linkAlive)
            continue;
        if (showMode && !r.contribution.allowedInShow)
            continue;
        PaletteCommand command;
        command.action = PaletteAction::Extension;
        if (r.availability == Availability::Locked)
        {
            command.dimmed = true; // WS-269: atenuada, con el rótulo de la extensión a la derecha
            command.hint = r.lock.badge;
        }
        command.title = r.contribution.title;
        command.alias = r.contribution.alias;
        command.extensionId = r.contribution.id;
        out.push_back(std::move(command));
    }
    return out;
}

bool ExtensionRegistry::runPaletteCommand(std::string_view contributionId, ExtensionContext& context)
{
    const auto all = resolve<PaletteContribution>(
        extensions_, *this, [](UiExtension& e) { return e.paletteCommands(); }, [](std::string) {},
        "entrada de paleta");
    for (const auto& r : all)
    {
        if (r.contribution.id != contributionId)
            continue;
        if (r.availability == Availability::Locked && !r.contribution.readOnlyWhenLocked)
        {
            std::string text = r.lock.line;
            if (text.empty())
            {
                text = r.lock.title;
                if (!r.lock.reason.empty())
                    text += (text.empty() ? "" : ". ") + r.lock.reason;
            }
            context.showNotice({NoticeKind::Warning, text}, 8000);
            return true;
        }
        if (r.contribution.run)
            r.contribution.run(context);
        return true;
    }
    return false;
}

namespace
{
bool validMenuTarget(MenuTarget target) noexcept
{
    return static_cast<std::uint8_t>(target) <= static_cast<std::uint8_t>(MenuTarget::Help);
}

/// La frase de la explicación de un bloqueo (la misma para la paleta y para el menú).
std::string lockText(const LockInfo& lock)
{
    std::string text = lock.line;
    if (text.empty())
    {
        text = lock.title;
        if (!lock.reason.empty())
            text += (text.empty() ? "" : ". ") + lock.reason;
    }
    return text;
}
} // namespace

std::vector<ExtensionMenuEntry> ExtensionRegistry::menuEntries()
{
    std::vector<ExtensionMenuEntry> out;
    const auto all = resolve<MenuContribution>(
        extensions_, *this, [](UiExtension& e) { return e.menuEntries(); },
        [this](std::string m) { rejectOnce(std::move(m)); }, "entrada de menú");
    for (const auto& r : all)
    {
        if (!validMenuTarget(r.contribution.menu))
        {
            // Se consulta en cada refresco de la shell: el aviso se anota una sola vez.
            rejectOnce("entrada de menú «" + r.contribution.id + "»: menú de destino fuera de rango; se descarta");
            continue;
        }
        ExtensionMenuEntry entry;
        entry.id = r.contribution.id;
        entry.title = r.contribution.title;
        entry.menu = static_cast<int>(r.contribution.menu);
        entry.needsLink = r.contribution.needsLink;
        entry.allowedInShow = r.contribution.allowedInShow;
        entry.badge = r.contribution.badge;
        if (r.availability == Availability::Locked)
        {
            entry.locked = true;
            if (entry.badge.empty())
                entry.badge = r.lock.badge;
        }
        out.push_back(std::move(entry));
    }
    return out;
}

bool ExtensionRegistry::runMenuEntry(std::string_view contributionId, ExtensionContext& context)
{
    const auto all = resolve<MenuContribution>(
        extensions_, *this, [](UiExtension& e) { return e.menuEntries(); }, [](std::string) {}, "entrada de menú");
    for (const auto& r : all)
    {
        if (r.contribution.id != contributionId || !validMenuTarget(r.contribution.menu))
            continue;
        if (r.availability == Availability::Locked && !r.contribution.readOnlyWhenLocked)
        {
            context.showNotice({NoticeKind::Warning, lockText(r.lock)}, 8000);
            return true;
        }
        if (r.contribution.run)
            r.contribution.run(context);
        return true;
    }
    return false;
}

std::vector<CortesTabSpec> cutsTabSpecs(ExtensionRegistry& registry, ExtensionContext& context)
{
    std::vector<CortesTabSpec> specs;
    auto* ctx = &context;
    for (auto& resolved : registry.cutsTabs())
    {
        CortesTabSpec spec;
        spec.id = resolved.contribution.id;
        spec.title = resolved.contribution.title;
        spec.accessibleName = resolved.contribution.accessibleName;
        spec.helpId = resolved.contribution.helpId;
        spec.availability = resolved.availability;
        spec.lock = resolved.lock;
        spec.readOnlyWhenLocked = resolved.contribution.readOnlyWhenLocked;
        spec.create = [create = resolved.contribution.create, ctx]() -> std::unique_ptr<ExtensionView>
        { return create ? create(*ctx) : nullptr; };
        spec.runAction = [owner = resolved.owner, ctx](const std::string& actionId)
        { owner->runAction(actionId, *ctx); };
        specs.push_back(std::move(spec));
    }
    return specs;
}

std::string ExtensionRegistry::cutDetail(const CutEntry& entry) const
{
    std::string out;
    for (const auto& extension : extensions_)
    {
        if (effectiveAvailability(*extension) != Availability::Available)
            continue;
        const auto text = extension->cutDetail(entry);
        if (text.empty())
            continue;
        if (!out.empty())
            out += '\n';
        out += text;
    }
    return out;
}
} // namespace backlinedsp::ui::ext
