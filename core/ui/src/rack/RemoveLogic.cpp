#include "backlinedsp/ui/rack/RemoveLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
const ChannelView* findView(const RackState& rack, ChannelId id)
{
    for (const auto& c : rack.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

std::string nameOf(const RackState& rack, ChannelId id)
{
    const auto* c = findView(rack, id);
    return c != nullptr ? c->name : std::string("?");
}

std::vector<std::string> namesOf(const RackState& rack, const std::vector<ChannelId>& ids)
{
    std::vector<std::string> out;
    for (const auto id : ids)
        out.push_back(nameOf(rack, id));
    return out;
}

/// Adónde pasa un canal que salía por el bus que se quita: el grupo (etiqueta de la tira) y/o las salidas físicas.
/// Vacío si se queda sin salida. «Sal 1-2» viene del catálogo del Rack y el «+» es una plantilla propia.
std::string destinationText(const std::string& group, const std::vector<int>& physical)
{
    if (physical.empty())
        return group;
    const auto ports = outputCaption(physical);
    return group.empty() ? ports : i18n::tr("app.channels.remove.destBoth", {{"group", group}, {"ports", ports}});
}
} // namespace

std::string joinNames(const std::vector<std::string>& names)
{
    return i18n::list(names); // «A», «A y B», «A, B y C» (el conector sale del catálogo del idioma)
}

RemovePlan planChannelRemoval(const RackState& rack, ChannelId channel)
{
    RemovePlan plan;
    plan.channel = channel;
    const auto* view = findView(rack, channel);
    if (view == nullptr)
    {
        plan.block = RemoveBlock::NotFound;
        plan.actionText = i18n::tr("app.channels.remove.action.channel");
        plan.blockReason = i18n::tr("app.channels.remove.notFound");
        return plan;
    }
    plan.bus = view->bus;
    plan.name = view->name;
    plan.actionText =
        view->bus ? i18n::tr("app.channels.remove.action.bus") : i18n::tr("app.channels.remove.action.channel");
    plan.doneText = view->bus ? i18n::tr("app.channels.remove.done.bus") : i18n::tr("app.channels.remove.done.channel");
    plan.sendCount = static_cast<int>(view->sendSources.size());
    plan.keyCount = static_cast<int>(view->keySources.size());
    plan.pluginCount = static_cast<int>(view->slots.size());

    if (rack.showMode)
    {
        plan.block = RemoveBlock::ShowMode;
        plan.blockReason =
            view->bus ? i18n::tr("app.channels.remove.blocked.bus") : i18n::tr("app.channels.remove.blocked.channel");
        return plan;
    }
    plan.block = RemoveBlock::None;
    // WS-166 (b): los canales que salen por este bus (D8): siguen por su grupo y/o sus salidas físicas.
    // Como el motor (`purgeChannelRouting`, WS-164): cada canal toma el grupo del bus quitado y, SÓLO si no tenía
    // salida física propia, las del bus; si ya tenía (otro cliente le dejó `out` y `outBus` a la vez) conserva las
    // suyas.
    std::vector<std::string> outNames, outDest;
    const std::string heirBus = view->outBus.isValid() && view->outBus != channel && findView(rack, view->outBus)
                                    ? rackChannelLabel(rack, view->outBus)
                                    : std::string();
    for (const auto id : channelsOutTo(rack, channel))
    {
        outNames.push_back(rackChannelLabel(rack, id));
        const auto* member = findView(rack, id);
        const std::string group = id == view->outBus ? std::string() : heirBus; // un grupo no sale por sí mismo
        const auto& physical = member != nullptr && !member->out.empty() ? member->out : view->out;
        outDest.push_back(destinationText(group, physical));
    }
    plan.outCount = static_cast<int>(outNames.size());
    const bool sameDest =
        std::all_of(outDest.begin(), outDest.end(), [&](const std::string& d) { return d == outDest[0]; });
    if (plan.outCount > 0)
        plan.outHeirs = outDest[0]; // el destino común, o el del primero si difieren (el texto los dice uno a uno)
    plan.needsConfirm = plan.sendCount > 0 || plan.keyCount > 0 || plan.pluginCount > 0 || plan.outCount > 0;

    plan.confirmTitle = view->bus ? i18n::tr("app.channels.remove.title.bus", {{"name", plan.name}})
                                  : i18n::tr("app.channels.remove.title.channel", {{"name", plan.name}});
    const auto add = [&plan](const std::string& sentence)
    {
        if (!plan.confirmDetail.empty())
            plan.confirmDetail += " ";
        plan.confirmDetail += sentence;
    };
    if (plan.sendCount > 0)
        add(i18n::tr("app.channels.remove.sends",
                     {{"count", plan.sendCount}, {"names", joinNames(namesOf(rack, view->sendSources))}}));
    if (plan.outCount > 0)
    {
        // Los nombres de canal son datos: se unen con comas, sin traducir. El destino, si no hay, es una frase del
        // catálogo que entra como argumento.
        const auto where = [](const std::string& d)
        { return d.empty() ? i18n::tr("app.channels.remove.noOutput") : d; };
        std::string names;
        if (sameDest)
        {
            for (std::size_t i = 0; i < outNames.size(); ++i)
                names += (i == 0 ? "" : ", ") + outNames[i];
            add(i18n::tr("app.channels.remove.outsSame",
                         {{"count", plan.outCount}, {"names", names}, {"dest", where(outDest[0])}}));
        }
        else // destinos distintos: uno a uno
        {
            for (std::size_t i = 0; i < outNames.size(); ++i)
                names += (i == 0 ? "" : ", ") +
                         i18n::tr("app.channels.remove.outItem", {{"name", outNames[i]}, {"dest", where(outDest[i])}});
            add(i18n::tr("app.channels.remove.outEach", {{"names", names}}));
        }
    }
    if (plan.keyCount > 0)
        add(i18n::tr("app.channels.remove.keys",
                     {{"count", plan.keyCount}, {"names", joinNames(namesOf(rack, view->keySources))}}));
    if (plan.pluginCount > 0)
        add(i18n::tr("app.channels.remove.plugins", {{"count", plan.pluginCount}}));
    return plan;
}

std::vector<ChoiceEntry> removeConfirmEntries(const RemovePlan& plan)
{
    ChoiceEntry keep;
    keep.id = "remove-keep";
    keep.text = i18n::tr("app.channels.remove.keep");
    ChoiceEntry yes;
    yes.id = "remove-confirm";
    yes.text = plan.actionText;
    return {keep, yes};
}

std::vector<ChoiceEntry> channelMenuEntries(const RemovePlan& plan)
{
    ChoiceEntry e;
    e.id = "remove-channel";
    e.text = plan.actionText;
    e.dimmed = !plan.allowed();
    return {e};
}

ChannelId channelAfterRemoval(const RackState& rack, ChannelId removed)
{
    const auto& ch = rack.channels;
    for (std::size_t i = 0; i < ch.size(); ++i)
        if (ch[i].id == removed)
        {
            if (i > 0)
                return ch[i - 1].id;
            return ch.size() > 1 ? ch[1].id : ChannelId{};
        }
    return ch.empty() ? ChannelId{} : ch.front().id;
}
} // namespace backlinedsp::ui
