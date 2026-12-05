// WS-074: parametros clave de un plugin. Heuristica por familias (nombres en espanol e ingles), exclusiones, minimo y
// maximo, determinismo, perfil persistente por formato + uid (releido, parametro desaparecido, archivo danado, version
// desconocida), pin/unpin con tope de 8, restablecer y proyeccion a PluginScreenState/SlotView. Sin JUCE. Nombres de
// TEST_CASE solo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct TempDir
{
    TempDir()
    {
        static int counter = 0;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("ws074-" + std::to_string(stamp) + "-" + std::to_string(counter++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path path;
};

ParamView P(std::uint32_t id, const std::string& name)
{
    ParamView p;
    p.id = ParamId{id};
    p.name = name;
    return p;
}

ParamView hidden(ParamView p)
{
    p.hidden = true;
    return p;
}
ParamView readOnly(ParamView p)
{
    p.readOnly = true;
    p.automatable = false;
    return p;
}
ParamView hostBypass(ParamView p)
{
    p.bypass = true;
    return p;
}
ParamView toggle(ParamView p)
{
    p.steps = 2;
    return p;
}

std::vector<std::uint32_t> raw(const std::vector<ParamId>& ids)
{
    std::vector<std::uint32_t> out;
    for (const auto id : ids)
        out.push_back(id.value);
    return out;
}

using Ids = std::vector<std::uint32_t>;

std::vector<ParamView> plain(int n)
{
    std::vector<ParamView> out;
    for (int i = 1; i <= n; ++i)
        out.push_back(P(static_cast<std::uint32_t>(i), "Param " + std::to_string(i)));
    return out;
}

const PluginKey kKey{PluginFormatId::Vst3, "uid-a"};
} // namespace

TEST_CASE("KeyParams: compresor en ingles toma umbral, ratio, ataque, liberacion, make-up y mezcla en ese orden",
          "[ui][keyparams]")
{
    const std::vector<ParamView> params = {
        P(1, "Mix"),      P(2, "Release"),   P(3, "Makeup Gain"),        P(4, "Attack"),
        P(5, "Ratio"),    P(6, "Threshold"), hostBypass(P(7, "Bypass")), P(8, "Knee"),
        P(9, "Lookahead")};
    CHECK(raw(chooseKeyParams(params)) == Ids{6, 5, 4, 2, 3, 1});
    CHECK(raw(chooseKeyParams(params, 4)) == Ids{6, 5, 4, 2});
}

TEST_CASE("KeyParams: compresor en espanol con tildes y mayusculas", "[ui][keyparams]")
{
    const std::vector<ParamView> params = {
        P(1, "UMBRAL"), P(2, "Relaci\xC3\xB3n"), P(3, "Ataque"), P(4, "Liberaci\xC3\xB3n"), P(5, "Ganancia de salida"),
        P(6, "Mezcla")};
    CHECK(raw(chooseKeyParams(params)) == Ids{1, 2, 3, 4, 5, 6});
}

TEST_CASE("KeyParams: ecualizador toma corte de graves, ganancia, frecuencia y Q, sin el grupo de banda",
          "[ui][keyparams]")
{
    const std::vector<ParamView> params = {P(1, "Banda 1|Frecuencia"), P(2, "Banda 1|Ganancia"), P(3, "Banda 1|Q"),
                                           P(4, "Banda 2|Frecuencia"), P(5, "Banda 2|Ganancia"), P(6, "Low Cut")};
    // Low Cut, primera ganancia, primera frecuencia, primera Q
    CHECK(raw(chooseKeyParams(params)) == Ids{6, 2, 1, 3});
    const std::vector<ParamView> english = {P(10, "HPF"), P(11, "Band 1 Freq"), P(12, "Band 1 Gain"),
                                            P(13, "Band 1 Q")};
    CHECK(raw(chooseKeyParams(english)) == Ids{10, 12, 11, 13});
}

TEST_CASE("KeyParams: reverb y delay toman tamano, decaimiento, tiempo, realimentacion, predelay y mezcla",
          "[ui][keyparams]")
{
    const std::vector<ParamView> reverb = {P(1, "Damping"),   P(2, "Width"), P(3, "Mix"),
                                           P(4, "Pre-Delay"), P(5, "Decay"), P(6, "Room Size")};
    CHECK(raw(chooseKeyParams(reverb)) == Ids{6, 5, 4, 3});

    const std::vector<ParamView> reverbEs = {P(1, "Mezcla"), P(2, "Pre-retardo"), P(3, "Decaimiento"),
                                             P(4, "Tama\xC3\xB1o de sala")};
    CHECK(raw(chooseKeyParams(reverbEs)) == Ids{4, 3, 2, 1});

    const std::vector<ParamView> delay = {P(1, "Tone"), P(2, "Feedback"), P(3, "Mix"), P(4, "Time"), P(5, "Width")};
    CHECK(raw(chooseKeyParams(delay)) ==
          Ids{4, 2, 3, 1}); // tiempo, realimentacion, mezcla y relleno con el primero libre
}

TEST_CASE("KeyParams: plugin generico toma entrada, salida, drive y mezcla", "[ui][keyparams]")
{
    const std::vector<ParamView> params = {P(1, "Tone"), P(2, "Dry/Wet"), P(3, "Drive"), P(4, "Output"), P(5, "Input")};
    CHECK(raw(chooseKeyParams(params)) == Ids{5, 4, 3, 2});
    const std::vector<ParamView> camel = {P(1, "Tone"), P(2, "OutputGain"), P(3, "InputGain")};
    CHECK(raw(chooseKeyParams(camel)) == Ids{3, 2, 1});
}

TEST_CASE("KeyParams: excluye ocultos, de solo lectura y el bypass del host", "[ui][keyparams]")
{
    const std::vector<ParamView> params = {hostBypass(P(1, "Power")),        P(2, "Bypass"), hidden(P(3, "Drive")),
                                           readOnly(P(4, "Gain Reduction")), P(5, "Tone"),   P(6, "Color")};
    CHECK(raw(chooseKeyParams(params)) == Ids{5, 6});
}

TEST_CASE("KeyParams: relleno con automatizables no booleanos y minimo de dos si existen", "[ui][keyparams]")
{
    // Sin nombres reconocibles: los cuatro primeros no booleanos, saltando el interruptor.
    std::vector<ParamView> params = {toggle(P(1, "Activo")), P(2, "A"), P(3, "B"), P(4, "C"), P(5, "D"), P(6, "E")};
    CHECK(raw(chooseKeyParams(params)) == Ids{2, 3, 4, 5});

    // Solo hay interruptores: el minimo de dos los admite igualmente.
    const std::vector<ParamView> toggles = {toggle(P(1, "Uno")), toggle(P(2, "Dos")), toggle(P(3, "Tres"))};
    CHECK(raw(chooseKeyParams(toggles)) == Ids{1, 2});

    CHECK(raw(chooseKeyParams({P(1, "Solo")})) == Ids{1});
    CHECK(chooseKeyParams({}).empty());
}

TEST_CASE("KeyParams: nunca mas del maximo pedido ni de ocho", "[ui][keyparams]")
{
    std::vector<ParamView> params = {P(1, "Threshold"), P(2, "Ratio"), P(3, "Attack"), P(4, "Release"), P(5, "Gain"),
                                     P(6, "Mix"),       P(7, "Input"), P(8, "Output"), P(9, "Drive")};
    CHECK(chooseKeyParams(params).size() == 8);
    CHECK(chooseKeyParams(params, 3).size() == 3);
    CHECK(chooseKeyParams(params, 100).size() == 8);
    CHECK(chooseKeyParams(params, 0).empty());
    CHECK(chooseKeyParams(plain(30)).size() == 4);
}

TEST_CASE("KeyParams: determinista y con expectativas explicitas en el plugin simulado", "[ui][keyparams]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    const auto params = engine->pluginDetail(PluginId{3}).params;
    const auto a = chooseKeyParams(params);
    CHECK(a == chooseKeyParams(params));
    // Entrada 1000, Salida 1001, Frecuencia 1002, Ganancia 1003, Q 1004, Ataque 1005; Modo, Activo, Interno oculto y
    // Reduccion de solo lectura quedan fuera. Familia EQ (3 palabras) por delante de dinamica (2).
    CHECK(raw(a) == Ids{1003, 1002, 1004, 1000, 1001});
}

TEST_CASE("KeyParams: perfil guardado en disco y releido en otra instancia", "[ui][keyparams][profile]")
{
    TempDir dir;
    const auto params = plain(12);
    {
        LibraryPrefs prefs(dir.path);
        CHECK_FALSE(KeyParamsProfile::isCustom(prefs, kKey));
        const auto r = KeyParamsProfile::toggle(prefs, kKey, params, ParamId{9});
        CHECK(r.changed);
        CHECK(r.pinned);
        CHECK(KeyParamsProfile::isCustom(prefs, kKey));
    }
    CHECK(fs::exists(dir.path / LibraryPrefs::kFileName));
    CHECK_FALSE(fs::exists(dir.path / (std::string(LibraryPrefs::kFileName) + ".tmp"))); // escritura atomica
    LibraryPrefs again(dir.path);
    REQUIRE(again.load());
    CHECK(raw(KeyParamsProfile::resolve(again, kKey, params)) == Ids{1, 2, 3, 4, 9});
    // Otro tipo de plugin (mismo uid con otro formato, o otro uid) no lo comparte.
    CHECK(raw(KeyParamsProfile::resolve(again, PluginKey{PluginFormatId::Clap, "uid-a"}, params)) == Ids{1, 2, 3, 4});
    CHECK(raw(KeyParamsProfile::resolve(again, PluginKey{PluginFormatId::Vst3, "uid-b"}, params)) == Ids{1, 2, 3, 4});
    // Y los favoritos y recientes de siempre siguen intactos.
    again.toggleFavorite(kKey);
    LibraryPrefs third(dir.path);
    REQUIRE(third.load());
    CHECK(third.isFavorite(kKey));
    CHECK(third.keyParamsOf(kKey) != nullptr);
}

TEST_CASE("KeyParams: un parametro desaparecido se descarta y se rellena con la heuristica", "[ui][keyparams][profile]")
{
    LibraryPrefs prefs; // en memoria
    prefs.setKeyParams(kKey, {ParamId{1}, ParamId{2}, ParamId{3}});
    // El plugin se actualizo: el 2 ya no existe y el 3 ahora esta oculto.
    const std::vector<ParamView> params = {P(1, "A"), P(4, "C"), hidden(P(3, "B")), P(5, "D")};
    CHECK(raw(KeyParamsProfile::resolve(prefs, kKey, params)) == Ids{1, 4, 5});
    // Con todos presentes, tal cual (y en el orden en que se fijaron).
    prefs.setKeyParams(kKey, {ParamId{5}, ParamId{1}});
    CHECK(raw(KeyParamsProfile::resolve(prefs, kKey, params)) == Ids{5, 1});
}

TEST_CASE("KeyParams: archivo danado o de version desconocida cae en la heuristica", "[ui][keyparams][profile]")
{
    TempDir dir;
    const auto file = dir.path / LibraryPrefs::kFileName;
    const auto params = plain(6);
    {
        std::ofstream(file) << "{ esto no es json";
    }
    LibraryPrefs broken(dir.path);
    CHECK_FALSE(broken.load());
    CHECK(broken.keyParamsOf(kKey) == nullptr);
    CHECK(raw(KeyParamsProfile::resolve(broken, kKey, params)) == Ids{1, 2, 3, 4});

    {
        std::ofstream(file) << R"({"version":1,"keyParamsVersion":99,"keyParams":{"VST3:uid-a":[5,6]}})";
    }
    LibraryPrefs future(dir.path);
    CHECK(future.load());
    CHECK(future.keyParamsOf(kKey) == nullptr);

    {
        std::ofstream(file)
            << R"({"version":1,"keyParamsVersion":1,"keyParams":{"VST3:uid-a":[5,"x",6,5],"nope":[1],"XYZ:u":[1],"CLAP:ok":7}})";
    }
    LibraryPrefs partial(dir.path);
    CHECK(partial.load());
    REQUIRE(partial.keyParamsOf(kKey) != nullptr);
    CHECK(raw(*partial.keyParamsOf(kKey)) == Ids{5, 6}); // el texto y el duplicado se saltan
    CHECK(partial.keyParamsProfileCount() == 1);         // las entradas mal formadas no cuentan
}

TEST_CASE("KeyParams: pin y unpin con tope de ocho; sale el mas antiguo", "[ui][keyparams][profile]")
{
    LibraryPrefs prefs;
    const auto params = plain(12);
    for (std::uint32_t id = 5; id <= 8; ++id) // 1..4 vienen de la heuristica
    {
        const auto r = KeyParamsProfile::toggle(prefs, kKey, params, ParamId{id});
        CHECK(r.pinned);
        CHECK_FALSE(r.evicted.has_value());
    }
    CHECK(raw(KeyParamsProfile::resolve(prefs, kKey, params)) == Ids{1, 2, 3, 4, 5, 6, 7, 8});
    const auto ninth = KeyParamsProfile::toggle(prefs, kKey, params, ParamId{9});
    CHECK(ninth.pinned);
    REQUIRE(ninth.evicted.has_value());
    CHECK(ninth.evicted->value == 1);
    CHECK(raw(KeyParamsProfile::resolve(prefs, kKey, params)) == Ids{2, 3, 4, 5, 6, 7, 8, 9});

    const auto off = KeyParamsProfile::toggle(prefs, kKey, params, ParamId{4});
    CHECK(off.changed);
    CHECK_FALSE(off.pinned);
    CHECK(raw(KeyParamsProfile::resolve(prefs, kKey, params)) == Ids{2, 3, 5, 6, 7, 8, 9});

    // Un parametro que no existe, o uno oculto, no se puede fijar; sin uid no hay perfil.
    CHECK_FALSE(KeyParamsProfile::toggle(prefs, kKey, params, ParamId{99}).changed);
    CHECK_FALSE(KeyParamsProfile::toggle(prefs, PluginKey{PluginFormatId::Vst3, ""}, params, ParamId{1}).changed);
}

TEST_CASE("KeyParams: restablecer vuelve a la heuristica y es idempotente", "[ui][keyparams][profile]")
{
    LibraryPrefs prefs;
    const auto params = plain(10);
    CHECK_FALSE(KeyParamsProfile::reset(prefs, kKey)); // nada que restablecer
    KeyParamsProfile::toggle(prefs, kKey, params, ParamId{7});
    REQUIRE(KeyParamsProfile::isCustom(prefs, kKey));
    CHECK(KeyParamsProfile::reset(prefs, kKey));
    CHECK_FALSE(KeyParamsProfile::isCustom(prefs, kKey));
    CHECK(KeyParamsProfile::resolve(prefs, kKey, params) == chooseKeyParams(params));
    CHECK_FALSE(KeyParamsProfile::reset(prefs, kKey));
}

TEST_CASE("KeyParams: la proyeccion pone la seccion Clave primero sin duplicar parametros", "[ui][keyparams][state]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    auto state = buildPluginScreenState(engine->state(), PluginId{3}, engine->pluginDetail(PluginId{3}));
    REQUIRE(state.valid);
    CHECK(state.uid == "demo.Gate"); // uid del slot, que identifica el tipo de plugin
    const auto before = state.params.size();

    applyKeyParams(state, {ParamId{1003}, ParamId{1000}, ParamId{4242} /* no existe */, ParamId{1003} /* repetido */});
    CHECK(raw(state.keyParams) == Ids{1003, 1000});
    REQUIRE(state.params.size() == before);
    REQUIRE_FALSE(state.groups.empty());
    CHECK(state.groups.front().key);
    CHECK(state.groups.front().name == "Clave");
    CHECK(state.groups.front().count == 2);
    CHECK(state.params[0].param.id.value == 1003);
    CHECK(state.params[1].param.id.value == 1000);
    CHECK(state.params[0].key);
    int keyRows = 0;
    int total = 0;
    for (const auto& g : state.groups)
        total += g.count;
    for (const auto& r : state.params)
        keyRows += r.key ? 1 : 0;
    CHECK(total == static_cast<int>(before));
    CHECK(keyRows == 2);

    // Sin ids: el orden del plugin queda como estaba.
    auto plainState = buildPluginScreenState(engine->state(), PluginId{3}, engine->pluginDetail(PluginId{3}));
    auto copy = plainState;
    applyKeyParams(copy, {});
    CHECK(copy == plainState);
}

TEST_CASE("KeyParams: fillSlotKeyParams rellena los slots con el perfil o la heuristica", "[ui][keyparams][state]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    auto rack = engine->state();
    LibraryPrefs prefs;
    const auto paramsOf = [&](PluginId id) { return engine->pluginDetail(id).params; };
    fillSlotKeyParams(rack, prefs, paramsOf);
    const SlotView* slot3 = nullptr;
    for (const auto& ch : rack.channels)
        for (const auto& s : ch.slots)
            if (s.id == PluginId{3})
                slot3 = &s;
    REQUIRE(slot3 != nullptr);
    CHECK_FALSE(slot3->uid.empty());
    CHECK(raw(slot3->keyParams) == Ids{1003, 1002, 1004, 1000, 1001});

    // Con perfil del usuario manda el perfil.
    const auto key = keyOfSlot(*slot3);
    REQUIRE(key.has_value());
    prefs.setKeyParams(*key, {ParamId{1005}, ParamId{1000}});
    fillSlotKeyParams(rack, prefs, paramsOf);
    for (const auto& ch : rack.channels)
        for (const auto& s : ch.slots)
            if (s.id == PluginId{3})
                CHECK(raw(s.keyParams) == Ids{1005, 1000});
}
