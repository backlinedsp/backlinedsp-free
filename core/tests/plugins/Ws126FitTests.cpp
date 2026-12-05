// WS-126: el editor nunca se sale del hueco aunque el plugin deshaga la escala de contenido después de aplicarla
// (hallazgo de la QA de WS-114 b con TDR Nova). La ventana del editor vigila durante kEditorFitWatchMs tras cada ajuste
// automático que la ventana según el SO siga dentro del área y que, con escala aplicada, ninguna ventana nativa del
// plugin pase del cuerpo; si no, rechaza la escala (el host recrea sin ella y recorta) o vuelve a recortar.
//
// Ventanas: sólo en la pantalla virtual del host de editores, a la derecha de las reales (Ws123Support.h). Antes de
// cada apertura, guarda de primer plano por pid e inactividad (WindowTestGate.h). Nada se activa ni se simula. El caso
// real
// ([ws126][real], sólo con WS_PLUGIN_TESTS=1) registra el primer plano al empezar y al terminar. Nombres de TEST_CASE
// en ASCII.

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/EditorWindow.h"
#include "plugins/HostedPluginInstance.h"
#include "plugins/JucePluginEditorHost.h"
#include "plugins/JucePluginFormats.h"
#include "plugins/JucePluginInstance.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using RevertScale = backlinedsp::test::TestPlugin::Options::RevertScale;

#if defined(_WIN32)
namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

const char* fitByText(EditorFitBy fitBy)
{
    switch (fitBy)
    {
    case EditorFitBy::Resize:
        return "resize";
    case EditorFitBy::Scale:
        return "scale";
    case EditorFitBy::Clip:
        return "clip";
    case EditorFitBy::None:
        break;
    }
    return "none";
}

const char* revertText(RevertScale mode)
{
    switch (mode)
    {
    case RevertScale::Resize:
        return "Resize (setSize, el host lo ve)";
    case RevertScale::NativeChild:
        return "NativeChild (su ventana nativa crece sin avisar)";
    case RevertScale::TopLevel:
        return "TopLevel (SetWindowPos de la ventana del host)";
    case RevertScale::None:
        break;
    }
    return "None";
}

struct Events final : EditorListener
{
    void onEditorAction(PluginId, EditorAction) override
    {
    }
    void onEditorChanged(PluginId, EditorVisibility visibility, const EditorPlacement& placement) override
    {
        last = placement;
        lastVisibility = visibility;
        ++count;
    }
    void onEditorSizeKnown(PluginId, const EditorSize& size, bool) override
    {
        natural = size; // el tamaño natural que publica el motor (plugins.<id>.editorSize)
    }
    EditorPlacement last;
    EditorVisibility lastVisibility = EditorVisibility::Closed;
    int count = 0;
    EditorSize natural;
};

/// Modo de DPI del hilo (el de JUCE: por monitor v2).
std::string dpiContextText()
{
    const auto context = GetThreadDpiAwarenessContext();
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != 0)
        return "por monitor v2";
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE) != 0)
        return "por monitor v1";
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_SYSTEM_AWARE) != 0)
        return "de sistema";
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE) != 0)
        return "sin DPI";
    return "otro";
}

/// Ventanas nativas visibles dentro de `top` (todas las profundidades): clase, tamaño físico y lógico.
std::string childrenText(HWND top, double factor)
{
    struct Collect
    {
        std::string text;
        double factor;
        int count;
    } collect{{}, factor, 0};
    if (top == nullptr)
        return "-";
    EnumChildWindows(
        top,
        [](HWND child, LPARAM data) -> BOOL
        {
            auto* c = reinterpret_cast<Collect*>(data);
            RECT rect{};
            if (IsWindowVisible(child) == 0 || GetWindowRect(child, &rect) == 0)
                return TRUE;
            wchar_t name[96] = {};
            GetClassNameW(child, name, 96);
            const int w = rect.right - rect.left;
            const int h = rect.bottom - rect.top;
            if (++c->count <= 6)
                c->text += (c->text.empty() ? "" : ", ") + juce::String(name).toStdString() + " " + std::to_string(w) +
                           "x" + std::to_string(h) + " físicos (" + std::to_string(juce::roundToInt(w / c->factor)) +
                           "x" + std::to_string(juce::roundToInt(h / c->factor)) + " lógicos)";
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&collect));
    return collect.text.empty() ? "ninguna" : collect.text + (collect.count > 6 ? ", ..." : "");
}

PluginResolver resolverFor(PluginInstance* instance)
{
    return [instance](PluginId id) -> PluginInstance* { return id == PluginId{1} ? instance : nullptr; };
}

std::unique_ptr<PluginInstance> loadTestPlugin(const test::TestPlugin::Options& options)
{
    test::TestPluginFormat format(PluginFormatId::Vst3, options);
    std::unique_ptr<PluginInstance> created;
    format.instantiate(test::testPluginDescription(), ProcessSetup{},
                       [&](std::unique_ptr<PluginInstance> instance, std::string) { created = std::move(instance); });
    REQUIRE(created != nullptr);
    return created;
}

/// Editor fijo de 800x600 que pinta, con el modo de deshacer la escala pedido.
test::TestPlugin::Options rebelOptions(RevertScale mode, int afterMs)
{
    test::TestPlugin::Options options;
    options.editorWidth = 800;
    options.editorHeight = 600;
    options.editorPaints = true;
    options.editorRevertScale = mode;
    options.editorRevertScaleAfterMs = afterMs;
    return options;
}

/// Hueco sin marco en la pantalla virtual (lógico).
EditorPlacement holePlacement(const juce::Rectangle<int>& hole)
{
    EditorPlacement placement;
    placement.x = hole.getX();
    placement.y = hole.getY();
    placement.width = hole.getWidth();
    placement.height = hole.getHeight();
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::None;
    placement.fit = EditorFit::Auto;
    return placement;
}

juce::Rectangle<int> holeAt(int dx, int dy, int width, int height)
{
    const auto display = virtualDisplays()[0];
    return {display.userX + dx, display.userY + dy, width, height};
}

/// Mayor ventana nativa visible dentro de `top` (físico).
std::pair<int, int> largestChild(HWND top)
{
    std::pair<int, int> largest{0, 0};
    if (top == nullptr)
        return largest;
    EnumChildWindows(
        top,
        [](HWND child, LPARAM data) -> BOOL
        {
            auto* l = reinterpret_cast<std::pair<int, int>*>(data);
            RECT rect{};
            if (IsWindowVisible(child) != 0 && GetWindowRect(child, &rect) != 0)
            {
                l->first = std::max(l->first, static_cast<int>(rect.right - rect.left));
                l->second = std::max(l->second, static_cast<int>(rect.bottom - rect.top));
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&largest));
    return largest;
}

/// Lo que se ve y lo que se publica en un instante.
struct Sample
{
    int atMs = 0;
    HWND window = nullptr;
    RECT rect{};
    bool inside = false;
    std::pair<int, int> child{0, 0};
    EditorPlacement published;
    // --- condición de la QA de WS-114 b: DPI y escala realmente aplicada ---
    UINT dpi = 0;               ///< GetDpiForWindow del editor
    double platformScale = 1.0; ///< la escala de pantalla con la que JUCE coloca la ventana
    double contentScale = 1.0;  ///< la escala de contenido que el host cree aplicada
    std::string children;       ///< ventanas nativas del plugin
    std::string scaleTrace;     ///< lo que el host vio de la escala (EditorSurfaceInfo::scaleTrace)
};

Sample sampleNow(const JucePluginEditorHost& host, const Events& events, const juce::Rectangle<int>& hole, int atMs)
{
    Sample sample;
    sample.atMs = atMs;
    sample.window = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    if (sample.window != nullptr)
        GetWindowRect(sample.window, &sample.rect);
    auto allowed = physicalOf(hole);
    InflateRect(&allowed, 2, 2); // redondeo lógico -> físico
    sample.inside = sample.window != nullptr && sample.rect.left >= allowed.left && sample.rect.top >= allowed.top &&
                    sample.rect.right <= allowed.right && sample.rect.bottom <= allowed.bottom;
    sample.child = largestChild(sample.window);
    sample.published = events.last;
    sample.dpi = sample.window != nullptr ? GetDpiForWindow(sample.window) : 0;
    if (const auto info = host.surfaceInfo(PluginId{1}))
    {
        sample.platformScale = info->scale;
        sample.contentScale = info->contentScale;
        sample.scaleTrace = info->scaleTrace;
    }
    sample.children = childrenText(sample.window, sample.dpi > 0 ? sample.dpi / 96.0 : 1.0);
    return sample;
}

std::string describeSample(const Sample& s, HWND first)
{
    const auto& p = s.published;
    return "t=" + std::to_string(s.atMs) + " ms: publicado scale " + fixed(p.scale, 2) + ", clipped " +
           (p.clipped ? "sí" : "no") + ", fitBy " + fitByText(p.fitBy) + ", " + std::to_string(p.width) + "x" +
           std::to_string(p.height) + " | ventana real (física) " + std::to_string(s.rect.right - s.rect.left) + "x" +
           std::to_string(s.rect.bottom - s.rect.top) + " en (" + std::to_string(s.rect.left) + "," +
           std::to_string(s.rect.top) + "), dentro del hueco " + (s.inside ? "sí" : "NO") +
           " | mayor ventana nativa del plugin " + std::to_string(s.child.first) + "x" +
           std::to_string(s.child.second) + " | HWND " + hexOf(s.window) + (s.window != first ? " (recreada)" : "") +
           " | DPI del editor " + std::to_string(s.dpi) + " (" + fixed(s.dpi / 96.0, 2) +
           "x), escala de pantalla de JUCE " + fixed(s.platformScale, 2) + ", ventana en lógicos " +
           std::to_string(juce::roundToInt((s.rect.right - s.rect.left) / std::max(0.01, s.dpi / 96.0))) + "x" +
           std::to_string(juce::roundToInt((s.rect.bottom - s.rect.top) / std::max(0.01, s.dpi / 96.0))) +
           ", escala de contenido según el host " + fixed(s.contentScale, 2) + " | hijas: " + s.children;
}

/// Bombea JUCE hasta `atMs` desde `start` y toma una muestra.
Sample sampleAt(ScopedJuceRuntime& juce, const JucePluginEditorHost& host, const Events& events,
                const juce::Rectangle<int>& hole, Clock::time_point start, int atMs)
{
    while (msBetween(start, Clock::now()) < atMs)
        juce.runFor(5);
    return sampleNow(host, events, hole, atMs);
}
/// Captura de la ventana del editor tal como se ve: PrintWindow de la ventana (barras y fondo) y, encima, el de cada
/// ventana hija visible (la vista del plugin) recortada a su región visible. Sin marco, PrintWindow de la ventana de
/// nivel superior no recoge la vista nativa cuando lleva región de recorte (WS-115/WS-120).
juce::Image captureEditor(HWND top)
{
    RECT topRect{};
    if (top == nullptr || GetWindowRect(top, &topRect) == 0)
        return {};
    const int width = topRect.right - topRect.left;
    const int height = topRect.bottom - topRect.top;
    if (width <= 0 || height <= 0)
        return {};
    juce::Image canvas(juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    {
        juce::Graphics g(canvas);
        g.fillAll(juce::Colours::black);
        RECT placed{};
        if (const auto base = printWindow(top, false, placed); base.isValid())
            g.drawImageAt(base, 0, 0);
        for (HWND child = GetWindow(top, GW_CHILD); child != nullptr; child = GetWindow(child, GW_HWNDNEXT))
        {
            if (IsWindowVisible(child) == 0)
                continue;
            RECT childRect{};
            GetWindowRect(child, &childRect);
            RECT unused{};
            const auto image = printWindow(child, false, unused);
            if (!image.isValid())
                continue;
            RECT box{0, 0, childRect.right - childRect.left, childRect.bottom - childRect.top};
            if (GetWindowRgnBox(child, &box) == ERROR)
                box = RECT{0, 0, childRect.right - childRect.left, childRect.bottom - childRect.top};
            const int left = static_cast<int>(childRect.left - topRect.left);
            const int topOffset = static_cast<int>(childRect.top - topRect.top);
            g.saveState();
            g.reduceClipRegion(left + static_cast<int>(box.left), topOffset + static_cast<int>(box.top),
                               static_cast<int>(box.right - box.left), static_cast<int>(box.bottom - box.top));
            g.drawImageAt(image, left, topOffset);
            g.restoreState();
        }
    }
    return canvas;
}

/// El hueco (la ventana de prueba) y el editor encima, en sus sitios (físicos), con un pie. true si se escribió.
bool captureHoleAndEditor(HWND app, HWND editor, const fs::path& file, const std::string& notes)
{
    RECT appRect{};
    RECT editorRect{};
    GetWindowRect(app, &appRect);
    if (editor != nullptr)
        GetWindowRect(editor, &editorRect);
    RECT area = appRect;
    if (editor != nullptr)
        UnionRect(&area, &appRect, &editorRect);
    InflateRect(&area, 16, 16);
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    constexpr int footer = 56;
    juce::Image canvas(juce::Image::ARGB, width, height + footer, true, juce::SoftwareImageType());
    {
        juce::Graphics g(canvas);
        g.fillAll(juce::Colour(0xff4a5160));
        RECT placed{};
        if (const auto image = printWindow(app, false, placed); image.isValid())
            g.drawImageAt(image, static_cast<int>(placed.left - area.left), static_cast<int>(placed.top - area.top));
        if (editor != nullptr)
            if (const auto image = captureEditor(editor); image.isValid())
                g.drawImageAt(image, static_cast<int>(editorRect.left - area.left),
                              static_cast<int>(editorRect.top - area.top));
        g.setColour(juce::Colour(0xff1d1f24));
        g.fillRect(0, height, width, footer);
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions(17.0f)));
        g.drawFittedText(juce::String::fromUTF8(notes.c_str()), 10, height + 4, width - 20, footer - 8,
                         juce::Justification::centredLeft, 2);
    }
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    return stream.openedOk() && png.writeImageToStream(canvas, stream);
}

} // namespace

//======================================================================================================================
// TestPlugin
//======================================================================================================================
TEST_CASE("ws126 fit: an editor that undoes the scale later ends clipped inside the hole", "[ws126][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto mode = GENERATE(RevertScale::Resize, RevertScale::NativeChild, RevertScale::TopLevel);
    const int afterMs = GENERATE(100, 300);
    INFO(revertText(mode) << " a los " << afterMs << " ms");
    auto plugin = loadTestPlugin(rebelOptions(mode, afterMs));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto hole = holeAt(60, 60, 600, 300); // 800x600 -> escala 0,5
    const int revertsBefore = test::testEditorScaleReverts();

    requireWindowsAllowed();
    REQUIRE(host.open(PluginId{1}, holePlacement(hole), EditorFocus{false, 0}).ok);
    const auto start = Clock::now();
    const auto first = sampleNow(host, events, hole, 0);
    CHECK(first.published.scale == 0.5); // aceptó la escala
    CHECK(first.published.fitBy == EditorFitBy::Scale);
    const auto mid = sampleAt(juce, host, events, hole, start, 300);
    const auto last = sampleAt(juce, host, events, hole, start, 1000);
    std::cout << "[04] ws126 TestPlugin " << revertText(mode) << " a los " << afterMs << " ms" << std::endl;
    for (const auto* s : {&first, &mid, &last})
        std::cout << "[04]   " << describeSample(*s, first.window) << std::endl;

    CHECK(test::testEditorScaleReverts() > revertsBefore); // de verdad la deshizo
    CHECK(last.inside);
    CHECK(last.published.scale == 1.0);
    CHECK(last.published.clipped);
    CHECK(last.published.fitBy == EditorFitBy::Clip);
    const auto recreations = host.contentScaleRecreations(PluginId{1});
    CHECK(recreations >= 1);
    CHECK(recreations <= 2); // sin bucle
    const auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    std::cout << "[06] ws126 TestPlugin " << revertText(mode) << " a los " << afterMs << " ms: recreaciones "
              << recreations << ", correcciones tardías en la ventana actual " << info->lateFitCorrections
              << ", comprobaciones " << info->fitChecks << " (máx " << fixed(info->fitCheckMaxMs, 3) << " ms, total "
              << fixed(info->fitCheckTotalMs, 3) << " ms)" << std::endl;
    std::cout << "[06]   motivo de la recreación: " << host.recreationNote(PluginId{1}) << std::endl;
    host.close(PluginId{1});
}

// --- WS-134: `window` publicado (HWND actual) y su cambio tras la recreación de WS-126 ---
TEST_CASE("ws134 window: the published window follows the recreation and the old one is gone", "[ws134][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    auto plugin = loadTestPlugin(rebelOptions(RevertScale::Resize, 100));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto hole = holeAt(60, 60, 600, 300); // 800x600 -> escala 0,5; el rebelde la deshace y se recrea

    requireWindowsAllowed();
    REQUIRE(host.open(PluginId{1}, holePlacement(hole), EditorFocus{false, 0}).ok);
    const auto asNumber = [](HWND w) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(w)); };
    const HWND first = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    REQUIRE(first != nullptr);
    CHECK(events.last.window == asNumber(first)); // publicado desde la primera apertura
    CHECK(events.lastVisibility == EditorVisibility::Visible);

    // Espera a la recreación de WS-126 (la vigilancia tarda unos cientos de ms) con tope de 5 s.
    const auto start = Clock::now();
    while (host.contentScaleRecreations(PluginId{1}) == 0 && msBetween(start, Clock::now()) < 5000)
        juce.runFor(10);
    juce.runFor(50);
    REQUIRE(host.contentScaleRecreations(PluginId{1}) >= 1);

    const HWND current = static_cast<HWND>(host.nativeWindowHandle(PluginId{1}));
    REQUIRE(current != nullptr);
    std::cout << "[04] ws134 HWND antes " << hexOf(first) << " (IsWindow " << (IsWindow(first) != 0 ? "sí" : "no")
              << "), después " << hexOf(current) << " (IsWindow " << (IsWindow(current) != 0 ? "sí" : "no")
              << "), publicado " << hexOf(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(events.last.window)))
              << std::endl;
    CHECK(events.last.window == asNumber(current)); // lo publicado es la ventana de ahora
    CHECK(IsWindow(current) != 0);
    if (current != first) // Windows puede reutilizar el valor del handle; si no lo hace, el anterior ya no existe
        CHECK(IsWindow(first) == 0);

    host.close(PluginId{1});
    CHECK(events.lastVisibility == EditorVisibility::Closed);
    CHECK(events.last.window == 0); // sin ventana: 0
}
// --- fin WS-134 ---

// WS-231: el coste de la vigilancia, juzgado SIN umbrales absolutos de un solo evento. Lo que protege el criterio (CA3
// de WS-126: la vigilancia es barata) son dos cosas que no dependen de lo cargado que esté el equipo:
//  1. cuántas comprobaciones hace por `editor.show`: las fija el calendario de kEditorFit* (24 rápidas + 14 lentas =
//  38),
//     así que más de ese número + 4 de margen es que la vigilancia se ha vuelto un bucle caliente;
//  2. cuánto cuesta cada una de media SIN contar la peor: una sola comprobación puede ser desalojada por el
//  planificador
//     (1,02 ms de total en una tanda en serie con el equipo ocupado, con una máxima de 0,147 ms), pero si TODAS cuestan
//     más de 0,25 ms (10 veces lo normal: 0,017-0,028 ms medidos en 13 corridas) la
//     vigilancia es cara. Además, ninguna comprobación suelta puede pasar de 20 ms (bloquearía el hilo de mensajes).
struct WatchCostVerdict
{
    bool countOk = false;
    bool meanOk = false;
    bool worstOk = false;
    double meanWithoutWorstMs = 0.0;
    unsigned maxChecks = 0;
    [[nodiscard]] bool ok() const noexcept
    {
        return countOk && meanOk && worstOk;
    }
};

WatchCostVerdict judgeWatchCost(unsigned checks, double totalMs, double worstMs)
{
    constexpr double kMaxMeanMs = 0.25;
    constexpr double kMaxSingleMs = 20.0;
    WatchCostVerdict v;
    v.maxChecks = static_cast<unsigned>(
        (kEditorFitWatchFastMs + kEditorFitWatchPollMs - 1) / kEditorFitWatchPollMs +
        (kEditorFitWatchMs - kEditorFitWatchFastMs + kEditorFitWatchSlowPollMs - 1) / kEditorFitWatchSlowPollMs + 4);
    v.countOk = checks > 0 && checks <= v.maxChecks;
    v.meanWithoutWorstMs = checks > 1 ? (totalMs - worstMs) / static_cast<double>(checks - 1) : totalMs;
    v.meanOk = v.meanWithoutWorstMs < kMaxMeanMs;
    v.worstOk = worstMs < kMaxSingleMs;
    return v;
}

/// WS-231 (ronda de QA): el criterio ORIGINAL (CA3 de WS-126: menos de 1 ms por editor.show) sobre una SERIE de
/// editor.show repetidos en el mismo test. Un total puntual por encima de 1 ms puede ser el planificador (1,02 ms con
/// una máxima de 0,147 ms); un total sostenido por encima de 1 ms en la MEDIANA de la serie es la vigilancia cara.
struct ShowSample
{
    unsigned checks = 0;
    double totalMs = 0.0;
};

constexpr double kMedianShowCeilingMs = 1.0; ///< CA3 de WS-126

struct SeriesVerdict
{
    double medianMs = 0.0;
    bool medianOk = false;
    bool eachCountOk = false;
    WatchCostVerdict aggregate;
    [[nodiscard]] bool ok() const noexcept
    {
        return medianOk && eachCountOk && aggregate.meanOk && aggregate.worstOk;
    }
};

SeriesVerdict judgeShowSeries(std::vector<ShowSample> samples, double worstMs)
{
    SeriesVerdict v;
    if (samples.empty())
        return v;
    unsigned checks = 0;
    double total = 0.0;
    v.eachCountOk = true;
    std::vector<double> totals;
    for (const auto& s : samples)
    {
        checks += s.checks;
        total += s.totalMs;
        totals.push_back(s.totalMs);
        v.eachCountOk = v.eachCountOk && judgeWatchCost(s.checks, s.totalMs, 0.0).countOk;
    }
    std::sort(totals.begin(), totals.end());
    v.medianMs = totals[totals.size() / 2];
    v.medianOk = v.medianMs < kMedianShowCeilingMs;
    v.aggregate = judgeWatchCost(checks, total, worstMs);
    return v;
}

TEST_CASE("ws231 fit: a series of editor.show is judged by its median against the 1 ms of CA3",
          "[ws126][ws231][nowindow]")
{
    const auto series = [](std::initializer_list<double> totals, double worst)
    {
        std::vector<ShowSample> samples;
        for (const auto t : totals)
            samples.push_back({37, t});
        return judgeShowSeries(samples, worst);
    };
    CHECK(series({0.62, 0.65, 0.70, 0.87, 0.66}, 0.15).ok());
    CHECK(series({1.02, 0.70, 0.65, 0.62, 0.70}, 0.147).ok());                   // 1,02 ms en UNA repetición: no falla
    CHECK_FALSE(series({2.0, 2.1, 1.9, 2.2, 2.0}, 0.1).ok());                    // 2 ms sostenidos: falla (mediana)
    CHECK_FALSE(series({1.2, 1.3, 1.1, 1.4, 0.6}, 0.1).ok());                    // la mayoría por encima de 1 ms: falla
    CHECK_FALSE(judgeShowSeries({{400, 0.5}, {37, 0.5}, {37, 0.5}}, 0.05).ok()); // bucle caliente en un show
    CHECK_FALSE(judgeShowSeries({}, 0.0).ok());
}

TEST_CASE("ws231 fit: the watch cost verdict tells a cheap watch from an expensive one", "[ws126][ws231][nowindow]")
{
    // Lo que se mide hoy (13 corridas): 37 comprobaciones, 0,62-1,02 ms en total, máxima 0,03-0,15
    // ms.
    CHECK(judgeWatchCost(37, 0.624, 0.041).ok());
    CHECK(judgeWatchCost(37, 1.020, 0.147).ok()); // la tanda en serie que dio 1,02 ms: ya no es un fallo
    CHECK(judgeWatchCost(37, 12.0, 11.0).ok());   // una sola comprobación desalojada por el planificador: se tolera...
    CHECK_FALSE(judgeWatchCost(37, 12.0, 21.0).ok()); // ...pero no una que bloquee más de 20 ms
    // La vigilancia se vuelve cara: cada comprobación cuesta 10 veces más (0,3 ms cada una)
    CHECK_FALSE(judgeWatchCost(37, 11.1, 0.4).ok());
    // O se vuelve un bucle caliente: demasiadas comprobaciones por editor.show
    CHECK_FALSE(judgeWatchCost(400, 4.0, 0.05).ok());
    CHECK_FALSE(judgeWatchCost(0, 0.0, 0.0).ok()); // sin comprobaciones no se mide nada
}

TEST_CASE("ws126 fit: a well-behaved scaled editor is left alone and the watch is cheap", "[ws126][window]")
{
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    auto options = rebelOptions(RevertScale::None, 0); // escala por transformación de JUCE, sin deshacerla
    auto plugin = loadTestPlugin(options);
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto hole = holeAt(60, 60, 600, 300);

    requireWindowsAllowed();
    const auto openStart = Clock::now();
    REQUIRE(host.open(PluginId{1}, holePlacement(hole), EditorFocus{false, 0}).ok);
    const double openMs = msBetween(openStart, Clock::now());
    const auto start = Clock::now();
    sampleAt(juce, host, events, hole, start, kEditorFitWatchMs + 300); // toda la vigilancia
    const auto after = sampleNow(host, events, hole, kEditorFitWatchMs + 300);
    CHECK(after.inside);
    CHECK(after.published.scale == 0.5);
    CHECK(after.published.fitBy == EditorFitBy::Scale);
    CHECK(host.contentScaleRecreations(PluginId{1}) == 0);
    auto info = host.surfaceInfo(PluginId{1});
    REQUIRE(info.has_value());
    CHECK(info->lateFitCorrections == 0u);
    CHECK(info->fitChecks > 0u);
    {
        const auto verdict = judgeWatchCost(info->fitChecks, info->fitCheckTotalMs, info->fitCheckMaxMs);
        INFO("editor.open: " << info->fitChecks << " comprobaciones (tope " << verdict.maxChecks
                             << "), media sin la peor " << verdict.meanWithoutWorstMs << " ms, la peor "
                             << info->fitCheckMaxMs << " ms");
        CHECK(verdict.ok());
    }
    const auto checksAfterOpen = info->fitChecks;
    const double totalAfterOpen = info->fitCheckTotalMs;

    // Otros editor.show con colocación (el seguimiento del hueco): cada uno reinicia la vigilancia. Una SERIE de cinco,
    // juzgada por su mediana (WS-231: un total puntual puede ser el planificador).
    constexpr int kShows = 5;
    std::vector<ShowSample> series;
    double showMs = 0.0;
    auto lastChecks = checksAfterOpen;
    auto lastTotal = totalAfterOpen;
    for (int k = 0; k < kShows; ++k)
    {
        requireWindowsAllowed(); // antes de cada orden de mostrar
        const auto showStart = Clock::now();
        REQUIRE(
            host.showAt(PluginId{1}, holePlacement(hole.translated(10 * (1 + k % 2), 0)), EditorFocus{false, 0}).ok);
        showMs = msBetween(showStart, Clock::now());
        sampleAt(juce, host, events, hole, Clock::now(), kEditorFitWatchMs + 300);
        info = host.surfaceInfo(PluginId{1});
        REQUIRE(info.has_value());
        series.push_back({static_cast<unsigned>(info->fitChecks - lastChecks), info->fitCheckTotalMs - lastTotal});
        lastChecks = info->fitChecks;
        lastTotal = info->fitCheckTotalMs;
    }
    const auto checksPerShow = series.back().checks;
    const double msPerShow = series.back().totalMs;
    {
        // CA3: la vigilancia de un editor.show es barata. La peor comprobación del tramo no se conoce por separado: la
        // máxima acumulada del host es una cota por arriba.
        const auto verdict = judgeShowSeries(series, info->fitCheckMaxMs);
        std::string totals;
        for (const auto& sample : series)
            totals += fixed(sample.totalMs, 3) + " ";
        INFO("totales por editor.show (ms): " << totals << "; mediana " << verdict.medianMs << " ms (tope "
                                              << kMedianShowCeilingMs << "), media sin la peor "
                                              << verdict.aggregate.meanWithoutWorstMs << " ms, la peor acumulada "
                                              << info->fitCheckMaxMs << " ms");
        CHECK(verdict.ok());
        std::cout << "[06] ws231 ws126 serie de " << kShows << " editor.show: totales " << totals << "ms; mediana "
                  << fixed(verdict.medianMs, 3) << " ms" << std::endl;
    }
    std::cout << "[06] ws126 vigilancia con un editor que no deshace la escala: editor.open " << fixed(openMs)
              << " ms, editor.show " << fixed(showMs) << " ms; por editor.show " << checksPerShow
              << " comprobaciones en " << fixed(msPerShow, 3) << " ms en total (máx " << fixed(info->fitCheckMaxMs, 3)
              << " ms por comprobación); correcciones " << info->lateFitCorrections << std::endl;

    // fit "none" (lo de WS-063): sin vigilancia.
    auto none = holePlacement(hole);
    none.fit = EditorFit::None;
    REQUIRE(host.showAt(PluginId{1}, none, EditorFocus{false, 0}).ok);
    const auto checksBefore = host.surfaceInfo(PluginId{1})->fitChecks;
    sampleAt(juce, host, events, hole, Clock::now(), 300);
    CHECK(host.surfaceInfo(PluginId{1})->fitChecks == checksBefore);
    host.close(PluginId{1});
}

TEST_CASE("ws126 fit: a hidden editor shown in a new hole stays inside it", "[ws126][window]")
{
    // El caso de WS-114 b: el editor oculto mientras se cambia la densidad y mostrado después con el hueco nuevo.
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto mode = GENERATE(RevertScale::Resize, RevertScale::NativeChild);
    INFO(revertText(mode));
    auto plugin = loadTestPlugin(rebelOptions(mode, 200));
    JucePluginEditorHost host(resolverFor(plugin.get()));
    host.setDisplayProvider(virtualDisplays);
    Events events;
    host.setListener(&events);
    const auto oldHole = holeAt(60, 60, 720, 540);  // escala 0,9
    const auto newHole = holeAt(60, 700, 900, 420); // escala 0,7
    requireWindowsAllowed();
    REQUIRE(host.open(PluginId{1}, holePlacement(oldHole), EditorFocus{false, 0}).ok);
    sampleAt(juce, host, events, oldHole, Clock::now(), 1000);
    host.hide(PluginId{1});
    juce.runFor(50);
    requireWindowsAllowed();
    REQUIRE(host.showAt(PluginId{1}, holePlacement(newHole), EditorFocus{false, 0}).ok);
    const auto start = Clock::now();
    const auto first = sampleNow(host, events, newHole, 0);
    const auto mid = sampleAt(juce, host, events, newHole, start, 300);
    const auto last = sampleAt(juce, host, events, newHole, start, 1000);
    std::cout << "[04] ws126 TestPlugin " << revertText(mode) << ", oculto y mostrado en un hueco nuevo" << std::endl;
    for (const auto* s : {&first, &mid, &last})
        std::cout << "[04]   " << describeSample(*s, first.window) << std::endl;
    CHECK(last.inside);
    CHECK(last.published.clipped);
    CHECK(last.published.fitBy == EditorFitBy::Clip);
    CHECK(host.contentScaleRecreations(PluginId{1}) <= 2);
    host.close(PluginId{1});
}

//======================================================================================================================
// Plugins reales (WS_PLUGIN_TESTS=1): TDR Nova y Valhalla Supermassive.
// WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Antes también FabFilter Pro-Q 4 (en trial)
// y UADx Enigmatic (de pago). Propiedad que cubría Pro-Q 4: un editor real REDIMENSIONABLE, que el host ajusta con
// «resize». Ahora se afirma para cualquier plugin cuyo tamaño natural publicado sea redimensionable; si Supermassive no
// lo es, el ajuste por «resize» de un plugin real deja de cubrirse en Windows (lo cubre el TestPlugin redimensionable
// de [ws126][window]; con plugins reales, la ronda de macOS). UADx (no cabía en ninguna dimensión) tampoco se cubre.
//======================================================================================================================
TEST_CASE("ws126 real: real editors stay inside the hole after a late size change", "[ws126][real][window]")
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    const auto testStart = Clock::now();
    const HWND foregroundAtStart = GetForegroundWindow();
    DWORD foregroundPidAtStart = 0;
    GetWindowThreadProcessId(foregroundAtStart, &foregroundPidAtStart);
    ScopedJuceRuntime juce;
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    const auto vst3 = fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3"));
    const auto bigHole = holeAt(60, 60, 1334, 424);  // el hueco de la QA de WS-114 b
    const auto oldHole = holeAt(60, 600, 1000, 500); // el de WS-115
    TestAppWindow::Options appOptions;
    appOptions.title = L"ws126 app";
    appOptions.label = L"BacklineDSP · ventana de prueba con los huecos";
    {
        const auto display = virtualDisplays()[0];
        appOptions.bounds = physicalOf({display.userX + 20, display.userY, 1420, 1160});
    }
    appOptions.hole = physicalOf(bigHole);
    requireWindowsAllowed();
    TestAppWindow app(appOptions);
    auto format = createJuceVst3Format();
    int shot = 0;
    std::cout << "[04] ws126 DPI: hilo del test (y de JUCE) " << dpiContextText() << "; ventana de prueba "
              << GetDpiForWindow(app.hwnd()) << " dpi; pantalla real " << GetDpiForSystem() << " dpi (sistema)"
              << std::endl;

    bool resizeChecked = false; // WS-255 (C5): ¿algún plugin permitido tiene editor redimensionable?
    for (const auto& name : test::real_plugins::allowedVst3())
    {
        if (!test::real_plugins::allowed(name)) // WS-255: sólo plugins gratuitos
            SKIP(test::real_plugins::rejection(name));
        const auto file = vst3 / (name + ".vst3");
        if (!fs::exists(file))
        {
            std::cout << "[04] ws126 " << name << ": no instalado, se omite" << std::endl;
            continue;
        }
        const auto descriptions = format->describeFile(file);
        REQUIRE_FALSE(descriptions.empty());
        std::unique_ptr<PluginInstance> instance;
        std::string error;
        format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2},
                            [&](std::unique_ptr<PluginInstance> created, std::string e)
                            {
                                instance = std::move(created);
                                error = std::move(e);
                            });
        if (instance == nullptr)
        {
            std::cout << "[04] ws126 " << name << ": no se pudo instanciar (" << error << "), se omite" << std::endl;
            continue;
        }
        const auto label = descriptions.front().ref.name;
        for (const bool viaHide : {false, true})
        {
            JucePluginEditorHost host(resolverFor(instance.get()));
            host.setDisplayProvider(virtualDisplays);
            Events events;
            host.setListener(&events);
            const std::string flow = viaHide ? "abierto en 1000x500, oculto y mostrado en 1334x424 (flujo de WS-114 b)"
                                             : "abierto directamente en 1334x424";
            requireWindowsAllowed();
            if (viaHide)
            {
                REQUIRE(host.open(PluginId{1}, holePlacement(oldHole), EditorFocus{false, 0}).ok);
                sampleAt(juce, host, events, oldHole, Clock::now(), 1000);
                host.hide(PluginId{1});
                juce.runFor(100);
                requireWindowsAllowed();
                REQUIRE(host.showAt(PluginId{1}, holePlacement(bigHole), EditorFocus{false, 0}).ok);
            }
            else
                REQUIRE(host.open(PluginId{1}, holePlacement(bigHole), EditorFocus{false, 0}).ok);
            const auto start = Clock::now();
            std::vector<Sample> samples;
            for (const int at : {0, 300, 1000})
            {
                samples.push_back(sampleAt(juce, host, events, bigHole, start, at));
                if (!outDir.empty() && samples.back().window != nullptr)
                {
                    const auto png = fs::path(outDir) / ("04-real-" + std::to_string(++shot) + "-" +
                                                         (name == test::real_plugins::kNova ? "nova" : "supermassive") +
                                                         (viaHide ? "-oculto-y-mostrado" : "-directo") + "-t" +
                                                         std::to_string(at) + ".png");
                    captureHoleAndEditor(app.hwnd(), samples.back().window, png,
                                         "WS-126 · " + label + ", " + flow + ", t = " + std::to_string(at) +
                                             " ms (hueco 1334x424 recuadrado en azul)");
                }
            }
            sampleAt(juce, host, events, bigHole, start, kEditorFitWatchMs + 300);
            const auto info = host.surfaceInfo(PluginId{1});
            std::cout << "[04] ws126 " << label << ", " << flow << "; tamaño natural publicado " << events.natural.width
                      << "x" << events.natural.height << (events.natural.resizable ? " (redimensionable)" : " (fijo)")
                      << std::endl;
            for (const auto& s : samples)
                std::cout << "[04]   " << describeSample(s, samples.front().window) << std::endl;
            std::cout << "[04]   traza de escala (host): " << (info ? info->scaleTrace : std::string("-")) << std::endl;
            if (const auto note = host.recreationNote(PluginId{1}); !note.empty())
                std::cout << "[04]   ventana recreada; motivo y traza de la destruida: " << note << std::endl;
            std::cout << "[06] ws126 " << label << ", " << flow << ": recreaciones "
                      << host.contentScaleRecreations(PluginId{1}) << ", correcciones tardías "
                      << (info ? info->lateFitCorrections : 0u) << ", comprobaciones " << (info ? info->fitChecks : 0u)
                      << " (máx " << fixed(info ? info->fitCheckMaxMs : 0.0, 3) << " ms, total "
                      << fixed(info ? info->fitCheckTotalMs : 0.0, 3) << " ms)" << std::endl;
            INFO(label << ", " << flow);
            CHECK(samples.back().inside); // CA2: dentro del hueco a los 1000 ms
            if (events.natural.resizable) // antes, Pro-Q 4 (WS-255)
            {
                resizeChecked = true;
                CHECK(samples.back().published.fitBy == EditorFitBy::Resize);
            }
            if (name == test::real_plugins::kNova)
            {
                // Nova no escala lo que pinta (experimento [ws126-nova-rescale]): recortado con barras, a escala 1
                CHECK(samples.back().published.fitBy == EditorFitBy::Clip);
                CHECK(samples.back().published.clipped);
                CHECK(samples.back().published.scale == 1.0);
            }
            host.close(PluginId{1});
            juce.runFor(200);
        }
    }

    const HWND foregroundAtEnd = GetForegroundWindow();
    DWORD foregroundPidAtEnd = 0;
    GetWindowThreadProcessId(foregroundAtEnd, &foregroundPidAtEnd);
    std::cout << "[04] ws126 primer plano al empezar " << hexOf(foregroundAtStart) << " ("
              << test::processExeName(foregroundPidAtStart) << ", pid " << foregroundPidAtStart << "), al terminar "
              << hexOf(foregroundAtEnd) << " (" << test::processExeName(foregroundPidAtEnd) << ", pid "
              << foregroundPidAtEnd << ")"
              << (foregroundAtEnd == foregroundAtStart ? "; el mismo" : "; DISTINTO del inicial (anotado para WS-125)")
              << std::endl;
    std::cout << "[04] ws126 " << app.activationReport(testStart, {GetCurrentProcessId()}) << std::endl;
    // WS-255 (C5): no pasar en silencio sin haber comprobado el redimensionado.
    if (!resizeChecked)
        SKIP("ningún plugin permitido tiene editor redimensionable; se cubre en la ronda de macOS");
}

//======================================================================================================================
// Experimento (oculto): ¿pinta TDR Nova a la escala nueva al reescalarlo ya escalado? (evidencia 08-11b de WS-114 b)
//======================================================================================================================
namespace
{
/// Diferencia media por canal (0-255) entre dos capturas en su zona común; 255 si alguna no es válida.
double meanDifference(const juce::Image& a, const juce::Image& b)
{
    if (!a.isValid() || !b.isValid())
        return 255.0;
    const int width = std::min(a.getWidth(), b.getWidth());
    const int height = std::min(a.getHeight(), b.getHeight());
    if (width <= 0 || height <= 0)
        return 255.0;
    const juce::Image::BitmapData da(a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData db(b, juce::Image::BitmapData::readOnly);
    double sum = 0.0;
    int count = 0;
    for (int y = 0; y < height; y += 2)
        for (int x = 0; x < width; x += 2)
        {
            const auto ca = da.getPixelColour(x, y);
            const auto cb = db.getPixelColour(x, y);
            sum += std::abs(ca.getRed() - cb.getRed()) + std::abs(ca.getGreen() - cb.getGreen()) +
                   std::abs(ca.getBlue() - cb.getBlue());
            ++count;
        }
    return sum / (3.0 * std::max(1, count));
}

void savePng(const juce::Image& image, const fs::path& file)
{
    if (!image.isValid())
        return;
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    png.writeImageToStream(image, stream);
}
} // namespace

TEST_CASE("ws126 experiment: does TDR Nova paint at the new scale when rescaled", "[.][ws126-nova-rescale]")
{
    // Con marco nativo: PrintWindow no captura bien las ventanas sin marco (WS-115/WS-120). Sin la vigilancia de
    // WS-126, para ver lo que hace Nova por sí solo.
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1");
    requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    const auto outDir = envOr("WS_PLUGIN_TESTS_OUT", "");
    const auto file =
        fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3")) / "TDR Nova.vst3";
    if (!test::real_plugins::allowed(file.string())) // WS-255
        SKIP(test::real_plugins::rejection(file.string()));
    REQUIRE(fs::exists(file));
    auto format = createJuceVst3Format();
    const auto descriptions = format->describeFile(file);
    REQUIRE_FALSE(descriptions.empty());
    std::unique_ptr<PluginInstance> instance;
    format->instantiate(descriptions.front(), ProcessSetup{48000.0, 64, 2},
                        [&](std::unique_ptr<PluginInstance> created, std::string) { instance = std::move(created); });
    REQUIRE(instance != nullptr);
    struct RestoreWatch
    {
        ~RestoreWatch()
        {
            setEditorFitWatchEnabled(true);
        }
    } restore;
    setEditorFitWatchEnabled(false);
    // Nova mide 830x598 (bajo la barra de host): 680x490 -> 0,80; 600x430 -> 0,70; 900x650 -> 1.
    const int bar = kEditorHostBarHeight;
    const auto framed = [&](int width, int height)
    {
        auto placement = holePlacement(holeAt(60, 60, width, height + bar));
        placement.frame = EditorFrame::Native;
        return placement;
    };
    const auto at08 = framed(680, 490);
    const auto at07 = framed(600, 430);
    const auto at10 = framed(900, 650);
    const auto settle = [&](int ms) { juce.runFor(ms); };
    int shot = 0;
    const auto run =
        [&](const std::string& slug, const std::string& label, const std::function<void(JucePluginEditorHost&)>& steps)
    {
        JucePluginEditorHost host(resolverFor(instance.get()));
        host.setDisplayProvider(virtualDisplays);
        Events events;
        host.setListener(&events);
        requireWindowsAllowed();
        steps(host);
        settle(1000);
        const auto now = sampleNow(host, events, holeAt(60, 60, 900, 650 + bar), 1000);
        RECT placed{};
        const auto image = printWindow(now.window, false, placed);
        std::cout << "[04] ws126 experimento Nova | " << label << ": natural " << events.natural.width << "x"
                  << events.natural.height << "; captura " << image.getWidth() << "x" << image.getHeight() << "; "
                  << describeSample(now, now.window) << std::endl;
        std::cout << "[04] ws126 experimento Nova | " << label << ": traza de escala (host): " << now.scaleTrace
                  << std::endl;
        if (!outDir.empty())
            savePng(image, fs::path(outDir) / ("04-experimento-nova-" + std::to_string(++shot) + "-" + slug + ".png"));
        host.close(PluginId{1});
        settle(300);
        return image;
    };
    const auto fresh = run("de-cero-070", "abierto de cero a 0,70 (lo que daría recrear la ventana)",
                           [&](JucePluginEditorHost& host) { host.open(PluginId{1}, at07, EditorFocus{false, 0}); });
    const auto visible = run("080-visible-070", "0,80 y después 0,70 con la ventana visible",
                             [&](JucePluginEditorHost& host)
                             {
                                 host.open(PluginId{1}, at08, EditorFocus{false, 0});
                                 settle(1000);
                                 host.showAt(PluginId{1}, at07, EditorFocus{false, 0});
                             });
    const auto hidden = run("080-oculto-070", "0,80, oculto y mostrado en 0,70 (flujo de WS-114 b)",
                            [&](JucePluginEditorHost& host)
                            {
                                host.open(PluginId{1}, at08, EditorFocus{false, 0});
                                settle(1000);
                                host.hide(PluginId{1});
                                settle(100);
                                host.showAt(PluginId{1}, at07, EditorFocus{false, 0});
                            });
    const auto viaOne = run("080-1-070", "0,80, después 1 y después 0,70",
                            [&](JucePluginEditorHost& host)
                            {
                                host.open(PluginId{1}, at08, EditorFocus{false, 0});
                                settle(1000);
                                host.showAt(PluginId{1}, at10, EditorFocus{false, 0});
                                settle(1000);
                                host.showAt(PluginId{1}, at07, EditorFocus{false, 0});
                            });
    const auto freshAgain =
        run("de-cero-070-otra-vez", "abierto de cero a 0,70 otra vez (ruido entre aperturas)",
            [&](JucePluginEditorHost& host) { host.open(PluginId{1}, at07, EditorFocus{false, 0}); });
    std::cout << "[04] ws126 experimento Nova | diferencia media con «de cero a 0,70» (0 = igual, 255 = nada que ver): "
              << "otra vez de cero " << fixed(meanDifference(fresh, freshAgain), 1) << ", visible "
              << fixed(meanDifference(fresh, visible), 1) << ", oculto y mostrado "
              << fixed(meanDifference(fresh, hidden), 1) << ", pasando por 1 "
              << fixed(meanDifference(fresh, viaOne), 1) << std::endl;
}
#endif
