#include "backlinedsp/ui/rack/RemoveLogic.h"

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

std::string plural(int n, const char* one, const char* many)
{
    return std::to_string(n) + " " + (n == 1 ? one : many);
}
} // namespace

std::string joinNames(const std::vector<std::string>& names)
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        if (i > 0)
            out += i + 1 == names.size() ? " y " : ", ";
        out += names[i];
    }
    return out;
}

RemovePlan planChannelRemoval(const RackState& rack, ChannelId channel)
{
    RemovePlan plan;
    plan.channel = channel;
    const auto* view = findView(rack, channel);
    if (view == nullptr)
    {
        plan.block = RemoveBlock::NotFound;
        plan.actionText = "Quitar canal";
        plan.blockReason = "El canal ya no existe";
        return plan;
    }
    plan.bus = view->bus;
    plan.name = view->name;
    plan.actionText = view->bus ? "Quitar bus" : "Quitar canal";
    plan.doneText = view->bus ? "Bus quitado" : "Canal quitado";
    plan.sendCount = static_cast<int>(view->sendSources.size());
    plan.keyCount = static_cast<int>(view->keySources.size());
    plan.pluginCount = static_cast<int>(view->slots.size());

    if (rack.showMode)
    {
        plan.block = RemoveBlock::ShowMode;
        plan.blockReason = std::string(plan.actionText) + " est\xC3\xA1 bloqueado en modo SHOW";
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
        std::string dest = id == view->outBus ? std::string() : heirBus; // un grupo no sale por sí mismo
        const auto& physical = member != nullptr && !member->out.empty() ? member->out : view->out;
        if (!physical.empty())
            dest += (dest.empty() ? "" : " + ") + outputCaption(physical);
        outDest.push_back(dest);
    }
    plan.outCount = static_cast<int>(outNames.size());
    const bool sameDest =
        std::all_of(outDest.begin(), outDest.end(), [&](const std::string& d) { return d == outDest[0]; });
    if (plan.outCount > 0)
        plan.outHeirs = outDest[0]; // el destino común, o el del primero si difieren (el texto los dice uno a uno)
    plan.needsConfirm = plan.sendCount > 0 || plan.keyCount > 0 || plan.pluginCount > 0 || plan.outCount > 0;

    plan.confirmTitle = std::string("\xC2\xBFQuitar ") + (plan.bus ? "el bus " : "el canal ") + plan.name + "?";
    const auto add = [&plan](const std::string& sentence)
    {
        if (!plan.confirmDetail.empty())
            plan.confirmDetail += " ";
        plan.confirmDetail += sentence;
    };
    if (plan.sendCount > 0)
        add(plural(plan.sendCount, "env\xC3\xADo", "env\xC3\xADos") + " de " +
            joinNames(namesOf(rack, view->sendSources)) +
            (plan.sendCount == 1 ? " se quitar\xC3\xA1." : " se quitar\xC3\xA1n."));
    if (plan.outCount > 0)
    {
        const auto where = [](const std::string& d) { return d.empty() ? std::string("quedarse sin salida") : d; };
        std::string names;
        if (sameDest)
        {
            for (std::size_t i = 0; i < outNames.size(); ++i)
                names += (i == 0 ? "" : ", ") + outNames[i];
            add("Salen por él: " + names + "; " + (plan.outCount == 1 ? "pasará" : "pasarán") + " a " +
                where(outDest[0]) + ".");
        }
        else // destinos distintos: uno a uno
        {
            for (std::size_t i = 0; i < outNames.size(); ++i)
                names += (i == 0 ? "" : ", ") + outNames[i] + " (pasa a " + where(outDest[i]) + ")";
            add("Salen por él: " + names + ".");
        }
    }
    if (plan.keyCount > 0)
        add(plural(plan.keyCount, "cable key", "cables key") + " de " + joinNames(namesOf(rack, view->keySources)) +
            (plan.keyCount == 1 ? " se quitar\xC3\xA1." : " se quitar\xC3\xA1n."));
    if (plan.pluginCount > 0)
        add(plural(plan.pluginCount, "plugin", "plugins") +
            (plan.pluginCount == 1 ? " se descargar\xC3\xA1." : " se descargar\xC3\xA1n."));
    return plan;
}

std::vector<ChoiceEntry> removeConfirmEntries(const RemovePlan& plan)
{
    ChoiceEntry keep;
    keep.id = "remove-keep";
    keep.text = "Mantener";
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
