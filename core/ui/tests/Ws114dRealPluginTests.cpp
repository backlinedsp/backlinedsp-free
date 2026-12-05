// WS-114 (d), etapa d2: asignaciones de mando del modo Mapping contra el motor REAL en proceso (audio simulado) con un
// plugin cargado de verdad. Un CC de prueba (entra por la cola del motor, `EngineOptions::midiInbox`; nunca un
// dispositivo MIDI real ni entrada simulada del sistema) mueve un parámetro con su rango y su inversión, activa un
// bypass y silencia un canal, y el último mensaje y el último valor aparecen en la tabla. La asignación se crea con el
// flujo «Añadir asignación» de la vista (a mano y aprendiendo) y se cambia con el editor del rango.
//
// Dos casos con el mismo guion:
//   - con el plugin de prueba (ProbeEditor, parámetro «Gain»): siempre;
//   - con TDR Nova real (CC -> ganancia de una banda): sólo con WS_PLUGIN_TESTS=1. No se abre ninguna ventana (no hay
//     editor): la instancia vive en el motor y la tabla se captura fuera del escritorio; aun así el caso lleva la
//     vigilancia de primer plano (WS_NO_FOREGROUND_STEAL).
// Con WS_114D_OUT=<carpeta> guarda PNG `d-08-NN-*.png`. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws032bSupport.h"

#include "backlinedsp/ui/MappingPanels.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
std::string envOr(const char* name, const std::string& fallback = {})
{
    const char* v = std::getenv(name);
    return v == nullptr || *v == 0 ? fallback : std::string(v);
}

void savePng(juce::Component& c, const std::string& dir, const std::string& name)
{
    if (dir.empty())
        return;
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    const juce::File file = juce::File(juce::String(dir)).getChildFile(juce::String(name));
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "[08] guardado " << file.getFullPathName() << "\n";
}

void sendMidi(const std::shared_ptr<MidiInbox>& inbox, MidiKind kind, int number, int value, int channel = 1)
{
    REQUIRE(inbox->push({kind, static_cast<std::uint8_t>(channel), static_cast<std::uint8_t>(number),
                         static_cast<std::uint8_t>(value)}));
}

float paramValue(EditorRig& rig, PluginId plugin, ParamId id)
{
    for (const auto& p : rig.source.pluginDetail(plugin).params)
        if (p.id == id)
            return p.value;
    return -1.0f;
}

bool slotBypassed(EditorRig& rig, PluginId plugin)
{
    for (const auto& c : rig.source.state().channels)
        for (const auto& s : c.slots)
            if (s.id == plugin)
                return s.bypass;
    return false;
}

bool channelMuted(EditorRig& rig, ChannelId channel)
{
    for (const auto& c : rig.source.state().channels)
        if (c.id == channel)
            return c.mute;
    return false;
}

/// El guion completo sobre un plugin ya cargado en `channel`, con `param` como parámetro a mover.
void runFlow(EditorRig& rig, const std::shared_ptr<MidiInbox>& inbox, PluginId plugin, ChannelId channel,
             ParamView param, const std::string& tag)
{
    const auto out = envOr("WS_114D_OUT");
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    view.showMode(Mode::Mapping);
    REQUIRE(view.mappingVisible());
    auto& mv = *view.mappingView();
    const auto settle = [&] { rig.settle(180); };
    const auto closeTo = [](float a, float b) { return std::abs(a - b) < 0.02f; };
    const auto bindings = [&]() -> const std::vector<Binding>& { return rig.source.state().control.bindings; };
    std::cout << "[08] === " << tag << ": parámetro «" << param.name << "» (id " << param.id.value << ") del canal "
              << toString(channel) << " ===\n";

    // 1. Añadir a mano: CC 7 a ese parámetro con el rango 20 % a 80 %
    mv.openAdd();
    REQUIRE(mv.addOpen());
    auto& add = *mv.addPanel();
    add.chooseAction(MapAction::Param);
    add.chooseChannel(channel);
    add.choosePlugin(plugin);
    REQUIRE(add.step() == MappingAddPanel::Step::Param);
    const auto listed = std::any_of(add.entries().begin(), add.entries().end(),
                                    [&](const auto& e) { return e.id == "pa" + std::to_string(param.id.value); });
    REQUIRE(listed); // el parámetro real está en la lista del plugin real
    add.chooseParam(param.id);
    add.setKind(MidiSourceKind::ControlChange);
    add.setMidiChannel(0);
    add.setNumber(7);
    add.setRange(0.2f, 0.8f, false);
    savePng(view, out, "d-08-07-anadir-origen-" + tag + ".png");
    REQUIRE(add.addButton().isEnabled());
    add.addButton().onClick();
    REQUIRE(rig.waitFor([&] { return bindings().size() == 1; }));
    settle();
    const auto first = bindings()[0];
    CHECK(first.action.kind == ControlActionKind::SetParam);
    CHECK(first.action.param.plugin == plugin);
    CHECK(first.action.param.param == param.id);
    CHECK(first.action.min == 0.2f);
    CHECK(first.action.max == 0.8f);
    auto* row = mv.rowViewById(bindingIdToString(first.id));
    REQUIRE(row != nullptr);
    std::cout << "[08] fila: " << row->row().detail << " | " << row->row().actionText << " | " << row->row().target
              << " | " << row->row().options << "\n";
    CHECK(row->row().target.find(param.name) != std::string::npos);
    CHECK(row->row().options == "20 % a 80 %");

    // 2. El CC mueve el parámetro dentro del rango (el motor aplica el valor; no hace falta audio)
    const float before = paramValue(rig, plugin, param.id);
    sendMidi(inbox, MidiKind::ControlChange, 7, 127, 3);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.8f); }));
    sendMidi(inbox, MidiKind::ControlChange, 7, 0, 3);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.2f); }));
    sendMidi(inbox, MidiKind::ControlChange, 7, 64, 3);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.2f + 0.6f * 64.0f / 127.0f); }));
    settle();
    std::cout << "[08] valor del parámetro: antes " << before
              << ", con CC 127 = 0,8, con CC 0 = 0,2, con CC 64 = " << paramValue(rig, plugin, param.id)
              << " (esperado " << 0.2f + 0.6f * 64.0f / 127.0f << ")\n";
    CHECK(mv.header().lastLine == "Último mensaje: CC 7 · canal 3 · valor 64");
    CHECK(mv.rowViewById(bindingIdToString(first.id))->row().lastValue == "64");
    savePng(view, out, "d-08-08-cc-a-parametro-" + tag + ".png");

    // 3. Cambiar el rango desde la fila: 0 % a 50 % invertido
    mv.rowViewById(bindingIdToString(first.id))->rangeButton().onClick();
    REQUIRE(mv.rangeOpen());
    mv.rangePanel()->setMinPercent(0);
    mv.rangePanel()->setMaxPercent(50);
    mv.rangePanel()->invertedButton().onClick();
    savePng(view, out, "d-08-09-rango-" + tag + ".png");
    mv.rangePanel()->acceptButton().onClick();
    REQUIRE(rig.waitFor([&] { return bindings()[0].action.inverted && bindings()[0].action.max == 0.5f; }));
    settle();
    CHECK(mv.rowViewById(bindingIdToString(first.id))->row().options == "0 % a 50 %, invertido");
    sendMidi(inbox, MidiKind::ControlChange, 7, 127);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.0f); }));
    sendMidi(inbox, MidiKind::ControlChange, 7, 0);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.5f); }));

    // 4. Bypass del plugin, aprendiendo: el CC 21 se aprende y luego activa y desactiva el bypass
    mv.openAdd();
    {
        auto& p = *mv.addPanel();
        p.chooseAction(MapAction::Bypass);
        p.chooseChannel(channel);
        p.choosePlugin(plugin);
        REQUIRE(p.step() == MappingAddPanel::Step::Source);
        p.learnButton().onClick();
    }
    REQUIRE(rig.waitFor([&] { return rig.source.state().control.learnArmed; }));
    CHECK(mv.header().learnLine.find("Esperando MIDI") == 0);
    sendMidi(inbox, MidiKind::ControlChange, 21, 127);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().control.learnArmed && bindings().size() == 2; }));
    CHECK_FALSE(slotBypassed(rig, plugin)); // aprender consume el mensaje: no activa el bypass
    settle();
    const auto bypassRow = std::find_if(bindings().begin(), bindings().end(),
                                        [](const Binding& b) { return b.action.kind == ControlActionKind::SetBypass; });
    REQUIRE(bypassRow != bindings().end());
    CHECK(bypassRow->source == MidiSource{MidiSourceKind::ControlChange, 1, 21, std::nullopt});
    sendMidi(inbox, MidiKind::ControlChange, 21, 127);
    REQUIRE(rig.waitFor([&] { return slotBypassed(rig, plugin); }));
    sendMidi(inbox, MidiKind::ControlChange, 21, 0);
    REQUIRE(rig.waitFor([&] { return !slotBypassed(rig, plugin); }));

    // 5. Mute del canal con una nota a mano: cada nota alterna
    mv.openAdd();
    {
        auto& p = *mv.addPanel();
        p.chooseAction(MapAction::Mute);
        p.chooseChannel(channel);
        p.setKind(MidiSourceKind::Note);
        p.setMidiChannel(10);
        p.setNumber(40);
        REQUIRE(p.addButton().isEnabled());
        p.addButton().onClick();
    }
    REQUIRE(rig.waitFor([&] { return bindings().size() == 3; }));
    sendMidi(inbox, MidiKind::Note, 40, 100, 10);
    REQUIRE(rig.waitFor([&] { return channelMuted(rig, channel); }));
    sendMidi(inbox, MidiKind::Note, 40, 100, 10);
    REQUIRE(rig.waitFor([&] { return !channelMuted(rig, channel); }));
    settle();
    for (const auto& r : mv.allRows())
        if (r.bindingId != 0)
            std::cout << "[08]   " << r.id << ": " << r.sourceText << " | " << r.detail << " | " << r.actionText
                      << " | " << r.target << (r.options.empty() ? std::string() : " | " + r.options)
                      << (r.lastValue.empty() ? std::string() : " | valor " + r.lastValue) << "\n";
    savePng(view, out, "d-08-10-tabla-con-tres-asignaciones-" + tag + ".png");

    // 6. SHOW: se ve y no se edita; el CC sigue moviendo el parámetro
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    settle();
    CHECK_FALSE(mv.editable());
    mv.openAdd();
    CHECK_FALSE(mv.addOpen());
    mv.openRange(mv.rowViewById(bindingIdToString(first.id))->row());
    CHECK_FALSE(mv.rangeOpen());
    CHECK(mv.addButton().getAlpha() < 1.0f);
    sendMidi(inbox, MidiKind::ControlChange, 7, 127);
    REQUIRE(rig.waitFor([&] { return closeTo(paramValue(rig, plugin, param.id), 0.0f); }));
    savePng(view, out, "d-08-11-show-" + tag + ".png");
    std::cout << "[08] " << tag << ": recorrido completo con el motor real\n";
}
} // namespace

TEST_CASE("ws114d real plugin: CC to parameter, bypass and mute through Mapping on the real engine (test plugin)",
          "[ws114d][realengine][param]")
{
    auto inbox = std::make_shared<MidiInbox>(256);
    EditorRig rig({}, inbox);
    REQUIRE(rig.scan());
    const auto channel = rig.source.state().channels[0].id;
    const auto plugin = rig.addPlugin(kEditorPlugin, channel.value);
    REQUIRE(plugin.value != 0);
    const auto detail = rig.source.pluginDetail(plugin);
    const auto it =
        std::find_if(detail.params.begin(), detail.params.end(), [](const ParamView& p) { return p.name == "Gain"; });
    REQUIRE(it != detail.params.end());
    runFlow(rig, inbox, plugin, channel, *it, "probe");
}

TEST_CASE("ws114d real plugin: CC to the gain of a TDR Nova band through Mapping on the real engine",
          "[ws114d][realengine][param][plugins]")
{
    if (envOr("WS_PLUGIN_TESTS") != "1")
        SKIP("WS_PLUGIN_TESTS != 1: tests con plugins reales desactivados");
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba (no se abre ninguna ventana)
    namespace fsx = std::filesystem;
    const fsx::path source = envOr("WS_PLUGIN_TESTS_VST3_DIR", "C:/Program Files/Common Files/VST3");
    const auto file = source / "TDR Nova.vst3";
    if (!test::real_plugins::allowed(file.string())) // WS-255: sólo plugins gratuitos
        SKIP(test::real_plugins::rejection(file.string()));
    if (!fsx::exists(file))
        SKIP("no esta instalado: " << file.string());
    // Una carpeta propia con una copia del .vst3: el escaner real no recorre las otras decenas de plugins
    const auto dir = fsx::temp_directory_path() / ("ws114d-vst3-" + std::to_string(std::random_device{}()));
    fsx::create_directories(dir);
    struct Cleanup
    {
        fsx::path path;
        ~Cleanup()
        {
            std::error_code ignored;
            fsx::remove_all(path, ignored);
        }
    } cleanup{dir};
    fsx::copy(file, dir / file.filename(), fsx::copy_options::recursive | fsx::copy_options::overwrite_existing);

    auto inbox = std::make_shared<MidiInbox>(256);
    EditorRig rig(dir, inbox);
    REQUIRE(rig.scan());
    const auto& catalog = rig.source.catalog();
    const auto found = std::find_if(catalog.begin(), catalog.end(), [](const PluginDescription& d)
                                    { return d.ref.name.find("Nova") != std::string::npos; });
    REQUIRE(found != catalog.end());
    // TDR Nova va a un canal estéreo (el Bus del rig, como en WS-113 y WS-114 b)
    const std::uint32_t busChannel = 5;
    const auto plugin = rig.addPlugin(found->ref.name, busChannel);
    REQUIRE(plugin.value != 0);
    const auto detail = rig.source.pluginDetail(plugin);
    REQUIRE_FALSE(detail.params.empty());
    // La ganancia de una banda: el primer parámetro continuo, visible y editable cuyo nombre dice «gain»
    const auto lower = [](std::string s)
    {
        for (auto& c : s)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const auto gain = std::find_if(
        detail.params.begin(), detail.params.end(), [&](const ParamView& p)
        { return !p.hidden && !p.readOnly && p.steps == 0 && lower(p.name).find("gain") != std::string::npos; });
    REQUIRE(gain != detail.params.end());
    runFlow(rig, inbox, plugin, ChannelId{busChannel}, *gain, "tdr-nova");
}
