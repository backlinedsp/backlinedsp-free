#pragma once

// WS-131: composición común de las capturas 08 de las pruebas reales de la interfaz. PrintWindow devuelve la ventana
// del editor en píxeles FÍSICOS (con el DPI de la propia ventana, que puede ser distinto del de la app); el lienzo de
// la captura es LÓGICO (el de JUCE). Pegar la imagen física sin escalar la hace parecer mayor de lo que es y «se sale
// por abajo» del hueco. Aquí se lee GetDpiForWindow de la ventana del editor y se divide antes de pegar. Sólo lee
// estado del sistema; nunca trae ventanas al frente ni simula entrada.

#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::ws131
{
/// Escala de DPI de una ventana (1.0 = 96 ppp); 1.0 si no existe o fuera de Windows.
inline double windowDpiScale(std::int64_t handle)
{
#if defined(_WIN32)
    auto* window = reinterpret_cast<HWND>(static_cast<std::intptr_t>(handle));
    if (window != nullptr && IsWindow(window))
    {
        const UINT dpi = GetDpiForWindow(window);
        if (dpi > 0)
            return std::max(1.0, static_cast<double>(dpi) / 96.0);
    }
#else
    (void)handle;
#endif
    return 1.0;
}

/// Captura una ventana nativa con PrintWindow(PW_RENDERFULLCONTENT): no la trae al frente y funciona aunque esté tapada
/// o fuera del escritorio. Imagen nula fuera de Windows o si falla. Píxeles físicos.
inline juce::Image captureWindow(std::int64_t handle)
{
#if defined(_WIN32)
    auto* window = reinterpret_cast<HWND>(static_cast<std::intptr_t>(handle));
    if (window == nullptr || !IsWindow(window))
        return {};
    RECT full{};
    GetWindowRect(window, &full);
    const int width = full.right - full.left;
    const int height = full.bottom - full.top;
    if (width <= 0 || height <= 0)
        return {};
    HDC screen = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto* previous = SelectObject(memoryDc, bitmap);
    const bool printed = PrintWindow(window, memoryDc, 2 /* PW_RENDERFULLCONTENT */) != 0;
    juce::Image image(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
    if (printed)
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto* pixel =
                    source +
                    (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
                data.setPixelColour(x, y, juce::Colour(pixel[2], pixel[1], pixel[0], static_cast<std::uint8_t>(255)));
            }
    }
    SelectObject(memoryDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screen);
    return printed ? image : juce::Image{};
#else
    (void)handle;
    return {};
#endif
}

/// WS-134: HWND vigente de un editor para capturarlo. El motor lo publica en `editors[id].window` (`published`) y
/// cambia si recrea la ventana (WS-126); el HWND de la respuesta de `editor.open`/`editor.show` (`commandHandle`) puede
/// quedar obsoleto. Se usa el publicado y, sólo si el motor no lo publica (0), el del comando. Cada llamada registra el
/// HWND, IsWindow, IsWindowVisible, si cambió respecto al primero visto de ese `who` y si difiere del del comando.
inline std::int64_t currentEditorWindow(const std::string& who, const std::string& where, std::uint64_t published,
                                        std::int64_t commandHandle)
{
    static std::map<std::string, std::int64_t> first;
    const bool fromState = published != 0;
    const auto handle = fromState ? static_cast<std::int64_t>(published) : commandHandle;
    bool alive = false;
    bool visible = false;
#if defined(_WIN32)
    auto* window = reinterpret_cast<HWND>(static_cast<std::intptr_t>(handle));
    alive = window != nullptr && IsWindow(window) != 0;
    visible = alive && IsWindowVisible(window) != 0;
#endif
    const auto it = first.find(who);
    const bool changed = it != first.end() && it->second != handle;
    const auto initial = it == first.end() ? handle : it->second;
    if (it == first.end())
        first[who] = handle;
    std::cout << "[08] HWND del editor " << who << " (" << where << ") = " << handle << " ["
              << (fromState ? "state.editors.window" : "ultimo comando (el motor no publica window)")
              << "] IsWindow=" << (alive ? "si" : "no") << " IsWindowVisible=" << (visible ? "si" : "no")
              << " cambio-respecto-al-inicial=" << (changed ? "SI (inicial " + std::to_string(initial) + ")" : "no")
              << " difiere-del-comando="
              << (handle != commandHandle ? "SI (comando " + std::to_string(commandHandle) + ")" : "no") << std::endl;
    return handle;
}

/// Una ventana capturada: la imagen física y su escala de DPI (para saber su tamaño lógico).
struct WindowShot
{
    juce::Image image;
    double dpiScale = 1.0;

    [[nodiscard]] bool isValid() const
    {
        return image.isValid();
    }
    [[nodiscard]] int logicalWidth() const
    {
        return image.isValid() ? static_cast<int>(image.getWidth() / dpiScale) : 0;
    }
    [[nodiscard]] int logicalHeight() const
    {
        return image.isValid() ? static_cast<int>(image.getHeight() / dpiScale) : 0;
    }
};

/// Captura una ventana con su DPI. Ventana inexistente: WindowShot no válido.
inline WindowShot captureLogical(std::int64_t handle)
{
    WindowShot shot;
    shot.image = captureWindow(handle);
    if (shot.image.isValid())
        shot.dpiScale = windowDpiScale(handle);
    return shot;
}

/// Pega la ventana en `g` con su esquina en `at` (coordenadas lógicas), reducida de físico a lógico. Con `clip` no
/// vacío (coordenadas lógicas del lienzo, p. ej. el hueco del panel) no pinta fuera de él.
inline void pasteLogical(juce::Graphics& g, const WindowShot& shot, juce::Point<int> at, juce::Rectangle<int> clip = {})
{
    if (!shot.isValid())
        return;
    g.saveState();
    if (!clip.isEmpty())
        g.reduceClipRegion(clip);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImage(shot.image, at.x, at.y, shot.logicalWidth(), shot.logicalHeight(), 0, 0, shot.image.getWidth(),
                shot.image.getHeight());
    g.restoreState();
}

/// Composición de una captura 08: la app (`app`, lienzo lógico) con la ventana del editor del hueco pegada con su
/// esquina en `bodyOrigin` y recortada a `body` (ambos en coordenadas del lienzo de `app`), y, si hay, una ventana
/// flotante a la derecha con su marco (sobre fondo `background`). Devuelve el lienzo; si no hay flotante, es `app`
/// modificada.
inline juce::Image captureCompose(juce::Image app, const WindowShot& inside, juce::Point<int> bodyOrigin,
                                  juce::Rectangle<int> body, const WindowShot& outside = {},
                                  juce::Colour background = juce::Colour(0xFF0F1216))
{
    if (!outside.isValid())
    {
        juce::Graphics g(app);
        pasteLogical(g, inside, bodyOrigin, body);
        return app;
    }
    const int ow = outside.logicalWidth();
    const int oh = outside.logicalHeight();
    juce::Image canvas(juce::Image::ARGB, app.getWidth() + 16 + ow, std::max(app.getHeight(), oh), true,
                       juce::SoftwareImageType());
    juce::Graphics g(canvas);
    g.fillAll(background);
    g.drawImageAt(app, 0, 0);
    pasteLogical(g, inside, bodyOrigin, body);
    pasteLogical(g, outside, {app.getWidth() + 16, 0});
    return canvas;
}
} // namespace backlinedsp::ws131
