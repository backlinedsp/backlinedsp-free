#include "backlinedsp/ui/Theme.h"

#include "backlinedsp/ui/FontRegistry.h"

namespace backlinedsp::ui
{
namespace
{
// Relación entre la «altura» de la capa antigua (ascendente + descendente, como la fuente del sistema) y el em de Plex,
// que da un cuerpo de texto como el que había (Plex tiene ascendente + descendente de 1,3 em y x-altura algo menor).
constexpr float kLegacyPlexEm = 0.9f;

juce::String resolveFamily(const char* preferred, const juce::String& fallback)
{
    const auto names = juce::Font::findAllTypefaceNames();
    return names.contains(preferred, true) ? juce::String(preferred) : fallback;
}
} // namespace

juce::String Theme::resolvedUiFamily()
{
    static const juce::String family = resolveFamily(fontFamily, juce::Font::getDefaultSansSerifFontName());
    return family;
}

juce::String Theme::resolvedMonoFamily()
{
    static const juce::String family = resolveFamily(monoFontFamily, juce::Font::getDefaultMonospacedFontName());
    return family;
}

void Theme::paintFocusRing(juce::Graphics& g, juce::Rectangle<float> area, float radius) const
{
    g.setColour(focusRing());
    g.drawRoundedRectangle(area.reduced(1.0f), radius, 2.0f);
    g.setColour(background());
    g.drawRoundedRectangle(area.reduced(2.5f), std::max(0.0f, radius - 1.5f), 1.0f);
}

juce::Font Theme::uiFont(Density d, bool bold) const
{
    return uiFontAt(d, static_cast<float>(metricsFor(d).fontHeight), bold);
}

juce::Font Theme::uiFontAt(Density, float height, bool bold) const
{
    // WS-141 (H11): «Inter» no se distribuye ni suele estar instalada; la reserva «<Sans-Serif>» de JUCE resolvía, en
    // negrita y a tamaños grandes (título del diálogo de cierre, encabezados de Canales), en una fuente con serifas. Si
    // Plex está embebida (siempre en la app) la capa antigua usa la misma tipografía que la nueva.
    auto& fonts = FontRegistry::instance();
    if (fonts.ensureLoaded())
        if (auto typeface = fonts.typeface(bold, false))
            return juce::Font(juce::FontOptions().withTypeface(typeface).withPointHeight(height * kLegacyPlexEm));
    return juce::Font(juce::FontOptions(resolvedUiFamily(), height, bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font Theme::monoFont(Density d) const
{
    return monoFontAt(d, static_cast<float>(metricsFor(d).fontHeight));
}

juce::Font Theme::monoFontAt(Density, float height) const
{
    return juce::Font(juce::FontOptions(resolvedMonoFamily(), height, juce::Font::plain));
}
} // namespace backlinedsp::ui
