// WS-072: capturas sin ventana de la galería v2 del sistema de diseño y medida de la carga de fuentes. Guarda PNG con
// createComponentSnapshot: no roba el primer plano, no abre dispositivos ni simula entrada. No forma parte de ctest; se
// lanza a mano:
//
//   backlinedsp-gallery-capture <directorio-de-salida> [--pages=a,b] [--density=compact,normal,touch]
//                             [--theme=dark,light] [--scale=100,115,130] [--width=1280] [--measure-fonts]
//
// Genera `05-galeria-<pagina>-<densidad>-<tema>-texto<100|115|130>.png`. Con --measure-fonts imprime el tiempo de
// registrar las tres fuentes embebidas la primera vez en el proceso y el del primer texto medido con ellas.

// clang-format off
#if defined(_WIN32)
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <psapi.h>
#endif
// clang-format on

#include "backlinedsp/ui/DesignGallery.h"

#include <chrono>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

using namespace backlinedsp::ui;

namespace
{
std::set<std::string> csv(const std::string& value)
{
    std::set<std::string> out;
    std::stringstream ss(value);
    for (std::string item; std::getline(ss, item, ',');)
        out.insert(item);
    return out;
}

bool wanted(const std::set<std::string>& filter, const std::string& name)
{
    return filter.empty() || filter.count(name) > 0;
}

const char* scaleTag(TextScale s)
{
    return s == TextScale::Normal ? "100" : (s == TextScale::Large ? "115" : "130");
}

bool save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        return png.writeImageToStream(image, *stream);
    }
    return false;
}

/// Memoria privada del proceso en bytes (0 si no se sabe).
double privateBytes()
{
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)))
        return static_cast<double>(counters.PrivateUsage);
#endif
    return 0.0;
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-gallery-capture <directorio-de-salida> [--pages=] [--density=] [--theme=] "
                     "[--scale=] [--width=] [--measure-fonts]\n";
        return 2;
    }
    std::set<std::string> pages, densities, themes, scales;
    int width = 1280;
    bool measure = false;
    std::string outArg;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a.rfind("--pages=", 0) == 0)
            pages = csv(a.substr(8));
        else if (a.rfind("--density=", 0) == 0)
            densities = csv(a.substr(10));
        else if (a.rfind("--theme=", 0) == 0)
            themes = csv(a.substr(8));
        else if (a.rfind("--scale=", 0) == 0)
            scales = csv(a.substr(8));
        else if (a.rfind("--width=", 0) == 0)
            width = std::stoi(a.substr(8));
        else if (a == "--measure-fonts")
            measure = true;
        else
            outArg = a;
    }

    if (measure)
    {
        // Primera vez en el proceso: registrar las tres fuentes y medir con ellas el primer texto.
        const double memBefore = privateBytes();
        {
            // Referencia: la misma pasada de texto con la reserva del sistema (arranca el sistema de fuentes de JUCE).
            FontRegistry system;
            for (int r = 0; r < kTypeRoleCount; ++r)
                juce::GlyphArrangement::getStringWidth(
                    system.font(static_cast<TypeRole>(r), Density::Normal, TextScale::Normal),
                    "Compresor de voz 0123456789");
        }
        const double memSystem = privateBytes();
        FontRegistry registry;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = registry.loadEmbedded();
        const double loadMs = msSince(t0);
        const auto t1 = std::chrono::steady_clock::now();
        const auto font = registry.font(TypeRole::Body, Density::Normal, TextScale::Normal);
        const float w = juce::GlyphArrangement::getStringWidth(font, "BacklineDSP 0123456789");
        const double firstTextMs = msSince(t1);
        // Una pasada de texto con los nueve papeles para que el sistema materialice los glifos.
        for (int r = 0; r < kTypeRoleCount; ++r)
            juce::GlyphArrangement::getStringWidth(
                registry.font(static_cast<TypeRole>(r), Density::Normal, TextScale::Normal),
                "Compresor de voz 0123456789");
        const double memAfter = privateBytes();
        std::cout << "private_bytes_start=" << memBefore << " after_system_font_pass=" << memSystem
                  << " after_plex_pass=" << memAfter << " plex_extra_bytes=" << (memAfter - memSystem) << "\n";
        std::cout << "fonts_loaded=" << (ok ? "si" : "no") << " load_ms=" << loadMs << " first_text_ms=" << firstTextMs
                  << " width=" << w << "\n";
        // Referencia de la beta.2: enumerar todas las familias del sistema para buscar Inter (lo que se quita).
        const auto t2 = std::chrono::steady_clock::now();
        const auto names = juce::Font::findAllTypefaceNames();
        std::cout << "enumerate_system_families_ms=" << msSince(t2) << " families=" << names.size() << "\n";
        if (outArg.empty())
            return ok ? 0 : 1;
    }
    if (outArg.empty())
        return 2;
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(outArg);

    int saved = 0;
    for (const auto d : {Density::Compact, Density::Normal, Density::Touch})
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto s : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
            {
                const std::string themeName = mode == ThemeMode::Dark ? "dark" : "light";
                if (!wanted(densities, densityName(d)) || !wanted(themes, themeName) || !wanted(scales, scaleTag(s)))
                    continue;
                for (int p = 0; p < kDesignPageCount; ++p)
                {
                    const auto page = static_cast<DesignPage>(p);
                    if (!wanted(pages, DesignGallery::pageSlug(page)))
                        continue;
                    DesignGallery gallery;
                    gallery.setStyle(mode, d, s);
                    gallery.setPage(page);
                    gallery.setSize(width, 2000);
                    gallery.setSize(width, std::max(gallery.contentHeight(), 200));
                    const auto name = std::string("05-galeria-") + DesignGallery::pageSlug(page) + "-" +
                                      densityName(d) + "-" + themeName + "-texto" + scaleTag(s) + ".png";
                    if (!save(gallery, out.getChildFile(name)))
                    {
                        std::cerr << "no se pudo guardar " << name << "\n";
                        return 1;
                    }
                    std::cout << "guardado " << name << "\n";
                    ++saved;
                }
            }
    std::cout << "capturas: " << saved << "\n";
    return 0;
}
