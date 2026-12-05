// WS-249 (a), condicion 4 de la QA: con plugins reales (TDR Nova y Valhalla Supermassive, VST3) abrir la caratula NO
// ensucia una sesion limpia, y un cambio real si la ensucia. Sólo con WS_PLUGIN_TESTS=1 (si no, SKIP).
// WS-255: sólo plugins gratuitos (core/tests/support/RealPluginAllowList.h). Supermassive sustituye a FabFilter Pro-Q 4
// (en trial) como segundo plugin: hace falta un segundo VST3 real, estéreo y con carátula; ninguna propiedad propia de
// Pro-Q 4 interviene aquí.
//
// Motor real (EngineImpl) en este hilo con audio simulado; el catalogo se siembra SOLO con los dos VST3 concretos
// (`describeFile`, sin `scanner.start`); los editores se abren en la pantalla virtual del host de editores, fuera del
// escritorio real (flotantes, sin dueño); guarda de primer plano e inactividad antes de cada apertura; nunca entrada
// simulada. La carpeta de datos y las sesiones viven DENTRO de build/tmp-ws-249a. Nombres de TEST_CASE en ASCII.

#include <catch2/catch_test_macros.hpp>

#if defined(_WIN32)

#include "../support/RealPluginAllowList.h" // WS-255
#include "Ws123Support.h"

#include "plugins/JucePluginFormats.h"

#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ws123;
using backlinedsp::audio_detail::ScopedJuceRuntime;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
void requireWindowsAllowed()
{
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
}

void requirePluginTests()
{
    if (getEnv("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
}

fs::path vst3Dir()
{
    return fs::path(envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3"));
}

/// Carpeta propia del test dentro de build/tmp-ws-249a, con `data/` como carpeta de datos del motor.
struct Scratch
{
    Scratch()
    {
        path = fs::path(BACKLINEDSP_TEST_SCRATCH_249A) /
               ("real" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path / "data");
        previous = getEnv("BACKLINEDSP_DATA_DIR");
        setEnv("BACKLINEDSP_DATA_DIR", (path / "data").string());
    }
    ~Scratch()
    {
        if (previous.empty())
            unsetEnv("BACKLINEDSP_DATA_DIR");
        else
            setEnv("BACKLINEDSP_DATA_DIR", previous);
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    fs::path data() const
    {
        return path / "data";
    }
    std::string previous;
    fs::path path;
};

/// Siembra el catalogo de `dataDir` con la descripcion real de los VST3 pedidos (como el escaner) y devuelve sus refs.
std::vector<PluginRef> seedRealCatalog(const fs::path& dataDir, const std::vector<std::string>& names)
{
    auto vst3 = plugins_detail::createJuceVst3Format();
    scan_detail::CatalogImpl catalog(dataDir / "plugins");
    REQUIRE(catalog.load());
    std::vector<PluginRef> refs;
    for (const auto& name : names)
    {
        if (!test::real_plugins::allowed(name)) // WS-255: sólo plugins gratuitos
            SKIP(test::real_plugins::rejection(name));
        const auto file = vst3Dir() / (name + ".vst3");
        REQUIRE(fs::exists(file));
        auto descriptions = vst3->describeFile(file);
        REQUIRE_FALSE(descriptions.empty());
        refs.push_back(descriptions.front().ref);
        catalog.store(file, scan_detail::fileSignature(file), descriptions);
    }
    REQUIRE(catalog.save());
    return refs;
}

EditorOpen floatingOpen(PluginId id, juce::Point<int> at)
{
    EditorOpen open;
    open.nodeId = id;
    open.placement.x = at.x;
    open.placement.y = at.y;
    open.placement.display = 0;
    open.placement.fullscreen = false;
    open.placement.frame = EditorFrame::Native;
    open.placement.fit = EditorFit::None;
    return open;
}

HWND windowOf(const Result& result)
{
    return result.data.empty() ? nullptr : handleOf(json::parse(result.data).value("window", std::uint64_t{0}));
}

bool dirtyNow(EngineRig& rig)
{
    return rig.state().at("session").at("dirty").get<bool>();
}

std::string shortText(const json& value)
{
    auto text = value.dump();
    if (text.size() > 90)
        text = text.substr(0, 90) + "... (" + std::to_string(text.size()) + " bytes)";
    return text;
}

/// Diferencias entre dos documentos de sesion (ruta JSON, antes, despues), para decir QUE cambio en el estado del
/// plugin.
void diffJson(const json& a, const json& b, const std::string& path, std::vector<std::string>& out)
{
    if (a.is_object() && b.is_object())
    {
        for (const auto& item : a.items())
            if (!b.contains(item.key()))
                out.push_back(path + "/" + item.key() + ": solo antes");
            else
                diffJson(item.value(), b.at(item.key()), path + "/" + item.key(), out);
        for (const auto& item : b.items())
            if (!a.contains(item.key()))
                out.push_back(path + "/" + item.key() + ": solo despues");
    }
    else if (a.is_array() && b.is_array() && a.size() == b.size())
    {
        for (std::size_t i = 0; i < a.size(); ++i)
            diffJson(a[i], b[i], path + "/" + std::to_string(i), out);
    }
    else if (a != b)
        out.push_back(path + ": " + shortText(a) + " -> " + shortText(b));
}

/// Pasadas de la comprobacion de `dirty` con caratula abierta (el observador corre en main, que es este hilo).
struct PassLog
{
    std::vector<LiveDirtyPass> passes;

    std::function<void(EngineOptions&)> observe()
    {
        return [this](EngineOptions& options)
        { options.liveDirtyObserver = [this](const LiveDirtyPass& pass) { passes.push_back(pass); }; };
    }

    /// Resumen de las pasadas de `id`: cuantas, cuantas esperando a que se estabilizara y con el estado moviendose
    /// (cambios al abrir la caratula, absorbidos), si llego a fijar la referencia, mediana y maximo de lo que tardaron.
    std::string summary(PluginId id) const
    {
        std::vector<double> ms;
        int settling = 0;
        int movedWhileSettling = 0;
        int failed = 0;
        bool armed = false;
        std::size_t bytes = 0;
        std::int64_t next = 0;
        for (const auto& pass : passes)
            if (pass.plugin == id)
            {
                ms.push_back(pass.ms);
                settling += pass.armed ? 0 : 1;
                movedWhileSettling += !pass.armed && pass.changed ? 1 : 0;
                failed += pass.failed ? 1 : 0;
                armed = armed || pass.armedNow;
                bytes = std::max(bytes, pass.bytes);
                next = pass.nextInMs;
            }
        std::sort(ms.begin(), ms.end());
        std::ostringstream text;
        text << ms.size() << " pasadas (" << settling << " esperando a que se estabilice, " << movedWhileSettling
             << " con el estado moviendose, " << failed << " sin estado); referencia fijada: " << (armed ? "si" : "no")
             << "; estado " << bytes << " bytes; getState + comparacion: mediana "
             << (ms.empty() ? 0.0 : ms[ms.size() / 2]) << " ms, maximo " << (ms.empty() ? 0.0 : ms.back())
             << " ms; siguiente pasada a los " << next << " ms";
        return text.str();
    }

    bool armed(PluginId id) const
    {
        return std::any_of(passes.begin(), passes.end(),
                           [id](const LiveDirtyPass& pass) { return pass.plugin == id && pass.armedNow; });
    }
};

/// Sesion de partida: los dos plugins en cadena, guardada por el propio motor (lleva el estado de cada plugin).
fs::path saveCleanSession(ScopedJuceRuntime& juce, const Scratch& scratch, const std::vector<PluginRef>& refs)
{
    const auto raw = writeSession(scratch.data(), refs, "ws249a-real");
    const auto saved = scratch.path / "ws249a real.backline";
    EngineRig rig(juce, raw, {}, virtualDisplays);
    rig.pumpFor(1500);
    REQUIRE(rig.state()["plugins"]["pl1"]["instance"] == "ready");
    REQUIRE(rig.state()["plugins"]["pl2"]["instance"] == "ready");
    SessionSave save;
    save.path = saved.generic_string();
    REQUIRE(rig.call(save).ok);
    return saved;
}
} // namespace

TEST_CASE("ws249a real: opening an editor does not dirty a clean session", "[ws249a][real][window]")
{
    requirePluginTests();
    // WS_249A_REAL_NO_WINDOWS=1: sin abrir ninguna carátula (ni guardas de ventana): sólo carga los plugins reales,
    // guarda, reabre, comprueba que la sesión está limpia y que un parámetro la ensucia. Sirve para validar el resto
    // del test cuando el primer plano no está libre; la comprobación de la carátula abierta sólo la hace la variante
    // con ventanas.
    const bool withWindows = getEnv("WS_249A_REAL_NO_WINDOWS") != "1";
    if (withWindows)
        requireWindowsAllowed();
    WS_NO_FOREGROUND_STEAL(); // WS-125
    ScopedJuceRuntime juce;
    Scratch scratch;
    const auto log = [](const std::string& line) { std::cout << "[ws249a real] " << line << std::endl; };
    const auto refs = seedRealCatalog(scratch.data(), test::real_plugins::allowedVst3());
    const auto saved = saveCleanSession(juce, scratch, refs);
    const auto before = json::parse(
        [&]
        {
            std::ifstream in(saved, std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            return text.str();
        }());
    log("sesion guardada y limpia: " + saved.string() + " (" + std::to_string(fs::file_size(saved)) +
        " bytes); plugins " + refs[0].name + " v" + refs[0].version + " y " + refs[1].name + " v" + refs[1].version);

    PassLog passLog; // WS-249 (a): cada pasada de la comprobación (lo que tardó, si el estado se movía al abrir)
    EngineRig rig(juce, saved, {}, virtualDisplays, 5, passLog.observe());
    rig.pumpFor(1500);
    REQUIRE(rig.state()["plugins"]["pl1"]["instance"] == "ready");
    REQUIRE(rig.state()["plugins"]["pl2"]["instance"] == "ready");
    CHECK_FALSE(dirtyNow(rig));
    const auto display = virtualDisplays()[0]; // sólo cuenta si se abren carátulas
    const juce::Point<int> floating{display.userX + 40, display.userY + 60};

    for (int index = 1; withWindows && index <= 2; ++index)
    {
        const PluginId id{static_cast<std::uint32_t>(index)};
        const auto name = refs[static_cast<std::size_t>(index - 1)].name;
        INFO(name);
        requireWindowsAllowed();
        const auto opened = rig.call(floatingOpen(id, floating));
        REQUIRE(opened.ok);
        const auto editor = windowOf(opened);
        REQUIRE(editor != nullptr);
        RECT rect{};
        GetWindowRect(editor, &rect);
        REQUIRE(outsideRealDesktop(rect)); // en la pantalla virtual, nunca en el escritorio real
        log(name + ": caratula abierta (editors." + toString(id) + " = " + rig.editor(toString(id)).dump() + ")");

        // Varias pasadas de la comprobacion (la primera 1 s tras verla abierta, despues cada ~1 s): 9 s con la caratula
        // abierta, mirando `dirty` cada ~0,5 s.
        bool everDirty = false;
        int polls = 0;
        const auto start = Clock::now();
        while (Clock::now() - start < std::chrono::seconds(9))
        {
            rig.pumpFor(500);
            ++polls;
            if (dirtyNow(rig))
            {
                everDirty = true;
                break;
            }
        }
        const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
        log(name + ": " + std::to_string(polls) + " lecturas de dirty en " + std::to_string(seconds) +
            " s con la caratula " + "abierta -> " + (everDirty ? "SE ENSUCIO" : "sigue limpia"));
        log(name + ": comprobacion: " + passLog.summary(id));
        CHECK(passLog.armed(id)); // la referencia llego a fijarse: la comprobacion estaba activa
        if (everDirty)
        {
            // No se tapa: se guarda una copia y se dice QUE cambio en el estado del plugin.
            SessionSave save;
            save.path = (scratch.path / "ensuciada.backline").generic_string();
            rig.call(save);
            std::ifstream in(scratch.path / "ensuciada.backline", std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            std::vector<std::string> differences;
            diffJson(before, json::parse(text.str()), "", differences);
            for (const auto& line : differences)
                log(name + " diferencia: " + line);
        }
        CHECK_FALSE(everDirty);
        CHECK(rig.call(EditorClose{id}).ok);
        rig.pumpFor(300);
        if (everDirty)
            break;
    }

    // Y un cambio de verdad si ensucia: un parametro del primer plugin por la via del protocolo.
    if (!dirtyNow(rig))
    {
        const auto doc = rig.state();
        const auto& order = doc.at("plugins").at("pl1").at("paramOrder");
        REQUIRE_FALSE(order.empty());
        bool changed = false;
        for (const auto& entry : order)
        {
            const auto paramId = parseParamId(entry.get<std::string>());
            REQUIRE(paramId.has_value());
            const auto current =
                doc.at("plugins").at("pl1").at("params").at(entry.get<std::string>()).at("value").get<float>();
            if (!rig.call(ParamSet{PluginId{1}, *paramId, current < 0.5f ? 0.75f : 0.25f}).ok)
                continue;
            rig.pumpFor(600);
            if (dirtyNow(rig))
            {
                changed = true;
                log("un cambio de parametro (" + entry.get<std::string>() + ") pone dirty en true");
                break;
            }
        }
        CHECK(changed);
    }
}

// WS-249 (a): coste de la comprobación con plugins reales SIN abrir ninguna ventana: la opción `liveDirtyOpenEditors`
// dice que las dos carátulas están «abiertas» y el motor pide getState() a los VST3 reales como haría con ellas
// abiertas. Mide lo que ocupa main cada pasada (getState + comparación) y comprueba que la sesión sigue limpia.
TEST_CASE("ws249a real: live check cost with real plugins and no windows", "[ws249a][real]")
{
    requirePluginTests();
    WS_NO_FOREGROUND_STEAL(); // WS-125: no se abre nada, pero cargar un VST3 no debe tocar el primer plano
    ScopedJuceRuntime juce;
    Scratch scratch;
    const auto log = [](const std::string& line) { std::cout << "[ws249a real cost] " << line << std::endl; };
    const auto refs = seedRealCatalog(scratch.data(), test::real_plugins::allowedVst3());
    const auto saved = saveCleanSession(juce, scratch, refs);
    PassLog passLog;
    const auto configure = [&passLog](EngineOptions& options)
    {
        passLog.observe()(options);
        options.liveDirtyOpenEditors = [] { return std::vector<PluginId>{PluginId{1}, PluginId{2}}; };
    };
    EngineRig rig(juce, saved, {}, virtualDisplays, 5, configure);
    rig.pumpFor(1500);
    REQUIRE(rig.state()["plugins"]["pl1"]["instance"] == "ready");
    REQUIRE(rig.state()["plugins"]["pl2"]["instance"] == "ready");
    CHECK_FALSE(dirtyNow(rig));
    rig.pumpFor(12000); // ~10 pasadas por plugin
    for (int index = 1; index <= 2; ++index)
    {
        const PluginId id{static_cast<std::uint32_t>(index)};
        log(refs[static_cast<std::size_t>(index - 1)].name + ": " + passLog.summary(id));
        CHECK(passLog.armed(id));
    }
    CHECK_FALSE(dirtyNow(rig)); // sin tocar nada, limpia
}

#else
TEST_CASE("ws249a real: opening an editor does not dirty a clean session", "[ws249a][real][window]")
{
    SKIP("sólo Windows");
}

TEST_CASE("ws249a real: live check cost with real plugins and no windows", "[ws249a][real]")
{
    SKIP("sólo Windows");
}
#endif
