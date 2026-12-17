#include "backlinedsp/ui/rack/ModuleLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <cctype>

namespace backlinedsp::ui
{
namespace
{
std::string lowerAscii(std::string_view s)
{
    std::string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool hasText(std::string_view haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string_view::npos;
}

/// Palabra completa (separada por no alfanuméricos) dentro de `name`.
bool hasWord(std::string_view name, std::string_view word)
{
    std::size_t pos = 0;
    while ((pos = name.find(word, pos)) != std::string_view::npos)
    {
        const bool leftOk = pos == 0 || std::isalnum(static_cast<unsigned char>(name[pos - 1])) == 0;
        const std::size_t end = pos + word.size();
        const bool rightOk = end >= name.size() || std::isalnum(static_cast<unsigned char>(name[end])) == 0;
        if (leftOk && rightOk)
            return true;
        pos = end;
    }
    return false;
}
} // namespace

ModuleCells moduleCellsFor(const ModuleCellsInput& in) noexcept
{
    ModuleCells out;
    const int ctl = std::max(1, in.ctl);
    const int width = std::max(0, in.width);
    const int floor = eyeTextMin(in.textMin) + 2 * in.namePad;
    out.bypassX = 0;
    out.bypassW = std::min(ctl, width);
    const int afterBypass = width - out.bypassW;
    int afterId = afterBypass;
    if (in.nameOpensScreen)
    {
        // El ojo antes que la identidad: ésta es redundante y sólo entra si tras el ojo el nombre conserva su mínimo.
        out.eyeVisible = in.eye && afterBypass - ctl >= floor;
        const int afterEye = afterBypass - (out.eyeVisible ? ctl : 0);
        out.idW = afterEye - ctl >= floor ? ctl : 0;
        afterId = afterBypass - out.idW;
        out.soloVisible = in.solo && out.eyeVisible && out.idW > 0 && afterEye - out.idW - ctl >= floor;
    }
    else
    {
        out.idW = std::min(ctl, std::max(0, afterBypass));
        afterId = afterBypass - out.idW;
        out.eyeVisible = in.eye && afterId - ctl >= floor;
        out.soloVisible = in.solo && out.eyeVisible && afterId - 2 * ctl >= floor;
    }
    const int tail = (out.eyeVisible ? ctl : 0) + (out.soloVisible ? ctl : 0);
    out.nameX = out.bypassW;
    out.nameW = std::max(0, afterId - tail);
    out.idX = out.nameX + out.nameW;
    int x = out.idX + out.idW;
    if (out.soloVisible)
    {
        out.soloX = x;
        out.soloW = ctl;
        x += ctl;
    }
    if (out.eyeVisible)
    {
        out.eyeX = x;
        out.eyeW = ctl;
    }
    return out;
}

ModuleSketch moduleSketchFor(PluginFamily family, std::string_view name) noexcept
{
    try
    {
        switch (family)
        {
        case PluginFamily::EqFilter:
            return ModuleSketch::Eq;
        case PluginFamily::Reverb:
            return ModuleSketch::Reverb;
        case PluginFamily::DelayMod:
            return ModuleSketch::Delay;
        case PluginFamily::Dynamics:
        {
            const auto n = lowerAscii(name);
            if (hasText(n, "de-ess") || hasText(n, "deess") || hasText(n, "de ess") || hasText(n, "sibil"))
                return ModuleSketch::DeEsser;
            if (hasWord(n, "gate") || hasText(n, "expand") || hasText(n, "expansor") || hasText(n, "puerta"))
                return ModuleSketch::Gate;
            if (hasText(n, "limit")) // limitador / limiter: sin dibujo propio, placa genérica
                return ModuleSketch::Plate;
            return ModuleSketch::Compressor;
        }
        case PluginFamily::Saturation:
        case PluginFamily::Pitch:
        case PluginFamily::Utility:
        case PluginFamily::Other:
            break;
        }
    }
    catch (...)
    {
    }
    return ModuleSketch::Plate;
}

const char* moduleSketchName(ModuleSketch sketch) noexcept
{
    switch (sketch)
    {
    case ModuleSketch::Eq:
        return "eq";
    case ModuleSketch::Compressor:
        return "compressor";
    case ModuleSketch::Gate:
        return "gate";
    case ModuleSketch::DeEsser:
        return "deesser";
    case ModuleSketch::Reverb:
        return "reverb";
    case ModuleSketch::Delay:
        return "delay";
    case ModuleSketch::Plate:
        break;
    }
    return "plate";
}

ModuleLook moduleLookFor(CardState state, bool missing)
{
    ModuleLook look;
    switch (state)
    {
    case CardState::Active:
        break; // verde, lleno, «ON»
    case CardState::Bypass:
        look.tone = ModuleTone::Bypass;
        look.ledFilled = false;
        look.label = i18n::tr("app.plugin.module.bypass");
        look.stripes = true;
        look.strike = true;
        break;
    case CardState::Loading:
        look.tone = ModuleTone::Neutral;
        look.ledFilled = false;
        look.label = i18n::tr("app.plugin.module.loading");
        look.bypassEnabled = false;
        break;
    case CardState::Failed:
        look.tone = ModuleTone::Danger;
        look.ledFilled = true;
        look.label = i18n::tr(missing ? "app.plugin.module.missing" : "app.plugin.module.failed");
        look.bypassEnabled = false;
        break;
    case CardState::Sanitized:
        look.tone = ModuleTone::Danger; // sigue procesando, pero su salida se silencia: LED rojo con «ON»
        look.ledFilled = true;
        break;
    case CardState::Inactive:
        look.tone = ModuleTone::Neutral;
        look.ledFilled = false;
        look.label = i18n::tr(
            "app.plugin.module.limit"); // «LÍM.»: inactivo por el límite de la edición (no confundir con el bypass)
        look.dimName = true;
        look.bypassEnabled = false;
        break;
    }
    return look;
}

ModuleEyeInk moduleEyeLookFor(EyeStatus status) noexcept
{
    switch (status)
    {
    case EyeStatus::Open:
        return ModuleEyeInk::Open;
    case EyeStatus::NoEditor:
    case EyeStatus::Unavailable:
        return ModuleEyeInk::Dim;
    case EyeStatus::PanicOver:
        return ModuleEyeInk::Over;
    case EyeStatus::PanicHidden:
        return ModuleEyeInk::Hidden;
    case EyeStatus::Hidden:
    case EyeStatus::Closed:
        break;
    }
    return ModuleEyeInk::Normal;
}

ModuleMetaChoice chooseModuleMeta(std::span<const std::string> candidates, std::size_t keepWithSketch, int avail,
                                  int sketchWide, int sketchNarrow, int gap,
                                  const std::function<int(const std::string&)>& widthOf)
{
    if (candidates.empty())
        return {};
    const std::size_t n = candidates.size();
    const std::size_t protectedCount = std::min(keepWithSketch, n);
    // Con miniatura: cada candidata protegida con la miniatura ancha y luego con la estrecha, de la más completa a la
    // más corta (la miniatura se estrecha antes de que la meta pierda una parte).
    for (std::size_t i = 0; i < protectedCount; ++i)
    {
        for (const int w : {sketchWide, sketchNarrow})
        {
            if (w <= 0)
                continue;
            if (widthOf(candidates[i]) + gap + w <= avail)
                return {i, w};
        }
    }
    // Sin miniatura: la candidata más completa que quepa.
    for (std::size_t i = 0; i < n; ++i)
        if (widthOf(candidates[i]) <= avail)
            return {i, 0};
    return {n - 1, 0};
}
} // namespace backlinedsp::ui
