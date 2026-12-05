// WS-243: captura del editor para su miniatura en macOS. Ver EditorCapture.h. Se compila con ARC (core/src/plugins/
// CMakeLists.txt).
//
// Corre en el proceso motor, que es el dueño de la ventana del editor (ADR-0003), en el hilo principal (el de mensajes
// de JUCE, que en macOS es el de AppKit). Nada de esto toca el hilo de audio.
//
// Método (ViewCache): la vista del editor y sus subvistas se dibujan en un mapa de bits propio con
// `-[NSView displayRectIgnoringOpacity:inContext:]` (lo que hace por dentro `cacheDisplayInRect:toBitmapImageRep:`,
// pero directamente sobre un búfer BGRA nuestro, sin conversión). Vale para lo que pinta con drawRect: (JUCE, aunque
// su peer use CAMetalLayer para la pantalla, CoreGraphics, AppKit) y también para el contenido de capa (colores de
// fondo, `layer.contents`, updateLayer, capas propias): medido en Ws243MacCaptureTests. Funciona aunque la ventana
// esté tapada o en otro Space. No pide el permiso de «Grabación de pantalla»: no lee la pantalla, pide a las vistas
// que se dibujen.
// Se probó también `-[CALayer renderInContext:]` como segundo método y no daba nada que éste no diera: no se incluye.
// Lo que dibuja con Metal u OpenGL (CAMetalLayer, NSOpenGLView) no sale: Blank (WS-120: nunca se entrega una imagen
// negra), como un editor con GPU sin marco en Windows. No se usa `CGWindowListCreateImage` (obsoleta desde macOS 14 y
// retirada del SDK de macOS 15) ni ScreenCaptureKit (pide el permiso de grabación de pantalla). Sin APIs privadas.

#include "plugins/EditorCapture.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace backlinedsp::plugins_detail
{
namespace
{
using Clock = std::chrono::steady_clock;

/// La vista de un handle: el NSView* que da `juce::ComponentPeer::getNativeHandle()` o, si es una ventana, su vista de
/// contenido. nil si no es ni una cosa ni otra.
NSView* viewOf(void* handle)
{
    if (handle == nullptr)
        return nil;
    id object = (__bridge id)handle;
    if ([object isKindOfClass:[NSView class]])
        return (NSView*)object;
    if ([object isKindOfClass:[NSWindow class]])
        return [(NSWindow*)object contentView];
    return nil;
}

/// Hallazgo 1 de ADR-0009 (mismas reglas que en Windows): con la ventana oculta o minimizada no se captura.
CaptureStatus checkView(NSView* view)
{
    if (view == nil)
        return CaptureStatus::NoWindow;
    NSWindow* window = [view window];
    if (window == nil)
        return CaptureStatus::NoWindow;
    if ([window isMiniaturized])
        return CaptureStatus::Minimized;
    if (![window isVisible] || [view isHiddenOrHasHiddenAncestor])
        return CaptureStatus::Hidden;
    return CaptureStatus::Ok;
}

/// Contexto de mapa de bits BGRA de 8 bits (premultiplicado, alfa primero en orden little endian: B, G, R, A en
/// memoria, que es lo que espera CapturedFrame) sobre `buffer`, con la fila 0 arriba.
CGContextRef makeBgraContext(void* buffer, int width, int height)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (space == nullptr)
        return nullptr;
    CGContextRef context = CGBitmapContextCreate(buffer, static_cast<std::size_t>(width),
                                                 static_cast<std::size_t>(height), 8,
                                                 static_cast<std::size_t>(width) * 4, space,
                                                 static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) |
                                                     static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little));
    CGColorSpaceRelease(space);
    return context;
}

/// Negro opaco en todo el búfer: lo que no dibuje ningún método queda negro y isBlankFrame lo reconoce.
void clearToBlack(CGContextRef context, int width, int height)
{
    CGContextSaveGState(context);
    CGContextSetRGBFillColor(context, 0.0, 0.0, 0.0, 1.0);
    CGContextFillRect(context, CGRectMake(0.0, 0.0, width, height));
    CGContextRestoreGState(context);
}

void drawViewInto(NSView* view, CGContextRef context, CGFloat scale)
{
    CGContextSaveGState(context);
    CGContextScaleCTM(context, scale, scale);
    NSGraphicsContext* graphics = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:graphics];
    [view displayRectIgnoringOpacity:[view bounds] inContext:graphics];
    [NSGraphicsContext restoreGraphicsState];
    CGContextRestoreGState(context);
}
} // namespace

CaptureResult captureViewContent(void* nsView, int cropTopLogical, std::uint8_t methods)
{
    const auto start = Clock::now();
    CaptureResult result;
    const auto finish = [&](CaptureStatus status)
    {
        result.status = status;
        result.mainMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        return result;
    };
    if (![NSThread isMainThread])
        return finish(CaptureStatus::Failed); // AppKit sólo dibuja en el hilo principal

    @autoreleasepool
    {
        NSView* view = viewOf(nsView);
        if (view == nil)
            return finish(CaptureStatus::NoWindow);
        NSWindow* window = [view window];
        const CGFloat scale = window != nil && [window backingScaleFactor] > 0.0 ? [window backingScaleFactor] : 1.0;
        result.scale = static_cast<double>(scale);
        const NSRect bounds = [view bounds];
        const int width = static_cast<int>(std::lround(bounds.size.width * scale));
        const int height = static_cast<int>(std::lround(bounds.size.height * scale));
        const int crop =
            std::clamp(static_cast<int>(std::lround(static_cast<double>(std::max(0, cropTopLogical)) * scale)), 0,
                       std::max(0, height));
        if (width <= 0 || height <= 0 || height - crop <= 0)
            return finish(CaptureStatus::Empty);

        const auto stride = static_cast<std::size_t>(width) * 4;
        void* buffer = std::calloc(static_cast<std::size_t>(height), stride);
        if (buffer == nullptr)
            return finish(CaptureStatus::Failed);
        CGContextRef context = makeBgraContext(buffer, width, height);
        if (context == nullptr)
        {
            std::free(buffer);
            return finish(CaptureStatus::Failed);
        }
        const auto frameOf = [&]
        {
            CapturedFrame frame;
            frame.stride = stride;
            frame.width = width;
            frame.height = height - crop;
            frame.pixels = static_cast<const std::uint8_t*>(buffer) + static_cast<std::size_t>(crop) * stride;
            return frame;
        };
        const auto wanted = [&](CaptureMethod method) { return (methods & static_cast<std::uint8_t>(method)) != 0; };
        CaptureMethod used = CaptureMethod::None;
        bool drawn = false;
        if (wanted(CaptureMethod::ViewCache))
        {
            clearToBlack(context, width, height);
            drawViewInto(view, context, scale);
            CGContextFlush(context);
            drawn = true;
            if (!isBlankFrame(frameOf()))
                used = CaptureMethod::ViewCache;
        }
        CGContextRelease(context);
        if (used == CaptureMethod::None)
        {
            std::free(buffer);
            // Blank: se dibujó pero sin contenido (Metal, OpenGL o negro de verdad): no se guarda; Failed: la máscara
            // no traía ViewCache.
            return finish(drawn ? CaptureStatus::Blank : CaptureStatus::Failed);
        }
        result.method = used;
        result.frame = frameOf();
        // El búfer pasa al hilo de trabajo del almacén, que lo suelta allí: free() vale desde cualquier hilo.
        result.frame.owner = std::shared_ptr<void>(buffer, [](void* p) { std::free(p); });
        return finish(CaptureStatus::Ok);
    }
}

bool editorWindowCapturable(void* nativeWindow) noexcept
{
    if (![NSThread isMainThread])
        return false;
    @autoreleasepool
    {
        return checkView(viewOf(nativeWindow)) == CaptureStatus::Ok;
    }
}

CaptureResult captureEditorWindow(void* nativeWindow, int cropTopLogical)
{
    return captureEditorWindowWith(nativeWindow, cropTopLogical, kAllCaptureMethods);
}

CaptureResult captureEditorWindowWith(void* nativeWindow, int cropTopLogical, std::uint8_t methods)
{
    const auto start = Clock::now();
    CaptureStatus status = CaptureStatus::Failed;
    if ([NSThread isMainThread])
    {
        @autoreleasepool
        {
            status = checkView(viewOf(nativeWindow));
        }
    }
    if (status != CaptureStatus::Ok)
    {
        // Oculta, minimizada o sin ventana: no se llama a ninguna API de dibujo.
        CaptureResult result;
        result.status = status;
        result.mainMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        return result;
    }
    auto result = captureViewContent(nativeWindow, cropTopLogical, methods);
    result.mainMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    return result;
}
} // namespace backlinedsp::plugins_detail
