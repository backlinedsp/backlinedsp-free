// WS-123 (parte UI): demostración de funcionamiento 08. La UI real (ProtocolRackSource + PluginScreen + FloatingEditors
// + EditorOwnership con OwnedWindows de ámbito «otro proceso») contra `backlinedsp-free --engine --audio=simulated` en
// OTRO proceso con TDR Nova y Valhalla Supermassive reales (WS-255: sólo gratuitos; antes Pro-Q 4). La «app» es una
// ventana propia (otro hilo) y «otra aplicación» una segunda ventana propia: nunca se toca una ajena. Todo fuera del
// escritorio real, sin activar nada ni entrada simulada, tras comprobar por pid el primer plano y la inactividad antes
// de cada apertura. Oculto:
// `[.][ws123-ui-demo]`, con WS123_UI_DEMO_OUT=<carpeta> para los PNG. Sólo Windows.

#include "Ws032bSupport.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/EditorOwnership.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "plugins/PluginCatalogImpl.h"
#include "plugins/ScanProtocol.h"

#include <catch2/catch_test_macros.hpp>

#include <condition_variable>
#include <functional>
#include <iostream>
#include <mutex>
#include <thread>

#if defined(_WIN32)

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;
using json = nlohmann::json;

namespace
{
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point from)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
}

std::uint64_t valueOf(HWND w)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(w));
}

RECT physicalOf(juce::Rectangle<int> logical)
{
    const auto p = juce::Desktop::getInstance().getDisplays().logicalToPhysical(logical);
    return RECT{p.getX(), p.getY(), p.getRight(), p.getBottom()};
}

bool outsideRealDesktop(const RECT& rect)
{
    return MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) == nullptr;
}

bool isAbove(HWND upper, HWND lower)
{
    for (HWND w = GetWindow(upper, GW_HWNDNEXT); w != nullptr; w = GetWindow(w, GW_HWNDNEXT))
        if (w == lower)
            return true;
    return false;
}

int zIndex(HWND window)
{
    int index = 0;
    for (HWND w = GetTopWindow(nullptr); w != nullptr; w = GetWindow(w, GW_HWNDNEXT), ++index)
        if (w == window)
            return index;
    return -1;
}

/// `window` justo por encima de la más alta de `targets`, sin activar (la parte de orden Z de «activar»).
void moveJustAbove(HWND window, const std::vector<HWND>& targets)
{
    HWND highest = nullptr;
    int best = -1;
    for (HWND t : targets)
        if (const int z = zIndex(t); z >= 0 && (best < 0 || z < best))
        {
            best = z;
            highest = t;
        }
    if (highest == nullptr || isAbove(window, highest))
        return;
    HWND after = GetWindow(highest, GW_HWNDPREV);
    while (after == window)
        after = GetWindow(after, GW_HWNDPREV);
    SetWindowPos(window, after != nullptr ? after : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

bool inAltTab(HWND window)
{
    if (IsWindowVisible(window) == 0)
        return false;
    const auto ex = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((ex & WS_EX_APPWINDOW) != 0)
        return true;
    if ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) != 0)
        return false;
    return GetWindow(window, GW_OWNER) == nullptr;
}

//----------------------------------------------------------------------------------------------------------------------
// Captura compuesta (PrintWindow de cada ventana, también de otro proceso, pegada en su sitio y en el orden Z real)
//----------------------------------------------------------------------------------------------------------------------
juce::Image printWindow(HWND window, RECT& placedAt)
{
    RECT rect{};
    GetWindowRect(window, &rect);
    placedAt = rect;
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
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
    const bool printed = PrintWindow(window, memoryDc, 2u /* PW_RENDERFULLCONTENT */) != 0;
    GdiFlush();
    juce::Image image(juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    bool anyLight = false;
    {
        juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
        const auto* source = static_cast<const std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto* px = source + (static_cast<std::size_t>(y) * width + x) * 4;
                anyLight = anyLight || px[0] > 8 || px[1] > 8 || px[2] > 8;
                data.setPixelColour(x, y, juce::Colour(px[2], px[1], px[0], static_cast<std::uint8_t>(255)));
            }
    }
    SelectObject(memoryDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screen);
    return printed && anyLight ? image : juce::Image{};
}

bool captureComposite(const std::vector<HWND>& windows, const fs::path& file, const std::string& notes)
{
    std::vector<HWND> visible;
    for (HWND w = GetTopWindow(nullptr); w != nullptr; w = GetWindow(w, GW_HWNDNEXT))
        if (std::find(windows.begin(), windows.end(), w) != windows.end() && IsWindowVisible(w) != 0 &&
            IsIconic(w) == 0)
            visible.push_back(w);
    RECT area{};
    bool first = true;
    for (HWND w : windows)
    {
        if (IsWindow(w) == 0 || IsIconic(w) != 0)
            continue;
        RECT r{};
        GetWindowRect(w, &r);
        if (r.right - r.left <= 0)
            continue;
        if (first)
            area = r;
        else
            UnionRect(&area, &area, &r);
        first = false;
    }
    if (first)
        return false;
    constexpr int margin = 24;
    constexpr int footer = 64;
    InflateRect(&area, margin, margin);
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    juce::Image canvas(juce::Image::ARGB, width, height + footer, true, juce::SoftwareImageType());
    auto graphics = std::make_unique<juce::Graphics>(canvas);
    auto& g = *graphics;
    g.fillAll(juce::Colour(0xff4a5160));
    for (auto it = visible.rbegin(); it != visible.rend(); ++it)
    {
        RECT placed{};
        auto image = printWindow(*it, placed);
        if (!image.isValid())
        {
            g.setColour(juce::Colours::black);
            g.fillRect(static_cast<int>(placed.left - area.left), static_cast<int>(placed.top - area.top),
                       static_cast<int>(placed.right - placed.left), static_cast<int>(placed.bottom - placed.top));
            continue;
        }
        g.drawImageAt(image, static_cast<int>(placed.left - area.left), static_cast<int>(placed.top - area.top));
    }
    g.setColour(juce::Colour(0xff1d1f24));
    g.fillRect(0, height, width, footer);
    g.setColour(juce::Colours::white);
    g.setFont(juce::Font(juce::FontOptions(18.0f)));
    g.drawFittedText(juce::String::fromUTF8(notes.c_str()), 12, height + 4, width - 24, footer - 8,
                     juce::Justification::centredLeft, 3);
    graphics.reset();
    const juce::File output(juce::String(file.wstring().c_str()));
    output.deleteFile();
    juce::FileOutputStream stream(output);
    juce::PNGImageFormat png;
    return stream.openedOk() && png.writeImageToStream(canvas, stream);
}

//----------------------------------------------------------------------------------------------------------------------
// «App» y «otra aplicación»: dos ventanas propias en su propio hilo
//----------------------------------------------------------------------------------------------------------------------
class WindowsThread
{
public:
    WindowsThread(RECT appBounds, RECT otherBounds) : appBounds_(appBounds), otherBounds_(otherBounds)
    {
        thread_ = std::thread([this] { threadMain(); });
        std::unique_lock<std::mutex> lock(mutex_);
        started_.wait(lock, [this] { return ready_; });
    }
    ~WindowsThread()
    {
        if (thread_.joinable())
        {
            PostThreadMessageW(threadId_, kQuit, 0, 0);
            thread_.join();
        }
    }
    HWND app() const noexcept
    {
        return app_;
    }
    HWND other() const noexcept
    {
        return other_;
    }
    void post(std::function<void()> task)
    {
        done_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            job_ = std::move(task);
        }
        PostThreadMessageW(threadId_, kRun, 0, 0);
    }
    bool done() const noexcept
    {
        return done_.load();
    }

private:
    static constexpr UINT kRun = WM_APP + 0x123;
    static constexpr UINT kQuit = WM_APP + 0x124;

    HWND makeWindow(const wchar_t* title, const RECT& r)
    {
        return CreateWindowExW(WS_EX_NOACTIVATE, L"ws123UiDemoWindow", title, WS_OVERLAPPEDWINDOW, r.left, r.top,
                               r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandleW(nullptr),
                               nullptr);
    }

    void threadMain()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ws123UiDemoWindow";
        wc.hbrBackground = CreateSolidBrush(RGB(36, 38, 46));
        RegisterClassW(&wc);
        threadId_ = GetCurrentThreadId();
        app_ = makeWindow(L"BacklineDSP (ventana de prueba, duena)", appBounds_);
        other_ = makeWindow(L"Otra aplicacion (como VS Code)", otherBounds_);
        ShowWindow(app_, SW_SHOWNOACTIVATE);
        ShowWindow(other_, SW_SHOWNOACTIVATE);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_ = true;
        }
        started_.notify_all();
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            if (message.message == kQuit)
                break;
            if (message.message == kRun)
            {
                std::function<void()> job;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    job = std::move(job_);
                }
                if (job)
                    job();
                done_ = true;
                continue;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        DestroyWindow(other_);
        DestroyWindow(app_);
    }

    RECT appBounds_, otherBounds_;
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable started_;
    bool ready_ = false;
    DWORD threadId_ = 0;
    HWND app_ = nullptr;
    HWND other_ = nullptr;
    std::function<void()> job_;
    std::atomic<bool> done_{false};
};

/// `backlinedsp-free --engine` en un proceso hijo dentro de un Job con KILL_ON_JOB_CLOSE.
struct ChildEngine
{
    ChildEngine(const fs::path& exe, const std::wstring& arguments)
    {
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        std::wstring commandLine = L"\"" + exe.wstring() + L"\" " + arguments;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        started = CreateProcessW(exe.wstring().c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                 CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info) != 0;
        if (started)
        {
            AssignProcessToJobObject(job, info.hProcess);
            ResumeThread(info.hThread);
        }
    }
    ~ChildEngine()
    {
        if (started && WaitForSingleObject(info.hProcess, 0) == WAIT_TIMEOUT)
        {
            TerminateProcess(info.hProcess, 99);
            WaitForSingleObject(info.hProcess, 5000);
        }
        if (info.hThread != nullptr)
            CloseHandle(info.hThread);
        if (info.hProcess != nullptr)
            CloseHandle(info.hProcess);
        if (job != nullptr)
            CloseHandle(job);
    }
    ChildEngine(const ChildEngine&) = delete;
    ChildEngine& operator=(const ChildEngine&) = delete;
    HANDLE job = nullptr;
    PROCESS_INFORMATION info{};
    bool started = false;
};

fs::path engineExe()
{
    if (const auto fromEnv = getEnv("WS123_ENGINE_EXE"); !fromEnv.empty())
        return fs::path(fromEnv);
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const fs::path here(self.getParentDirectory().getFullPathName().toWideCharPointer()); // .../core/ui/tests/Release
    return (here / ".." / ".." / ".." / ".." / "free" / "backlinedsp-free_artefacts" / "Release" /
            "backlinedsp-free.exe")
        .lexically_normal();
}

/// Fracción de píxeles «encendidos» (algún canal > 24) de una rejilla sobre la ventana, por tres vías: PrintWindow con
/// PW_RENDERFULLCONTENT (la de las capturas), PrintWindow sin banderas y BitBlt de la pantalla (sólo vale dentro de
/// un monitor; la zona virtual está fuera de todos y sale negra). -1 si no se pudo leer.
double litFraction(HWND window, int mode)
{
    RECT rect{};
    GetWindowRect(window, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0)
        return -1.0;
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
    bool ok = false;
    if (mode == 0)
        ok = PrintWindow(window, memoryDc, 2u) != 0;
    else if (mode == 1)
        ok = PrintWindow(window, memoryDc, 0u) != 0;
    else
        ok = BitBlt(memoryDc, 0, 0, width, height, screen, rect.left, rect.top, SRCCOPY) != 0;
    GdiFlush();
    int lit = 0;
    int total = 0;
    if (ok)
        for (int y = 0; y < height; y += 8)
            for (int x = 0; x < width; x += 8)
            {
                const auto* px = static_cast<const std::uint8_t*>(bits) + (static_cast<std::size_t>(y) * width + x) * 4;
                ++total;
                lit += (px[0] > 24 || px[1] > 24 || px[2] > 24) ? 1 : 0;
            }
    SelectObject(memoryDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screen);
    return ok && total > 0 ? static_cast<double>(lit) / total : -1.0;
}

std::string litReport(HWND window)
{
    const auto pct = [](double v)
    { return v < 0 ? std::string("n/d") : std::to_string(static_cast<int>(v * 100)) + " %"; };
    return "pixeles encendidos: PrintWindow(RENDERFULLCONTENT) " + pct(litFraction(window, 0)) + ", PrintWindow(0) " +
           pct(litFraction(window, 1)) + ", BitBlt de la pantalla " + pct(litFraction(window, 2));
}

std::string idleAndForeground()
{
    return "inactividad " + std::to_string(static_cast<int>(test::userIdleSeconds())) + " s, primer plano pid " +
           std::to_string(test::foregroundPid());
}
} // namespace

TEST_CASE("ws123 ui demo: la UI real con el motor de produccion en otro proceso y el editor con dueno",
          "[.][ws123-ui-demo]")
{
    const auto gate = []
    {
        if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
            SKIP("ventana de prueba no abierta: " << blocker);
    };
    gate();
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la demostración
    juce::ScopedJuceInitialiser_GUI juceInit;
    testing::DataDirGuard
        dataDir; // el hijo hereda BACKLINEDSP_DATA_DIR: nada toca el engine.json ni el catálogo reales
    const auto outDir = getEnv("WS123_UI_DEMO_OUT");
    const auto t0 = Clock::now();
    const auto log = [&](const std::string& line)
    { std::cout << "[08] t+" << static_cast<int>(msSince(t0)) << " ms " << line << std::endl; };
    int foregroundChanges = 0;
    auto lastForeground = test::foregroundPid();
    const auto sampleForeground = [&](const std::string& where)
    {
        const auto now = test::foregroundPid();
        if (now != lastForeground)
        {
            ++foregroundChanges;
            log("CAMBIO de primer plano en '" + where + "': pid " + std::to_string(lastForeground) + " -> " +
                std::to_string(now));
            lastForeground = now;
        }
    };
    log("inicio: " + idleAndForeground());
    const auto foregroundStart = test::foregroundPid();

    // Catálogo temporal con los dos VST3 reales y una sesión con ellos
    const fs::path vst3Dir("C:/Program Files/Common Files/VST3");
    auto vst3 = plugins_detail::createJuceVst3Format();
    scan_detail::CatalogImpl catalog(dataDir.path / "plugins");
    REQUIRE(catalog.load());
    std::vector<PluginRef> refs;
    for (const auto& name : test::real_plugins::allowedVst3()) // WS-255: sólo gratuitos (antes Pro-Q 4)
    {
        if (!test::real_plugins::allowed(name))
            SKIP(test::real_plugins::rejection(name));
        const auto file = vst3Dir / (name + ".vst3");
        REQUIRE(fs::exists(file));
        auto descriptions = vst3->describeFile(file);
        REQUIRE_FALSE(descriptions.empty());
        refs.push_back(descriptions.front().ref);
        catalog.store(file, scan_detail::fileSignature(file), descriptions);
    }
    REQUIRE(catalog.save());
    SessionModel session;
    session.id = "ws123-ui-demo";
    session.name = "WS-123 UI demo";
    session.audio.sampleRate = 48000.0;
    session.audio.bufferSize = 64;
    session.audio.deviceType = std::string(audio_detail::kSimulatedBackend);
    session.audio.deviceName = std::string(audio_detail::kSimulatedDevice);
    ChannelModel channel;
    channel.id = ChannelId{1};
    channel.name = "Canal 1";
    channel.color = "#E0A030";
    channel.in = {1, 2};
    channel.out = {1, 2};
    for (std::uint32_t i = 0; i < refs.size(); ++i)
    {
        PluginModel p;
        p.id = PluginId{i + 1};
        p.ref = refs[i];
        p.label = refs[i].name;
        session.plugins.push_back(p);
        channel.chain.push_back(p.id);
    }
    session.channels = {channel};
    session.nextId = {2, static_cast<std::uint32_t>(refs.size() + 1), 1, 1};
    const auto sessionFile = dataDir.path / "ws123-ui-demo.wstage";
    REQUIRE(saveSessionFile(sessionFile, session, false).ok);

    const auto exe = engineExe();
    REQUIRE(fs::exists(exe));
    const auto port = static_cast<std::uint16_t>(29900 + GetCurrentProcessId() % 90);
    // WS-198 (b): sin `--ui-relaunch=off`, el `--engine` relanzaría la app con ventana si esta prueba muriera.
    const std::wstring arguments = L"--engine --ui-relaunch=off --audio=simulated --port=" + std::to_wstring(port) +
                                   L" --session \"" + sessionFile.wstring() + L"\"";

    // Ventanas de prueba en la pantalla virtual (fuera del escritorio real)
    const auto origin = EditorRig::offscreenOrigin();
    const juce::Rectangle<int> appLogical(origin.x, origin.y, 1280, 800);
    const juce::Rectangle<int> otherLogical(origin.x + 260, origin.y + 60, 1100, 700);
    const auto appRect = physicalOf(appLogical);
    const auto otherRect = physicalOf(otherLogical);
    REQUIRE(outsideRealDesktop(appRect));
    REQUIRE(outsideRealDesktop(otherRect));
    gate();
    WindowsThread windows(appRect, otherRect);
    log("app de prueba " + std::to_string(valueOf(windows.app())) + " (pid " + std::to_string(GetCurrentProcessId()) +
        ") y otra ventana propia " + std::to_string(valueOf(windows.other())) + ", fuera del escritorio real");

    ChildEngine engine(exe, arguments);
    REQUIRE(engine.started);
    log("motor de produccion arrancado en otro proceso: pid " + std::to_string(engine.info.dwProcessId));
    wsNoForegroundSteal.watch().addOwnPid(engine.info.dwProcessId); // WS-131: el motor también es nuestro
    std::optional<EngineDiscoveryInfo> discovery;
    for (int i = 0; i < 300 && !discovery; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (auto found = readDiscoveryFile(); found && found->port == port)
            discovery = found;
    }
    REQUIRE(discovery.has_value());

    ProtocolRackSource source;
    std::vector<CommandOutcome> outcomes;
    source.setOutcomeListener([&](const CommandOutcome& o) { outcomes.push_back(o); });
    source.connect("127.0.0.1", port, discovery->token);
    double clock = 0.0;
    EditorOwnership ownership(source, OwnedWindows::createNative(OwnedWindows::Scope::OtherProcess));
    ownership.setAppWindowProvider([&] { return static_cast<void*>(windows.app()); });
    juce::Component root;
    PluginScreen screen(source);
    FloatingEditors floats(source);
    floats.setOwnership(&ownership);
    UiPrefs prefs;
    floats.setUiPrefs(&prefs);
    floats.setAreasOverride({FloatRect{appLogical.getX() + 1000, appLogical.getY() + 40, 1400, 900}});
    floats.setDisplayOverride(0);
    floats.setForegroundRequests(false);
    root.addAndMakeVisible(screen);
    root.setBounds(appLogical);
    screen.setBounds(0, 0, 1280, 800);
    screen.setForegroundRequests(false);
    screen.setDisplayOverride(0);
    screen.setAutoOpenAllowed(false);
    screen.setEditorOwnership(&ownership);
    screen.setFloatingEditors(&floats);
    source.setListener(
        [&](const RackChange&)
        {
            screen.refresh();
            floats.refresh();
        });
    const auto pump = [&](int ms)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
            clock += 0.01;
            source.update(clock);
            ownership.poll();
        }
    };
    const auto waitFor = [&](const std::function<bool()>& done, int timeoutMs = 20000)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(timeoutMs);
        while (Clock::now() < end)
        {
            pump(20);
            if (done())
                return true;
        }
        return false;
    };
    REQUIRE(waitFor(
        [&]
        {
            return source.hasState() && source.state().connection == ConnectionStatus::Connected &&
                   source.pluginDetail(PluginId{1}).hasEditor && source.pluginDetail(PluginId{2}).hasEditor;
        }));
    log("UI conectada como DesktopUi local (supportsEditorOwner=" +
        std::string(source.supportsEditorOwner() ? "si" : "no") + "); pl1 " + refs[0].name + " y pl2 " + refs[1].name +
        " listos");

    int shot = 0;
    const auto capture = [&](const std::vector<HWND>& list, const std::string& slug, const std::string& notes)
    {
        ++shot;
        pump(400);
        sampleForeground(slug);
        if (outDir.empty())
            return;
        const auto name = "ui-08-" + std::to_string(shot) + "-" + slug + ".png";
        const bool ok = captureComposite(list, fs::path(outDir) / name, notes);
        log("captura " + (ok ? name : name + " FALLIDA") + ": " + notes);
    };
    const auto runOnWindows = [&](std::function<void()> task)
    {
        windows.post(std::move(task));
        REQUIRE(waitFor([&] { return windows.done(); }));
    };
    const auto countOutcomes = [&](const std::string& type)
    {
        int n = 0;
        for (const auto& o : outcomes)
            n += o.type == type ? 1 : 0;
        return n;
    };

    // 1) Editor de TDR Nova en el hueco, owned por la app
    REQUIRE(placementHazard(screen.editorPlacement()).empty());
    gate();
    screen.showPlugin(PluginId{1}, false);
    screen.setAutoOpenAllowed(true);
    REQUIRE(waitFor(
        [&]
        {
            return source.pluginDetail(PluginId{1}).editor == EditorStatus::Visible &&
                   source.pluginDetail(PluginId{1}).placement.owner != 0;
        }));
    pump(800);
    const auto detail = source.pluginDetail(PluginId{1});
    HWND nova = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(
        ws131::currentEditorWindow("nova", "demo", detail.placement.window, detail.editorWindow)));
    REQUIRE(IsWindow(nova) != 0);
    RECT novaRect{};
    GetWindowRect(nova, &novaRect);
    if (!outsideRealDesktop(novaRect))
        FAIL("la ventana del editor cayo dentro del escritorio real: se aborta");
    DWORD novaPid = 0;
    GetWindowThreadProcessId(nova, &novaPid);
    CHECK(novaPid == engine.info.dwProcessId);
    CHECK(detail.placement.owner == valueOf(windows.app()));
    CHECK(GetWindow(nova, GW_OWNER) == windows.app());
    CHECK_FALSE(inAltTab(nova));
    CHECK(screen.editorOwned());
    CHECK_FALSE(screen.watching());
    log("editor Nova " + std::to_string(valueOf(nova)) + " del proceso " + std::to_string(novaPid) +
        " (motor); owner publicado " + std::to_string(detail.placement.owner) + " = app " +
        std::to_string(valueOf(windows.app())) + "; GW_OWNER del SO " +
        std::to_string(valueOf(GetWindow(nova, GW_OWNER))) + "; en Alt+Tab: editor " + (inAltTab(nova) ? "si" : "no") +
        ", app " + (inAltTab(windows.app()) ? "si" : "no") + "; sondeo: " + (screen.watching() ? "si" : "no"));
    log("muestreo del editor Nova recien abierto (referencia): " + litReport(nova));
    capture({windows.app(), windows.other(), nova}, "hueco-con-dueno",
            "1 · TDR Nova en el hueco, ventana owned de la app (motor en otro proceso)");

    // 2) Otra aplicación propia delante, y 3) vuelta a la app
    runOnWindows([&] { moveJustAbove(windows.other(), {windows.app(), nova}); });
    capture({windows.app(), windows.other(), nova}, "otra-app-delante", "2 · Otra aplicación delante de la app");
    runOnWindows([&] { moveJustAbove(windows.app(), {windows.other()}); });
    pump(300);
    CHECK(isAbove(nova, windows.app()));
    capture({windows.app(), windows.other(), nova}, "vuelta-a-la-app",
            "3 · De vuelta a la app: el editor vuelve con ella (sin placeBelow ni sondeo)");

    // 4) Minimizar y restaurar la app de prueba
    const int hides = countOutcomes("editor.hide");
    const int shows = countOutcomes("editor.show");
    screen.windowMinimised(true);
    runOnWindows([&] { ShowWindow(windows.app(), SW_SHOWMINNOACTIVE); });
    pump(300);
    CHECK(IsWindowVisible(nova) == 0);
    capture({windows.app(), windows.other(), nova}, "app-minimizada",
            "4 · App minimizada: el editor se oculta con ella (0 editor.hide)");
    runOnWindows([&] { ShowWindow(windows.app(), SW_SHOWNOACTIVATE); });
    screen.windowMinimised(false);
    pump(300);
    log("muestreo a los 300 ms de restaurar: " + litReport(nova));
    pump(700);
    log("muestreo a los 1000 ms de restaurar: " + litReport(nova));
    CHECK(IsWindowVisible(nova) != 0);
    CHECK(countOutcomes("editor.hide") == hides);
    CHECK(countOutcomes("editor.show") == shows);
    log("minimizar/restaurar: editor.hide " + std::to_string(countOutcomes("editor.hide") - hides) + ", editor.show " +
        std::to_string(countOutcomes("editor.show") - shows));
    capture({windows.app(), windows.other(), nova}, "app-restaurada", "5 · App restaurada: el editor vuelve con ella");

    // 5) Supermassive como ventana flotante, también owned (WS-255: antes Pro-Q 4)
    gate();
    REQUIRE(floats.open(PluginId{2}, false) == FloatingEditors::OpenResult::Opened);
    REQUIRE(waitFor([&] { return source.pluginDetail(PluginId{2}).editor == EditorStatus::Visible; }));
    pump(800);
    (void)waitFor([&] { return source.pluginDetail(PluginId{2}).placement.owner != 0; }, 5000);
    const auto proqDetail = source.pluginDetail(PluginId{2});
    HWND proq = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(
        ws131::currentEditorWindow("proq", "demo", proqDetail.placement.window, proqDetail.editorWindow)));
    REQUIRE(IsWindow(proq) != 0);
    RECT proqRect{};
    GetWindowRect(proq, &proqRect);
    if (!outsideRealDesktop(proqRect))
        FAIL("la flotante cayo dentro del escritorio real: se aborta");
    CHECK(GetWindow(proq, GW_OWNER) == windows.app());
    CHECK_FALSE(inAltTab(proq));
    CHECK(proqDetail.placement.owner == valueOf(windows.app()));
    log("flotante Supermassive " + std::to_string(valueOf(proq)) + ": owner " +
        std::to_string(proqDetail.placement.owner) + ", en Alt+Tab: " + (inAltTab(proq) ? "si" : "no"));
    capture({windows.app(), windows.other(), nova, proq}, "flotante-con-dueno",
            "6 · Supermassive flotante con marco y dueño: fuera de Alt+Tab");

    // Limpieza: cerrar lo abierto antes de matar el motor
    floats.closeAll();
    source.closeEditor(PluginId{1});
    REQUIRE(waitFor(
        [&]
        {
            return source.pluginDetail(PluginId{1}).editor == EditorStatus::Closed &&
                   source.pluginDetail(PluginId{2}).editor == EditorStatus::Closed;
        }));
    sampleForeground("final");
    log("final: " + idleAndForeground() + "; primer plano inicial pid " + std::to_string(foregroundStart) +
        ", final pid " + std::to_string(test::foregroundPid()) +
        "; cambios de primer plano contados: " + std::to_string(foregroundChanges));
    source.setListener({});
    source.disconnect();
}

#endif // _WIN32
