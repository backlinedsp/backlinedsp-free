#pragma once

// WS-124/WS-128: apoyo de las pruebas reales con el motor (captura de ventanas, registro del primer plano, la app
// completa fuera del escritorio y las guardas de seguridad). Nombres de TEST_CASE sólo ASCII.

#include "CaptureCompose.h"
#include "Ws032bSupport.h"

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/KeyBridge.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <sstream>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;
using backlinedsp::ws131::captureWindow;

namespace
{
std::string envText(const char* name, const std::string& fallback = {})
{
    const auto value = getEnv(name);
    return value.empty() ? fallback : value;
}

/// HWND y pid del primer plano ahora mismo, para el registro (y para comprobar que no lo robamos).
struct Foreground
{
    std::uintptr_t hwnd = 0;
    unsigned long pid = 0;
    std::string title;
};

Foreground foreground()
{
    Foreground f;
#if defined(_WIN32)
    HWND w = GetForegroundWindow();
    f.hwnd = reinterpret_cast<std::uintptr_t>(w);
    DWORD pid = 0;
    if (w != nullptr)
        GetWindowThreadProcessId(w, &pid);
    f.pid = pid;
    char title[128] = {};
    if (w != nullptr)
        GetWindowTextA(w, title, static_cast<int>(sizeof title));
    f.title = title;
#endif
    return f;
}

unsigned long ownPid()
{
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return 0;
#endif
}

long long idleMs()
{
#if defined(_WIN32)
    LASTINPUTINFO li{sizeof(li)};
    if (GetLastInputInfo(&li))
        return static_cast<long long>(GetTickCount() - li.dwTime);
#endif
    return -1;
}

/// Registro del primer plano: una línea con el HWND, el pid, el título y la inactividad del usuario; anota si cambió
/// respecto a la anterior.
struct ForegroundLog
{
    Foreground last = foreground();
    void note(const std::string& where)
    {
        const auto now = foreground();
        const bool changed = now.hwnd != last.hwnd || now.pid != last.pid;
        std::cout << "[04] primer plano (" << where << "): hwnd=0x" << std::hex << now.hwnd << std::dec
                  << " pid=" << now.pid << " titulo='" << now.title << "' inactividad=" << idleMs() << " ms"
                  << (changed ? " CAMBIO (antes hwnd=0x" + hexText(last.hwnd) + " pid=" + std::to_string(last.pid) + ")"
                              : std::string(" sin cambios"))
                  << " pid propio=" << ownPid() << std::endl;
        last = now;
    }
    static std::string hexText(std::uintptr_t v)
    {
        std::ostringstream o;
        o << std::hex << v;
        return o.str();
    }
};

/// Porcentaje de píxeles no negros de una imagen (0 = PrintWindow devolvió negro o vacío).
double nonBlackPercent(const juce::Image& image)
{
    if (!image.isValid())
        return -1.0;
    long long lit = 0, total = 0;
    for (int y = 0; y < image.getHeight(); y += 2)
        for (int x = 0; x < image.getWidth(); x += 2)
        {
            const auto c = image.getPixelAt(x, y);
            lit += (c.getRed() > 8 || c.getGreen() > 8 || c.getBlue() > 8) ? 1 : 0;
            ++total;
        }
    return total > 0 ? 100.0 * static_cast<double>(lit) / static_cast<double>(total) : 0.0;
}

void savePng(const juce::Image& image, const fs::path& file)
{
    if (!image.isValid())
        return;
    const juce::File out(juce::String(file.wstring().c_str()));
    out.getParentDirectory().createDirectory();
    out.deleteFile();
    juce::FileOutputStream stream(out);
    juce::PNGImageFormat png;
    if (stream.openedOk())
        png.writeImageToStream(image, stream);
}

json editorNode(EditorRig& rig, PluginId id)
{
    const auto raw = rig.rawState();
    if (!raw.contains("editors") || !raw["editors"].contains(toString(id)))
        return nullptr;
    return raw["editors"][toString(id)];
}

juce::Rectangle<int> boundsOf(const json& node)
{
    return {node["bounds"]["x"].get<int>(), node["bounds"]["y"].get<int>(), node["bounds"]["width"].get<int>(),
            node["bounds"]["height"].get<int>()};
}

std::int64_t windowOf(EditorRig& rig, PluginId id)
{
    return rig.source.pluginDetail(id).editorWindow;
}

/// HWND vigente del editor: el que publica el estado del motor si lo trae (el motor puede recrear la ventana), y si
/// no, el último que devolvió un comando. Registra el HWND, IsWindow, IsWindowVisible y el rect.
std::int64_t freshWindow(EditorRig& rig, PluginId id, const std::string& where)
{
    // WS-134: el HWND publicado en `editors[id].window` (proyectado), no el de la respuesta del comando
    const std::int64_t handle = rig.editorWindowNow(id, where);
#if defined(_WIN32)
    auto* hwnd = reinterpret_cast<HWND>(static_cast<std::intptr_t>(handle));
    RECT r{};
    if (hwnd != nullptr && IsWindow(hwnd) != 0 && GetWindowRect(hwnd, &r) != 0)
        std::cout << "[08] editor " << toString(id) << " (" << where << ") rect=(" << r.left << "," << r.top << " "
                  << r.right - r.left << "x" << r.bottom - r.top << ")" << std::endl;
#endif
    return handle;
}

int outcomesOf(EditorRig& rig, const std::string& type)
{
    int n = 0;
    for (const auto& o : rig.outcomes)
        n += o.type == type ? 1 : 0;
    return n;
}

/// Tamaño real de la ventana del editor según el sistema (no según el motor), para ver el defecto de WS-126.
std::string realWindowText(EditorRig& rig, PluginId id)
{
#if defined(_WIN32)
    RECT r{};
    auto* hwnd = reinterpret_cast<HWND>(static_cast<std::intptr_t>(windowOf(rig, id)));
    if (hwnd != nullptr && IsWindow(hwnd) && GetWindowRect(hwnd, &r))
        return std::to_string(r.right - r.left) + "x" + std::to_string(r.bottom - r.top) + " en (" +
               std::to_string(r.left) + "," + std::to_string(r.top) + ")";
#else
    (void)rig;
    (void)id;
#endif
    return "sin ventana";
}

/// La app completa (fuera del escritorio) y sus capturas, con la ventana del editor del motor compuesta en el hueco.
struct App
{
    App(EditorRig& rigIn, fs::path outDir) : rig(rigIn), out(std::move(outDir))
    {
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        shell = std::make_unique<AppShell>(rig.source, o);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->setTextFocusProbe([] { return false; });
        shell->rack().setPluginLibrary(&rig.source, {}); // la biblioteca real del motor, sólo en memoria
        root.addAndMakeVisible(*shell);
        const auto origin = EditorRig::offscreenOrigin();
        root.setBounds(origin.x, origin.y, 1366, 768);
        shell->setBounds(0, 0, 1366, 768);
        // Las flotantes caen en la pantalla virtual 0 del motor, nunca en el escritorio real, y sin primer plano
        const auto virtualDisplay = makeVirtualDisplays()[0];
        auto& floats = shell->rack().floatingEditors();
        floats.setAreasOverride(
            {{virtualDisplay.userX, virtualDisplay.userY, virtualDisplay.userWidth, virtualDisplay.userHeight}});
        floats.setDisplayOverride(0);
        floats.setForegroundRequests(false);
        // El panel del plugin nace sin apertura automática, en la pantalla virtual 0 y sin pedir el primer plano
        shell->rack().onPluginScreenCreated = [](PluginScreen& s)
        {
            s.setForegroundRequests(false);
            s.setDisplayOverride(0);
            s.setAutoOpenAllowed(false);
        };
        tick();
    }
    ~App()
    {
        shell.reset();
    }
    void tick()
    {
        shell->refresh(juce::Time::getMillisecondCounter());
    }
    void settle(int ms)
    {
        rig.settle(ms);
        tick();
    }
    RackView& rack()
    {
        return shell->rack();
    }
    /// Abre el editor del panel que ya está en pantalla, tras la guarda de seguridad. SKIP si no se puede ahora.
    void openGuarded(PluginId plugin, const char* what)
    {
        auto* screen = rack().pluginScreen();
        REQUIRE(screen != nullptr);
        REQUIRE(rack().pluginScreenVisible());
        WS032B_BEFORE_OPEN(*screen);
        screen->setAutoOpenAllowed(true); // tras la guarda
        const bool opened = rig.waitFor([&] { return rig.source.pluginDetail(plugin).editor == EditorStatus::Visible; },
                                        std::chrono::seconds(30));
        screen->setAutoOpenAllowed(false); // la siguiente apertura vuelve a pasar la guarda
        INFO(what);
        REQUIRE(opened);
        settle(1500); // primer pintado del editor
    }
    /// PNG del estado: la app con la ventana del editor compuesta en el hueco del panel si está a la vista.
    void shot(const std::string& name, PluginId editorOf = {}, bool zoomRight = false)
    {
        juce::Rectangle<int> zoomCrop;
        if (out.empty())
            return;
        tick();
        auto app = shell->createComponentSnapshot(shell->getLocalBounds(), true, 1.0f);
        if (editorOf.isValid() && rack().pluginScreenVisible() && rack().pluginScreen() != nullptr)
        {
            const auto hw = freshWindow(rig, editorOf, name);
            const auto shot = backlinedsp::ws131::captureLogical(hw);
            const auto& inside = shot.image;
            std::cout << "[08] captura " << name << ": PrintWindow del editor "
                      << (inside.isValid()
                              ? std::to_string(inside.getWidth()) + "x" + std::to_string(inside.getHeight())
                              : std::string("sin imagen"))
                      << ", pixeles no negros " << nonBlackPercent(inside) << " %" << std::endl;
            if (inside.isValid())
            {
                auto* screen = rack().pluginScreen();
                const auto body = screen->bodyBounds();
                const auto origin = shell->getLocalPoint(screen, body.getPosition());
                // La imagen es física (DPI de la ventana del editor): captureCompose la reduce al lienzo lógico
                const int lw = shot.logicalWidth();
                std::cout << "[08] DPI de la ventana del editor " << name << ": x" << shot.dpiScale << " ("
                          << inside.getWidth() << "x" << inside.getHeight() << " fisicos -> " << lw << "x"
                          << shot.logicalHeight() << " logicos)" << std::endl;
                app = backlinedsp::ws131::captureCompose(app, shot, origin, body.withPosition(origin));
                if (zoomRight)
                {
                    // Recorte ampliado (x4) del borde derecho del hueco, para ver la barra de desplazamiento
                    const juce::Rectangle<int> crop(std::max(0, origin.x + std::min(lw, body.getWidth()) - 60),
                                                    origin.y, 80, 200);
                    std::cout << "[08] recorte " << name << ": x=" << crop.getX() << " y=" << crop.getY()
                              << " 80x200 (borde derecho del editor de lw=" << lw << " px logicos, "
                              << "hueco en x=" << origin.x << " ancho " << body.getWidth() << ")" << std::endl;
                    zoomCrop = crop;
                }
            }
        }
        savePng(app, out / (name + ".png"));
        if (!zoomCrop.isEmpty()) // el recorte sale del PNG ya guardado
        {
            const auto saved =
                juce::ImageFileFormat::loadFrom(juce::File(juce::String((out / (name + ".png")).wstring().c_str())));
            if (saved.isValid())
            {
                juce::Image piece(juce::Image::ARGB, 320, 800, true, juce::SoftwareImageType());
                juce::Graphics pg(piece);
                pg.drawImage(saved, 0, 0, 320, 800, zoomCrop.getX(), zoomCrop.getY(), zoomCrop.getWidth(),
                             zoomCrop.getHeight());
                savePng(piece, out / (name + "-zoom.png"));
            }
        }
    }
    EditorRig& rig;
    fs::path out;
    juce::Component root;
    std::unique_ptr<AppShell> shell;
};

/// Antes de restaurar una ventana (aparece de nuevo): la misma guarda que antes de una apertura.
#define WS124_BEFORE_RESTORE(app_)                                                                                     \
    do                                                                                                                 \
    {                                                                                                                  \
        auto* screen_ = (app_).rack().pluginScreen();                                                                  \
        REQUIRE(screen_ != nullptr);                                                                                   \
        WS032B_BEFORE_OPEN(*screen_);                                                                                  \
    } while (false)

#define WS124_BEFORE_FLOAT(floats_, id_)                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        const auto hazard_ = ::backlinedsp::ws032b::placementHazard((floats_).placementFor(id_));                      \
        INFO("colocacion insegura, no se abre: " << hazard_);                                                          \
        REQUIRE(hazard_.empty());                                                                                      \
        if (const auto blocker_ = ::backlinedsp::ws032b::windowBlocker(); !blocker_.empty())                           \
            SKIP("ventana de prueba no abierta: " << blocker_);                                                        \
    } while (false)

} // namespace
