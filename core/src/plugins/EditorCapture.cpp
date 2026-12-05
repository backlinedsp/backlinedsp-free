// Captura de la ventana del editor para su miniatura (WS-086 b): ver EditorCapture.h.

#include "plugins/EditorCapture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::plugins_detail
{
const char* toString(CaptureStatus status) noexcept
{
    switch (status)
    {
    case CaptureStatus::Ok:
        return "ok";
    case CaptureStatus::NoWindow:
        return "noWindow";
    case CaptureStatus::Hidden:
        return "hidden";
    case CaptureStatus::Minimized:
        return "minimized";
    case CaptureStatus::Empty:
        return "empty";
    case CaptureStatus::Failed:
        return "failed";
    case CaptureStatus::Blank:
        return "blank";
    case CaptureStatus::Unsupported:
        return "unsupported";
    }
    return "failed";
}

const char* toString(CaptureMethod method) noexcept
{
    switch (method)
    {
    case CaptureMethod::PrintWindow:
        return "printWindow";
    case CaptureMethod::PrintWindowWhole:
        return "printWindowWhole";
    case CaptureMethod::Children:
        return "children";
    case CaptureMethod::ScreenBlt:
        return "screenBlt";
    case CaptureMethod::ViewCache:
        return "viewCache";
    case CaptureMethod::None:
        break;
    }
    return "none";
}

bool isBlankFrame(const CapturedFrame& frame) noexcept
{
    // WS-120 (corrección tras integración): «vacío» es negro casi puro, que es lo que devuelve PrintWindow cuando no
    // puede capturar el editor. Un color uniforme que no sea negro (un editor de prueba azul pizarra, un gris de 20)
    // es una captura legítima.
    if (!frame.valid())
        return true;
    constexpr double kBlackLuma = 8.0;      // sobre 255
    constexpr double kBlackFraction = 0.99; // de las muestras
    // Rejilla de hasta 32 x 32 muestras repartidas por toda la imagen; luminosidad aproximada (BGRA).
    const int columns = std::min(frame.width, 32);
    const int rows = std::min(frame.height, 32);
    int dark = 0;
    int count = 0;
    for (int row = 0; row < rows; ++row)
    {
        const auto y = static_cast<std::size_t>(static_cast<long long>(row) * frame.height / rows);
        for (int column = 0; column < columns; ++column)
        {
            const auto x = static_cast<std::size_t>(static_cast<long long>(column) * frame.width / columns);
            const std::uint8_t* pixel = frame.pixels + y * frame.stride + x * 4;
            const double luma = 0.114 * pixel[0] + 0.587 * pixel[1] + 0.299 * pixel[2];
            dark += luma < kBlackLuma ? 1 : 0;
            ++count;
        }
    }
    return static_cast<double>(dark) >= kBlackFraction * count;
}

#if defined(_WIN32)
namespace
{
// Valores de WinUser.h (PW_RENDERFULLCONTENT no está en todos los SDK).
constexpr UINT kPwClientOnly = 0x1;
constexpr UINT kPwRenderFullContent = 0x2;

CaptureStatus checkWindow(HWND window) noexcept
{
    if (window == nullptr || IsWindow(window) == 0)
        return CaptureStatus::NoWindow;
    if (IsWindowVisible(window) == 0)
        return CaptureStatus::Hidden;
    if (IsIconic(window) != 0)
        return CaptureStatus::Minimized;
    return CaptureStatus::Ok;
}

struct Dib
{
    HBITMAP bitmap = nullptr;
    void* bits = nullptr;
};

Dib makeDib(int width, int height) noexcept
{
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // de arriba abajo
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    Dib dib;
    dib.bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &dib.bits, nullptr, 0);
    if (dib.bitmap == nullptr || dib.bits == nullptr)
    {
        if (dib.bitmap != nullptr)
            DeleteObject(dib.bitmap);
        return {};
    }
    return dib;
}

/// PrintWindow de `source` (con PW_RENDERFULLCONTENT) en un DIB propio de su tamaño y copia de ese DIB en `target` en
/// (`x`, `y`). false si PrintWindow falla o no se pudo crear el DIB.
bool printInto(HWND source, HDC target, int x, int y, bool clientOnly) noexcept
{
    RECT rect{};
    if ((clientOnly ? GetClientRect(source, &rect) : GetWindowRect(source, &rect)) == 0)
        return false;
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0)
        return false;
    const Dib dib = makeDib(width, height);
    if (dib.bitmap == nullptr)
        return false;
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr)
    {
        DeleteObject(dib.bitmap);
        return false;
    }
    HGDIOBJ previous = SelectObject(dc, dib.bitmap);
    const bool printed = PrintWindow(source, dc, (clientOnly ? kPwClientOnly : 0u) | kPwRenderFullContent) != 0;
    if (printed)
        BitBlt(target, x, y, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, previous);
    DeleteDC(dc);
    DeleteObject(dib.bitmap);
    return printed;
}

struct ChildPrint
{
    HDC target = nullptr;
    POINT clientOrigin{0, 0};
    bool any = false;
};

BOOL CALLBACK printChild(HWND child, LPARAM param)
{
    auto& state = *reinterpret_cast<ChildPrint*>(param);
    if (IsWindowVisible(child) == 0)
        return TRUE;
    RECT rect{};
    if (GetWindowRect(child, &rect) == 0)
        return TRUE;
    if (printInto(child, state.target, rect.left - state.clientOrigin.x, rect.top - state.clientOrigin.y, false))
        state.any = true;
    return TRUE; // EnumChildWindows ya recorre también los nietos
}

/// WS-120: ¿la ventana está entera dentro del escritorio virtual y nadie tapa 5 puntos de su área cliente (cuatro
/// esquinas con 2 px de margen y el centro)? Sólo entonces el BitBlt del escritorio devuelve la ventana y no otra cosa.
bool clientOnScreenAndUncovered(HWND window, const RECT& screenRect) noexcept
{
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int right = left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int bottom = top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (screenRect.left < left || screenRect.top < top || screenRect.right > right || screenRect.bottom > bottom)
        return false;
    const HWND root = GetAncestor(window, GA_ROOT);
    const int cx = (screenRect.left + screenRect.right) / 2;
    const int cy = (screenRect.top + screenRect.bottom) / 2;
    const POINT points[5] = {{screenRect.left + 2, screenRect.top + 2},
                             {screenRect.right - 3, screenRect.top + 2},
                             {screenRect.left + 2, screenRect.bottom - 3},
                             {screenRect.right - 3, screenRect.bottom - 3},
                             {cx, cy}};
    for (const auto& point : points)
    {
        const HWND hit = WindowFromPoint(point);
        if (hit == nullptr || GetAncestor(hit, GA_ROOT) != root)
            return false;
    }
    return true;
}
} // namespace

bool editorWindowCapturable(void* nativeWindow) noexcept
{
    return checkWindow(static_cast<HWND>(nativeWindow)) == CaptureStatus::Ok;
}

CaptureResult captureEditorWindow(void* nativeWindow, int cropTopLogical)
{
    return captureEditorWindowWith(nativeWindow, cropTopLogical, kAllCaptureMethods);
}

CaptureResult captureEditorWindowWith(void* nativeWindow, int cropTopLogical, std::uint8_t methods)
{
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    CaptureResult result;
    const auto finish = [&](CaptureStatus status)
    {
        result.status = status;
        result.mainMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        return result;
    };

    auto* window = static_cast<HWND>(nativeWindow);
    // Hallazgo 1 de ADR-0009: con la ventana oculta o minimizada no se llama a ninguna API de captura.
    if (const auto status = checkWindow(window); status != CaptureStatus::Ok)
        return finish(status);

    RECT client{};
    if (GetClientRect(window, &client) == 0)
        return finish(CaptureStatus::Failed);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    const UINT dpi = GetDpiForWindow(window);
    result.scale = dpi > 0 ? static_cast<double>(dpi) / 96.0 : 1.0;
    const int crop =
        std::clamp(static_cast<int>(std::lround(static_cast<double>(std::max(0, cropTopLogical)) * result.scale)), 0,
                   std::max(0, height));
    if (width <= 0 || height - crop <= 0)
        return finish(CaptureStatus::Empty);

    const Dib dib = makeDib(width, height);
    HBITMAP bitmap = dib.bitmap;
    void* bits = dib.bits;
    if (bitmap == nullptr)
        return finish(CaptureStatus::Failed);
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr)
    {
        DeleteObject(bitmap);
        return finish(CaptureStatus::Failed);
    }
    HGDIOBJ previous = SelectObject(dc, bitmap);
    const auto frameOf = [&]
    {
        CapturedFrame frame;
        frame.stride = static_cast<std::size_t>(width) * 4;
        frame.width = width;
        frame.height = height - crop;
        frame.pixels = static_cast<const std::uint8_t*>(bits) + static_cast<std::size_t>(crop) * frame.stride;
        return frame;
    };
    const auto wanted = [&](CaptureMethod method) { return (methods & static_cast<std::uint8_t>(method)) != 0; };
    CaptureMethod used = CaptureMethod::None;
    bool printed = false;
    // 1. PrintWindow: con marco funciona siempre; sin marco, TDR Nova, Pro-Q 4 y UA salen negros (WS-115, hallazgo 9).
    if (wanted(CaptureMethod::PrintWindow))
    {
        printed = PrintWindow(window, dc, kPwClientOnly | kPwRenderFullContent) != 0;
        GdiFlush();
        if (printed)
        {
            if (!isBlankFrame(frameOf()))
                used = CaptureMethod::PrintWindow;
            else
                result.printWindowBlank = true;
        }
    }
    // 2. PrintWindow de la ventana entera (sin PW_CLIENTONLY) recortada al área cliente.
    const auto tryMethod = [&](CaptureMethod method, const std::function<bool()>& run)
    {
        if (used != CaptureMethod::None || !wanted(method))
            return;
        if (run())
        {
            GdiFlush();
            printed = true;
            if (!isBlankFrame(frameOf()))
                used = method;
        }
    };
    POINT clientOrigin{0, 0};
    ClientToScreen(window, &clientOrigin);
    tryMethod(CaptureMethod::PrintWindowWhole,
              [&]
              {
                  RECT outer{};
                  GetWindowRect(window, &outer);
                  return printInto(window, dc, outer.left - clientOrigin.x, outer.top - clientOrigin.y, false);
              });
    // 3. PrintWindow de cada hija visible (superficies GPU de las hijas), compuestas en su posición.
    tryMethod(CaptureMethod::Children,
              [&]
              {
                  ChildPrint state;
                  state.target = dc;
                  state.clientOrigin = clientOrigin;
                  EnumChildWindows(window, printChild, reinterpret_cast<LPARAM>(&state));
                  return state.any;
              });
    // 4. BitBlt del escritorio sobre el área cliente: sólo con la ventana entera en pantalla y sin nada encima.
    if (used == CaptureMethod::None && wanted(CaptureMethod::ScreenBlt))
    {
        POINT origin{0, 0};
        if (ClientToScreen(window, &origin) != 0)
        {
            const RECT screenRect{origin.x, origin.y, origin.x + width, origin.y + height};
            if (clientOnScreenAndUncovered(window, screenRect))
            {
                if (HDC screen = GetDC(nullptr); screen != nullptr)
                {
                    const bool blitted =
                        BitBlt(dc, 0, 0, width, height, screen, origin.x, origin.y, SRCCOPY | CAPTUREBLT) != 0;
                    ReleaseDC(nullptr, screen);
                    GdiFlush();
                    printed = printed || blitted;
                    if (blitted && !isBlankFrame(frameOf()))
                        used = CaptureMethod::ScreenBlt;
                }
            }
        }
    }
    SelectObject(dc, previous);
    DeleteDC(dc);
    if (used == CaptureMethod::None)
    {
        DeleteObject(bitmap);
        // Blank: se capturó pero sin contenido (no se guarda negro); Failed: ninguna API devolvió nada.
        return finish(printed ? CaptureStatus::Blank : CaptureStatus::Failed);
    }
    result.method = used;

    // El DIB ya no está seleccionado en ningún DC: DeleteObject vale desde cualquier hilo.
    result.frame = frameOf();
    result.frame.owner = std::shared_ptr<void>(bitmap, [](void* b) { DeleteObject(static_cast<HBITMAP>(b)); });
    return finish(CaptureStatus::Ok);
}
#elif !defined(__APPLE__)
// macOS: EditorCapture_mac.mm (WS-243).
bool editorWindowCapturable(void*) noexcept
{
    return false;
}

CaptureResult captureEditorWindow(void*, int)
{
    return captureEditorWindowWith(nullptr, 0, kAllCaptureMethods);
}

CaptureResult captureEditorWindowWith(void*, int, std::uint8_t)
{
    // Linux: sin captura todavía. No hay miniatura viva y el protocolo sirve las de catálogo (source: "catalog").
    CaptureResult result;
    result.status = CaptureStatus::Unsupported;
    return result;
}
#endif
} // namespace backlinedsp::plugins_detail
