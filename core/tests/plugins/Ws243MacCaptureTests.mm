// WS-243: miniaturas del editor en macOS (plugins/EditorCapture_mac.mm). SIN ventanas en el escritorio: las vistas
// viven en una NSWindow sin marco que nunca se ordena en pantalla (no sale, no toma el foco, no cambia de Space) o en
// ninguna ventana. Comprueba:
//  - estados sin vista, sin ventana y con la ventana fuera de pantalla (Hidden): no se dibuja nada;
//  - una vista CoreGraphics propia (con y sin isFlipped) se captura y se compara por píxeles, con la escala de la
//    ventana y el recorte de la barra de host;
//  - vistas con contenido de capa (sin drawRect:, tres variantes) salen con sus colores; una negra y una CAMetalLayer
//    dan Blank (WS-120: no se entrega imagen); una vista de tamaño 0 da Empty;
//  - un componente JUCE (su peer es la vista que JUCE da como handle del editor) se captura con su contenido;
//  - la imagen capturada recorre el almacén (JPEG de la maestra y de 320 px) y se decodifica con sus colores;
//  - coste de una captura de 800x500 puntos ([ws243][medida]).
// Sólo macOS (el archivo sólo se compila allí). Nombres de TEST_CASE en ASCII.

#include "audio/JuceRuntime.h"
#include "plugins/EditorCapture.h"
#include "plugins/ThumbnailStore.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using backlinedsp::audio_detail::ScopedJuceRuntime;

namespace
{
constexpr CGFloat kBar = 40.0; ///< franja roja de arriba: hace de barra de host
}

/// Arriba una franja roja de kBar puntos; debajo, la mitad izquierda verde y la derecha azul (sRGB puros).
@interface WS243PatternView : NSView
@property(nonatomic) BOOL ws243Flipped;
@property(nonatomic) BOOL ws243Black;
@end

@implementation WS243PatternView
- (BOOL)isFlipped
{
    return self.ws243Flipped;
}
- (void)drawRect:(NSRect)dirty
{
    (void)dirty;
    const NSRect b = self.bounds;
    if (self.ws243Black)
    {
        [[NSColor colorWithSRGBRed:0 green:0 blue:0 alpha:1] setFill];
        NSRectFill(b);
        return;
    }
    const CGFloat w = b.size.width;
    const CGFloat h = b.size.height;
    const NSRect top = self.isFlipped ? NSMakeRect(0, 0, w, kBar) : NSMakeRect(0, h - kBar, w, kBar);
    const CGFloat restY = self.isFlipped ? kBar : 0;
    [[NSColor colorWithSRGBRed:1 green:0 blue:0 alpha:1] setFill];
    NSRectFill(top);
    [[NSColor colorWithSRGBRed:0 green:1 blue:0 alpha:1] setFill];
    NSRectFill(NSMakeRect(0, restY, w / 2, h - kBar));
    [[NSColor colorWithSRGBRed:0 green:0 blue:1 alpha:1] setFill];
    NSRectFill(NSMakeRect(w / 2, restY, w / 2, h - kBar));
}
@end

/// Vista que no dibuja con drawRect: sino que pone una imagen como contenido de su capa (updateLayer).
@interface WS243UpdateLayerView : NSView
@property(nonatomic) CGImageRef ws243Image;
@end

@implementation WS243UpdateLayerView
- (BOOL)wantsUpdateLayer
{
    return YES;
}
- (void)updateLayer
{
    self.layer.contents = (__bridge id)self.ws243Image;
}
@end

/// Vista cuyo contenido es una CAMetalLayer pintada de verde con Metal.
@interface WS243MetalView : NSView
@end

@implementation WS243MetalView
- (CALayer*)makeBackingLayer
{
    return [CAMetalLayer layer];
}
@end

namespace
{
struct Rgb
{
    int r = 0;
    int g = 0;
    int b = 0;
};

Rgb pixelAt(const CapturedFrame& frame, int x, int y)
{
    const std::uint8_t* p = frame.pixels + static_cast<std::size_t>(y) * frame.stride + static_cast<std::size_t>(x) * 4;
    return {p[2], p[1], p[0]}; // BGRA en memoria
}

bool near(const Rgb& got, const Rgb& want, int tolerance)
{
    return std::abs(got.r - want.r) <= tolerance && std::abs(got.g - want.g) <= tolerance &&
           std::abs(got.b - want.b) <= tolerance;
}

std::string str(const Rgb& c)
{
    return "(" + std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b) + ")";
}

/// Ventana sin marco que nunca se ordena en pantalla: sus vistas tienen ventana (y su escala) pero nada se ve.
NSWindow* offscreenWindow(NSRect content)
{
    NSWindow* window = [[NSWindow alloc] initWithContentRect:content
                                                   styleMask:NSWindowStyleMaskBorderless
                                                     backing:NSBackingStoreBuffered
                                                       defer:YES];
    window.releasedWhenClosed = NO;
    REQUIRE_FALSE([window isVisible]);
    return window;
}

/// Comprueba el patrón de WS243PatternView en `frame` (sin la franja si `cropped`).
void checkPattern(const CapturedFrame& frame, double scale, bool cropped, int tolerance = 2)
{
    REQUIRE(frame.valid());
    const int bar = static_cast<int>(kBar * scale);
    const int w = frame.width;
    const int h = frame.height;
    const int bodyY = cropped ? h / 2 : bar + (h - bar) / 2;
    INFO("arriba " << str(pixelAt(frame, w / 2, 2)) << " izquierda " << str(pixelAt(frame, w / 4, bodyY)) << " derecha "
                   << str(pixelAt(frame, 3 * w / 4, bodyY)) << " abajo " << str(pixelAt(frame, w / 4, h - 2)));
    if (cropped)
        CHECK(near(pixelAt(frame, w / 4, 0), {0, 255, 0}, tolerance)); // la primera fila ya es el cuerpo
    else
    {
        CHECK(near(pixelAt(frame, w / 2, 2), {255, 0, 0}, tolerance));
        CHECK(near(pixelAt(frame, w / 2, bar - 1), {255, 0, 0}, tolerance));
        CHECK(near(pixelAt(frame, w / 4, bar), {0, 255, 0}, tolerance));
    }
    CHECK(near(pixelAt(frame, w / 4, bodyY), {0, 255, 0}, tolerance));
    CHECK(near(pixelAt(frame, 3 * w / 4, bodyY), {0, 0, 255}, tolerance));
    CHECK(near(pixelAt(frame, w / 4, h - 1), {0, 255, 0}, tolerance));     // abajo: verde, no rojo (sin invertir)
    CHECK(near(pixelAt(frame, 3 * w / 4, h - 1), {0, 0, 255}, tolerance)); // abajo a la derecha: azul
}

/// Imagen de 4x4 de un solo color (sRGB). El llamante la libera.
CGImageRef solidImage(int r, int g, int b)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(nullptr, 4, 4, 8, 16, space,
                                                 static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) |
                                                     static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little));
    CGContextSetRGBFillColor(context, r / 255.0, g / 255.0, b / 255.0, 1.0);
    CGContextFillRect(context, CGRectMake(0, 0, 4, 4));
    CGImageRef image = CGBitmapContextCreateImage(context);
    CGContextRelease(context);
    CGColorSpaceRelease(space);
    return image;
}

void* handleOf(NSView* view)
{
    return (__bridge void*)view;
}

/// Componente JUCE que pinta el mismo patrón que WS243PatternView.
struct PatternComponent final : juce::Component
{
    PatternComponent()
    {
        setOpaque(true);
    }
    void paint(juce::Graphics& g) override
    {
        const auto w = getWidth();
        const auto h = getHeight();
        const int bar = static_cast<int>(kBar);
        g.setColour(juce::Colour(255, 0, 0));
        g.fillRect(0, 0, w, bar);
        g.setColour(juce::Colour(0, 255, 0));
        g.fillRect(0, bar, w / 2, h - bar);
        g.setColour(juce::Colour(0, 0, 255));
        g.fillRect(w / 2, bar, w - w / 2, h - bar);
        g.setColour(juce::Colours::white);
        g.setFont(24.0f);
        g.drawText("BacklineDSP WS-243", 20, bar + 20, 300, 40, juce::Justification::left); // texto: coste realista
        ++paints;
    }
    int paints = 0;
};
} // namespace

TEST_CASE("ws243 capture: no view, no window and an offscreen window are never drawn", "[ws243][capture]")
{
    ScopedJuceRuntime juce;
    @autoreleasepool
    {
        CHECK(captureEditorWindow(nullptr, 0).status == CaptureStatus::NoWindow);
        CHECK_FALSE(editorWindowCapturable(nullptr));
        CHECK(captureViewContent(nullptr, 0, kAllCaptureMethods).status == CaptureStatus::NoWindow);

        WS243PatternView* loose = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
        CHECK(captureEditorWindow(handleOf(loose), 0).status == CaptureStatus::NoWindow); // sin ventana

        NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 200, 100));
        WS243PatternView* view = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
        window.contentView = view;
        // La ventana existe pero no está en pantalla: Hidden, sin dibujar (hallazgo 1 de ADR-0009).
        const auto hidden = captureEditorWindow(handleOf(view), 0);
        CHECK(hidden.status == CaptureStatus::Hidden);
        CHECK(hidden.frame.pixels == nullptr);
        CHECK_FALSE(editorWindowCapturable(handleOf(view)));
        CHECK(captureEditorWindow((__bridge void*)window, 0).status == CaptureStatus::Hidden); // el NSWindow* también
        CHECK(std::string(toString(CaptureMethod::ViewCache)) == "viewCache");
        [window close];
    }
}

TEST_CASE("ws243 capture: an offscreen CoreGraphics view matches pixel by pixel", "[ws243][capture]")
{
    ScopedJuceRuntime juce;
    for (const bool flipped : {false, true})
    {
        INFO("isFlipped " << flipped);
        @autoreleasepool
        {
            NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 400, 240));
            WS243PatternView* view = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 400, 240)];
            view.ws243Flipped = flipped;
            window.contentView = view;
            const double scale = [window backingScaleFactor];

            const auto whole = captureViewContent(handleOf(view), 0, kAllCaptureMethods);
            REQUIRE(whole.status == CaptureStatus::Ok);
            CHECK(whole.method == CaptureMethod::ViewCache);
            CHECK(whole.scale == scale);
            CHECK(whole.frame.width == static_cast<int>(400 * scale));
            CHECK(whole.frame.height == static_cast<int>(240 * scale));
            CHECK(whole.frame.owner != nullptr);
            CHECK_FALSE(isBlankFrame(whole.frame));
            checkPattern(whole.frame, scale, false);

            // Sin la barra de host (40 puntos lógicos): la primera fila ya es el cuerpo verde y azul.
            const auto cropped = captureViewContent(handleOf(view), static_cast<int>(kBar), kAllCaptureMethods);
            REQUIRE(cropped.status == CaptureStatus::Ok);
            CHECK(cropped.frame.width == whole.frame.width);
            CHECK(cropped.frame.height == static_cast<int>((240 - kBar) * scale));
            checkPattern(cropped.frame, scale, true);

            // La barra entera o más: Empty, sin imagen.
            CHECK(captureViewContent(handleOf(view), 240, kAllCaptureMethods).status == CaptureStatus::Empty);
            // Máscara sin los métodos de macOS: no se dibuja nada.
            CHECK(captureViewContent(handleOf(view), 0, 15).status == CaptureStatus::Failed);
            [window close];
        }
    }
}

TEST_CASE("ws243 capture: black, empty, layer content and Metal views", "[ws243][capture]")
{
    ScopedJuceRuntime juce;
    @autoreleasepool
    {
        NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 300, 200));
        NSView* root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
        window.contentView = root;

        // (1) Negro de verdad: Blank y sin imagen (WS-120).
        WS243PatternView* black = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
        black.ws243Black = YES;
        [root addSubview:black];
        const auto blank = captureViewContent(handleOf(black), 0, kAllCaptureMethods);
        CHECK(blank.status == CaptureStatus::Blank);
        CHECK(blank.frame.pixels == nullptr);
        [black removeFromSuperview];

        // (2) Tamaño 0: Empty.
        NSView* zero = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 0, 0)];
        [root addSubview:zero];
        CHECK(captureViewContent(handleOf(zero), 0, kAllCaptureMethods).status == CaptureStatus::Empty);
        [zero removeFromSuperview];

        // (3) Contenido de capa sin drawRect:, en tres variantes; con la arriba roja y el resto naranja. Se anota qué
        // método da cada una por separado; la cadena tiene que dar Ok con los colores en su sitio.
        CGColorRef orange = CGColorCreateSRGB(1.0, 0.5, 0.0, 1.0);
        CGColorRef red = CGColorCreateSRGB(1.0, 0.0, 0.0, 1.0);
        CGImageRef redImage = solidImage(255, 0, 0);
        CGImageRef orangeImage = solidImage(255, 128, 0);
        for (int variant = 0; variant < 3; ++variant)
        {
            const char* names[] = {"capa propia (backgroundColor + subvista)", "layer-hosting (subcapa con contents)",
                                   "updateLayer (contents CGImage)"};
            INFO(names[variant]);
            NSView* layered = nil;
            if (variant == 0)
            {
                layered = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
                layered.wantsLayer = YES;
                layered.layer.backgroundColor = orange;
                NSView* topStrip = [[NSView alloc] initWithFrame:NSMakeRect(0, 200 - kBar, 300, kBar)];
                topStrip.wantsLayer = YES;
                topStrip.layer.backgroundColor = red;
                [layered addSubview:topStrip];
            }
            else if (variant == 1)
            {
                layered = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
                layered.layer = [CALayer layer]; // layer-hosting: la capa es nuestra, AppKit no la dibuja
                layered.wantsLayer = YES;
                layered.layer.backgroundColor = orange;
                CALayer* top = [CALayer layer];
                top.frame = CGRectMake(0, layered.layer.geometryFlipped ? 0 : 200 - kBar, 300, kBar);
                top.contents = (__bridge id)redImage;
                [layered.layer addSublayer:top];
            }
            else
            {
                WS243UpdateLayerView* updating =
                    [[WS243UpdateLayerView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
                updating.ws243Image = orangeImage;
                updating.wantsLayer = YES;
                layered = updating;
                NSView* topStrip = [[NSView alloc] initWithFrame:NSMakeRect(0, 200 - kBar, 300, kBar)];
                topStrip.wantsLayer = YES;
                topStrip.layer.backgroundColor = red;
                [layered addSubview:topStrip];
            }
            [root addSubview:layered];
            [layered displayIfNeeded];
            const auto viewOnly =
                captureViewContent(handleOf(layered), 0, static_cast<std::uint8_t>(CaptureMethod::ViewCache));
            const auto chain = captureViewContent(handleOf(layered), 0, kAllCaptureMethods);
            const auto colours = [](const CaptureResult& r)
            {
                if (r.status != CaptureStatus::Ok)
                    return std::string("-");
                const auto& f = r.frame;
                return "arriba " + str(pixelAt(f, f.width / 2, 2)) + " centro " +
                       str(pixelAt(f, f.width / 2, f.height / 2));
            };
            std::cout << "[ws243][medida] " << names[variant] << ": viewCache -> " << toString(viewOnly.status) << " "
                      << colours(viewOnly) << " | cadena -> " << toString(chain.status) << " / "
                      << toString(chain.method) << std::endl;
            REQUIRE(chain.status == CaptureStatus::Ok);
            CHECK(chain.method == CaptureMethod::ViewCache);
            const auto& f = chain.frame;
            INFO(colours(chain));
            CHECK(near(pixelAt(f, f.width / 2, 2), {255, 0, 0}, 3));              // lo de arriba, arriba
            CHECK(near(pixelAt(f, f.width / 2, f.height / 2), {255, 128, 0}, 3)); // fondo naranja
            CHECK(near(pixelAt(f, f.width / 2, f.height - 2), {255, 128, 0}, 3));
            [layered removeFromSuperview];
        }
        CGColorRelease(orange);
        CGColorRelease(red);
        CGImageRelease(redImage);
        CGImageRelease(orangeImage);

        // (4) Metal: una CAMetalLayer pintada de verde. Ningún método la lee: Blank (se mide y se anota).
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil)
        {
            std::cout << "[ws243][medida] metal: sin dispositivo Metal, no se mide" << std::endl;
        }
        else
        {
            WS243MetalView* metal = [[WS243MetalView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
            metal.wantsLayer = YES;
            [root addSubview:metal];
            auto* metalLayer = (CAMetalLayer*)metal.layer;
            metalLayer.device = device;
            metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
            metalLayer.drawableSize = CGSizeMake(600, 400);
            bool painted = false;
            if (id<CAMetalDrawable> drawable = [metalLayer nextDrawable])
            {
                MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture = drawable.texture;
                pass.colorAttachments[0].loadAction = MTLLoadActionClear;
                pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 1.0, 0.0, 1.0);
                id<MTLCommandQueue> queue = [device newCommandQueue];
                id<MTLCommandBuffer> commands = [queue commandBuffer];
                [[commands renderCommandEncoderWithDescriptor:pass] endEncoding];
                [commands presentDrawable:drawable];
                [commands commit];
                [commands waitUntilCompleted];
                painted = true;
            }
            const auto gpu = captureViewContent(handleOf(metal), 0, kAllCaptureMethods);
            std::cout << "[ws243][medida] metal (CAMetalLayer verde, drawable "
                      << (painted ? "presentado" : "sin drawable") << "): " << toString(gpu.status) << " / "
                      << toString(gpu.method) << std::endl;
            // Lo que se entrega nunca es negro: o Blank sin imagen, u Ok con contenido.
            if (gpu.status == CaptureStatus::Ok)
                CHECK_FALSE(isBlankFrame(gpu.frame));
            else
                CHECK(gpu.status == CaptureStatus::Blank);
            [metal removeFromSuperview];
        }
        [window close];
    }
}

TEST_CASE("ws243 capture: a JUCE component peer is captured with its content", "[ws243][capture][juce]")
{
    ScopedJuceRuntime juce;
    @autoreleasepool
    {
        NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 800, 500));
        NSView* host = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 500)];
        window.contentView = host;
        PatternComponent component;
        component.setBounds(0, 0, 800, 500);
        // Peer de JUCE como subvista de `host` (ventana compartida): no crea ninguna NSWindow ni sale al escritorio.
        component.addToDesktop(0, handleOf(host));
        component.setVisible(true);
        juce.runFor(50);
        auto* peer = component.getPeer();
        REQUIRE(peer != nullptr);
        void* peerView = peer->getNativeHandle(); // lo que da getWindowHandle() de la ventana del editor
        REQUIRE(peerView != nullptr);
        CHECK_FALSE([window isVisible]);
        const double scale = [window backingScaleFactor];

        const int before = component.paints;
        const auto captured = captureViewContent(peerView, 0, kAllCaptureMethods);
        std::cout << "[ws243][medida] componente JUCE (peer con CAMetalLayer de JUCE): " << toString(captured.status)
                  << " / " << toString(captured.method) << " / paint() llamado " << (component.paints - before)
                  << " vez/veces" << std::endl;
        REQUIRE(captured.status == CaptureStatus::Ok);
        CHECK(captured.method == CaptureMethod::ViewCache);
        checkPattern(captured.frame, scale, false, 3);
        // Desde la vista madre (como si el editor fuera una subvista de la ventana del host) sale lo mismo.
        const auto fromHost = captureViewContent(handleOf(host), 0, kAllCaptureMethods);
        REQUIRE(fromHost.status == CaptureStatus::Ok);
        checkPattern(fromHost.frame, scale, false, 3);
        // Con la barra de host recortada.
        const auto cropped = captureViewContent(peerView, static_cast<int>(kBar), kAllCaptureMethods);
        REQUIRE(cropped.status == CaptureStatus::Ok);
        checkPattern(cropped.frame, scale, true, 3);

        // Coste (criterio 5): 20 capturas de 800x500 puntos con la cadena completa.
        constexpr int kRuns = 20;
        double total = 0.0;
        double worst = 0.0;
        for (int i = 0; i < kRuns; ++i)
        {
            const auto r = captureViewContent(peerView, static_cast<int>(kBar), kAllCaptureMethods);
            REQUIRE(r.status == CaptureStatus::Ok);
            total += r.mainMs;
            worst = std::max(worst, r.mainMs);
        }
        std::cout << "[ws243][medida] JUCE 800x500 pt a escala " << scale << " (" << captured.frame.width << "x"
                  << captured.frame.height << " px): media " << total / kRuns << " ms, peor " << worst
                  << " ms por captura (" << kRuns << " capturas, hilo principal)" << std::endl;
        component.removeFromDesktop();
        [window close];
    }
}

TEST_CASE("ws243 capture: cost of a CoreGraphics capture of 800x500 points", "[ws243][capture][medida]")
{
    ScopedJuceRuntime juce;
    @autoreleasepool
    {
        NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 800, 500));
        WS243PatternView* view = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 800, 500)];
        window.contentView = view;
        constexpr int kRuns = 20;
        double total = 0.0;
        double worst = 0.0;
        CaptureResult last;
        for (int i = 0; i < kRuns; ++i)
        {
            last = captureViewContent(handleOf(view), 0, kAllCaptureMethods);
            REQUIRE(last.status == CaptureStatus::Ok);
            total += last.mainMs;
            worst = std::max(worst, last.mainMs);
        }
        std::cout << "[ws243][medida] CoreGraphics 800x500 pt (" << last.frame.width << "x" << last.frame.height
                  << " px): media " << total / kRuns << " ms, peor " << worst << " ms por captura" << std::endl;
        // Una vista negra da Blank tras dibujarse entera y revisarse: el peor caso de coste.
        view.ws243Black = YES;
        total = 0.0;
        for (int i = 0; i < kRuns; ++i)
        {
            const auto r = captureViewContent(handleOf(view), 0, kAllCaptureMethods);
            REQUIRE(r.status == CaptureStatus::Blank);
            total += r.mainMs;
        }
        std::cout << "[ws243][medida] negra 800x500 pt (Blank): media " << total / kRuns << " ms por captura"
                  << std::endl;
        [window close];
    }
}

TEST_CASE("ws243 chain: a macOS capture goes through the store as JPEG with its colours", "[ws243][capture][store]")
{
    ScopedJuceRuntime juce;
    std::optional<ThumbnailImage> served;
    std::optional<ThumbnailMeta> live;
    @autoreleasepool
    {
        NSWindow* window = offscreenWindow(NSMakeRect(0, 0, 800, 500));
        WS243PatternView* view = [[WS243PatternView alloc] initWithFrame:NSMakeRect(0, 0, 800, 500)];
        window.contentView = view;
        auto captured = captureViewContent(handleOf(view), static_cast<int>(kBar), kAllCaptureMethods);
        REQUIRE(captured.status == CaptureStatus::Ok);

        ThumbnailStoreOptions options;
        options.revisionSeed = 5000; // sólo en memoria (sin carpeta): no escribe en disco
        ThumbnailStore store(options);
        store.submit(PluginId{1}, PluginFormatId::Vst3, "ws243.test", std::move(captured.frame));
        REQUIRE(store.waitIdle(std::chrono::seconds(10)));
        CHECK(store.poll());
        live = store.live(PluginId{1});
        REQUIRE(live.has_value());
        CHECK(live->width == 640); // maestra de 640 px
        CHECK(store.catalog(PluginFormatId::Vst3, "ws243.test").has_value());
        bool called = false;
        store.requestLive(PluginId{1}, 320,
                          [&](std::optional<ThumbnailImage> image)
                          {
                              called = true;
                              served = std::move(image);
                          });
        for (int i = 0; i < 100 && !called; ++i)
        {
            (void)store.waitIdle(std::chrono::milliseconds(100));
            store.poll();
        }
        REQUIRE(called);
        [window close];
    }
    REQUIRE(served.has_value());
    CHECK(served->width == 320);
    const auto image = juce::ImageFileFormat::loadFrom(served->jpeg->data(), served->jpeg->size());
    REQUIRE(image.isValid());
    CHECK(image.getWidth() == 320);
    const auto left = image.getPixelAt(80, image.getHeight() / 2);
    const auto right = image.getPixelAt(240, image.getHeight() / 2);
    const auto top = image.getPixelAt(80, 1);
    INFO("izquierda " << left.toDisplayString(false) << " derecha " << right.toDisplayString(false) << " arriba "
                      << top.toDisplayString(false));
    CHECK((left.getGreen() > 200 && left.getRed() < 50 && left.getBlue() < 50));
    CHECK((right.getBlue() > 200 && right.getRed() < 50 && right.getGreen() < 50));
    CHECK(top.getRed() < 60); // sin la franja roja (barra de host recortada)
}
