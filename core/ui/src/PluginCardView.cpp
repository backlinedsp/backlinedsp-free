#include "backlinedsp/ui/PluginCardView.h"

namespace backlinedsp::ui
{
PluginCardModel makeCardModel(const SlotView& slot, const CardContext& context)
{
    PluginCardModel model;
    model.name = slot.label.empty() ? std::string("?") : slot.label;
    model.format = slot.format;
    model.vendor = slot.vendor;
    model.state = cardStateOf(slot, context.sanitized);
    model.latencyMs = cardLatencyOf(slot);
    model.reason = cardReasonOf(slot);
    model.family = context.family;
    model.pinned = slot.pinned;
    model.savedBypass =
        slot.bypass; // WS-220 (b): `state` puede ser Bypass por la escucha; ON/BYP actúa sobre el guardado
    model.position = context.position;
    model.thumbnail = context.thumbnail;
    model.floating = context.floating;
    model.missing = slot.missing;
    if (context.eye)
    {
        EyeInput eye;
        eye.present = slot.id.isValid();
        eye.open = context.floating;
        eye.panicHidden = context.panicHidden;
        eye.panicOver = context.panicOver;
        eye.missing = slot.missing;
        eye.unavailable =
            model.state == CardState::Failed || model.state == CardState::Loading || model.state == CardState::Inactive;
        eye.editorKnown = context.editorKnown;
        eye.hasEditor = context.hasEditor;
        model.eye = eyeStatusFor(eye);
    }
    return model;
}

PluginCardView::PluginCardView(IRackSource& source) : source_(source)
{
    onBypass = [this](bool bypass)
    {
        if (plugin_.value == 0)
            return;
        const auto result = source_.setBypass(plugin_, bypass);
        if (onBypassResult)
            onBypassResult(result);
    };
}

void PluginCardView::setSlot(const SlotView& slot, const CardContext& context)
{
    plugin_ = slot.id;
    setShowMode(context.showMode);
    setForm(context.form);
    setOpen(context.open);
    setNameOpensScreen(context.nameOpensScreen);
    setModel(makeCardModel(slot, context));
}
} // namespace backlinedsp::ui
