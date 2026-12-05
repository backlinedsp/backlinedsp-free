#include "backlinedsp/ui/FontRegistry.h"

#include "BacklineDSPFontsData.h"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace backlinedsp::ui
{
namespace
{
bool readFile(const std::filesystem::path& p, std::vector<char>& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}
} // namespace

FontRegistry& FontRegistry::instance()
{
    // Sin destructor: los tipos de letra se liberan con `release()` (al cerrar la app o, como red de seguridad, en un
    // `atexit` registrado después de crear el primer tipo). Un `static FontRegistry` destruido en `exit()` llegaba
    // tarde en macOS: `CoreTextTypeface::~CoreTextTypeface` usa un `static` interno de JUCE ya destruido y acababa en
    // `std::terminate` (WS-240, entrega 2a).
    static FontRegistry* registry = new FontRegistry();
    return *registry;
}

void FontRegistry::release() noexcept
{
    sansRegular_ = nullptr;
    sansSemiBold_ = nullptr;
    monoSemiBold_ = nullptr;
    source_ = Source::System;
    attemptedEmbedded_ = true; // no vuelve a cargar tras liberar: el proceso está cerrando
}

bool FontRegistry::adopt(const void* sansRegular, std::size_t sansRegularSize, const void* sansSemiBold,
                         std::size_t sansSemiBoldSize, const void* monoSemiBold, std::size_t monoSemiBoldSize,
                         Source source)
{
    auto a = juce::Typeface::createSystemTypefaceFor(sansRegular, sansRegularSize);
    auto b = juce::Typeface::createSystemTypefaceFor(sansSemiBold, sansSemiBoldSize);
    auto c = juce::Typeface::createSystemTypefaceFor(monoSemiBold, monoSemiBoldSize);
    if (a == nullptr || b == nullptr || c == nullptr)
        return false;
    sansRegular_ = a;
    sansSemiBold_ = b;
    monoSemiBold_ = c;
    source_ = source;
    // Se registra aquí, ya creado el estado interno de JUCE para tipos de letra: los `atexit` y los destructores de
    // `static` corren en orden inverso al de creación, así que este se ejecuta antes que el de JUCE.
    static const bool hooked = (std::atexit([] { FontRegistry::instance().release(); }), true);
    (void)hooked;
    return true;
}

bool FontRegistry::loadFrom(const std::filesystem::path& directory)
{
    std::vector<char> a, b, c;
    if (!readFile(directory / sansRegularFile, a) || !readFile(directory / sansSemiBoldFile, b) ||
        !readFile(directory / monoSemiBoldFile, c))
    {
        juce::Logger::writeToLog(juce::String("BacklineDSP UI: faltan las fuentes IBM Plex en ") +
                                 juce::String(directory.string()) + "; se usa la fuente del sistema.");
        return false;
    }
    if (!adopt(a.data(), a.size(), b.data(), b.size(), c.data(), c.size(), Source::Directory))
    {
        juce::Logger::writeToLog("BacklineDSP UI: las fuentes IBM Plex de la carpeta no son válidas; se usa la fuente "
                                 "del sistema.");
        return false;
    }
    return true;
}

bool FontRegistry::loadEmbedded()
{
    attemptedEmbedded_ = true;
    namespace F = BacklineDSPFonts;
    if (!adopt(F::IBMPlexSansRegular_ttf, static_cast<std::size_t>(F::IBMPlexSansRegular_ttfSize),
               F::IBMPlexSansSemiBold_ttf, static_cast<std::size_t>(F::IBMPlexSansSemiBold_ttfSize),
               F::IBMPlexMonoSemiBold_ttf, static_cast<std::size_t>(F::IBMPlexMonoSemiBold_ttfSize), Source::Embedded))
    {
        juce::Logger::writeToLog("BacklineDSP UI: no se pudieron registrar las fuentes IBM Plex embebidas; se usa la "
                                 "fuente del sistema.");
        return false;
    }
    return true;
}

bool FontRegistry::ensureLoaded()
{
    if (!embedded() && !attemptedEmbedded_)
        loadEmbedded();
    return embedded();
}

juce::Font FontRegistry::fontForEm(float emPx, bool strong, bool mono) const
{
    const float em = std::max(emPx, 1.0f);
    juce::Typeface::Ptr tf;
    if (embedded())
        tf = mono ? monoSemiBold_ : (strong ? sansSemiBold_ : sansRegular_);
    if (tf != nullptr)
        return juce::Font(juce::FontOptions().withTypeface(tf).withPointHeight(em));
    // Reserva del sistema: misma familia genérica y mismo em.
    const auto name = mono ? juce::Font::getDefaultMonospacedFontName() : juce::Font::getDefaultSansSerifFontName();
    return juce::Font(
        juce::FontOptions(name, em, strong || mono ? juce::Font::bold : juce::Font::plain).withPointHeight(em));
}

juce::Font FontRegistry::font(TypeRole role, Density d, TextScale s) const
{
    const auto t = typeToken(role, d, s);
    auto f = fontForEm(static_cast<float>(t.emPx), t.strong, t.mono);
    if (t.trackingEm != 0.0f)
        f = f.withExtraKerningFactor(t.trackingEm);
    return f;
}

juce::Font FontRegistry::consoleFont(ConsoleRole role, Density d, TextScale s) const
{
    const auto t = consoleToken(role, d, s);
    auto f = fontForEm(static_cast<float>(t.emPx), t.strong, t.mono);
    if (t.trackingEm != 0.0f)
        f = f.withExtraKerningFactor(t.trackingEm);
    return f;
}
} // namespace backlinedsp::ui
