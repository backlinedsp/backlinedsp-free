// WS-114 (b): lógica pura de la navegación por modos: ModeNav (modos, capas con origen y efectos sobre el editor),
// teclas 1 a 5, política de SHOW por contenido y paridad de ShowModePolicy.h con la lista común de comandos que SHOW
// bloquea (core/tests/fixtures/show-policy-parity.json; los lados del motor y del remoto la leen también). Sin JUCE.
// Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/ModeNav.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

namespace
{
constexpr PluginId kPlugin{7};
constexpr ChannelId kChannel{2};

KeyChord plain(Key k)
{
    return KeyChord{k, false, false, false};
}
} // namespace

// ---- ModeNav -------------------------------------------------------------------------------------------------------

TEST_CASE("ws114 modenav: the five modes keep the order of the strip and their digits", "[ws114][modenav]")
{
    CHECK(kModeCount == 5);
    const char* labels[] = {"Rack", "Cadena", "Cues", "Canales", "Mapping"};
    for (int i = 0; i < kModeCount; ++i)
    {
        const auto mode = modeFromIndex(i);
        REQUIRE(mode.has_value());
        INFO(i);
        CHECK(modeIndex(*mode) == i);
        CHECK(std::string(modeLabel(*mode)) == labels[i]);
        CHECK(digitForMode(*mode) == i + 1);
        REQUIRE(modeForDigit(i + 1).has_value());
        CHECK(*modeForDigit(i + 1) == *mode);
        CHECK(modeFromKey(modeKey(*mode)) == mode);
    }
    CHECK_FALSE(modeForDigit(0).has_value());
    CHECK_FALSE(modeForDigit(6).has_value()); // WS-227: la 6 ya no es un modo
    CHECK_FALSE(modeForDigit(7).has_value());
    CHECK_FALSE(modeFromIndex(-1).has_value());
    CHECK_FALSE(modeFromIndex(5).has_value());
    CHECK_FALSE(modeFromKey("live").has_value());  // WS-227: Directo ya no existe
    CHECK(modeFromKey("snapshots") == Mode::Cues); // alias de `view:snapshots`
    CHECK_FALSE(modeFromKey("io").has_value());    // la pantalla I/O no es un modo
    CHECK_FALSE(modeFromKey("nada").has_value());
}

TEST_CASE("ws114 modenav: with SHOW every mode is reachable and none is left dimmed", "[ws114][modenav][show]")
{
    for (const auto mode : kModes)
    {
        INFO(modeLabel(mode));
        // La navegacion es libre: SHOW no cambia nada (ADR-0012 decision 5).
        CHECK(canEnter(mode, true) == canEnter(mode, false));
        CHECK(canEnter(mode, true) == isModeAvailable(mode));
    }
    // Mapping (WS-114 d) y Canales (WS-114 c) ya existen: los cinco modos estan disponibles.
    for (const auto mode : kModes)
    {
        INFO(modeLabel(mode));
        CHECK(isModeAvailable(mode));
        CHECK(modeUnavailableReason(mode).empty());
    }
}

TEST_CASE("ws114 modenav: the plugin panel is a layer over the origin mode and Back returns to it",
          "[ws114][modenav][layer]")
{
    for (const auto origin : {Mode::Rack, Mode::Chain, Mode::Mapping})
    {
        INFO(modeLabel(origin));
        NavEffects fx;
        ModeNav s;
        s.mode = origin;
        const auto open = openPlugin(s, kPlugin, fx);
        CHECK(open.mode == origin); // la franja sigue resaltando el origen
        CHECK(open.layer == Layer::Plugin);
        CHECK(open.plugin == kPlugin);
        CHECK(fx.showEditor);
        CHECK_FALSE(fx.hideEditor);

        const auto closed = back(open, fx);
        CHECK(closed.mode == origin);
        CHECK(closed.layer == Layer::None);
        CHECK_FALSE(closed.plugin.isValid());
        CHECK(fx.hideEditor);
        CHECK_FALSE(fx.showEditor);
    }
}

TEST_CASE("ws114 modenav: changing mode with a layer open closes it with hide, never close", "[ws114][modenav][layer]")
{
    NavEffects fx;
    ModeNav s;
    s.mode = Mode::Chain;
    const auto open = openPlugin(s, kPlugin, fx);
    const auto cues = goTo(open, Mode::Cues, fx);
    CHECK(cues.mode == Mode::Cues);
    CHECK(cues.layer == Layer::None);
    CHECK(fx.hideEditor);
    CHECK_FALSE(fx.showEditor);
    // Sin capa de plugin no hay nada que ocultar.
    const auto mapping = goTo(cues, Mode::Mapping, fx);
    CHECK(mapping.mode == Mode::Mapping);
    CHECK_FALSE(fx.hideEditor);
    // NavEffects no tiene un campo `close`: el tipo mismo impide pedir editor.close (invariante 4 de ADR-0012).
    static_assert(sizeof(NavEffects) == 2 * sizeof(bool));
}

TEST_CASE("ws114 modenav: the library drawer is a layer with an origin and is closed to SHOW",
          "[ws114][modenav][layer]")
{
    NavEffects fx;
    ModeNav s;
    s.mode = Mode::Chain;
    const auto drawer = openLibrary(s, kChannel, false, fx);
    CHECK(drawer.mode == Mode::Chain); // anadir desde la Cadena vuelve a la Cadena (WS-044 b)
    CHECK(drawer.layer == Layer::Library);
    CHECK(drawer.channel == kChannel);
    CHECK_FALSE(fx.hideEditor);
    const auto closed = back(drawer, fx);
    CHECK(closed.mode == Mode::Chain);
    CHECK(closed.layer == Layer::None);
    CHECK_FALSE(fx.hideEditor); // el cajon no tiene editor

    // Invariante 5: con SHOW el cajon no se abre (el estado no cambia y no hay efectos).
    fx.hideEditor = true; // se limpia aunque venga sucio
    const auto locked = openLibrary(s, kChannel, true, fx);
    CHECK(locked == s);
    CHECK_FALSE(fx.hideEditor);
    CHECK_FALSE(fx.showEditor);

    // El «+» del panel: el cajon se abre sobre el modo de origen y oculta el editor del panel.
    const auto panel = openPlugin(s, kPlugin, fx);
    const auto plus = openLibrary(panel, kChannel, false, fx);
    CHECK(plus.mode == Mode::Chain);
    CHECK(plus.layer == Layer::Library);
    CHECK(fx.hideEditor);
}

TEST_CASE("ws114 modenav: Settings is a window layer that the mode change also closes", "[ws114][modenav][layer]")
{
    NavEffects fx;
    ModeNav s;
    s.mode = Mode::Cues;
    const auto settings = openSettings(s);
    CHECK(settings.layer == Layer::Settings);
    CHECK(settings.mode == Mode::Cues);
    CHECK(closeSettings(settings).layer == Layer::None);
    CHECK(closeSettings(s) == s);
    const auto rack = goTo(settings, Mode::Rack, fx);
    CHECK(rack.layer == Layer::None);
    CHECK_FALSE(fx.hideEditor);
    // Ajustes sobre el panel de un plugin lo tapa sin cerrarlo: la capa abierta sigue siendo la del plugin.
    const auto panel = openPlugin(s, kPlugin, fx);
    CHECK(openSettings(panel) == panel);
    CHECK(closeSettings(panel) == panel);
}

TEST_CASE("ws114 modenav: random walks keep the invariants of the layers", "[ws114][modenav][layer]")
{
    std::uint32_t seed = 12345;
    const auto next = [&seed]
    {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 16;
    };
    ModeNav s;
    for (int step = 0; step < 4000; ++step)
    {
        NavEffects fx;
        const auto before = s;
        const bool show = next() % 7 == 0;
        switch (next() % 6)
        {
        case 0:
            s = goTo(s, *modeFromIndex(static_cast<int>(next() % kModeCount)), fx);
            CHECK(s.layer == Layer::None);
            CHECK(fx.hideEditor == (before.layer == Layer::Plugin));
            break;
        case 1:
            s = openPlugin(s, PluginId{1 + next() % 5}, fx);
            CHECK(s.mode == before.mode);
            CHECK(s.layer == Layer::Plugin);
            break;
        case 2:
            s = openLibrary(s, ChannelId{1 + next() % 4}, show, fx);
            CHECK(s.mode == before.mode);
            if (show)
                CHECK(s == before);
            else
                CHECK(s.layer == Layer::Library);
            break;
        case 3:
            s = back(s, fx);
            CHECK(s.mode == before.mode);
            CHECK(s.layer == Layer::None);
            CHECK(fx.hideEditor == (before.layer == Layer::Plugin));
            break;
        case 4:
            s = openSettings(s);
            CHECK(s.mode == before.mode);
            break;
        default:
            s = closeSettings(s);
            CHECK(s.mode == before.mode);
            break;
        }
        // Nunca se pide mostrar y ocultar a la vez, y el plugin sólo existe con la capa del plugin.
        CHECK_FALSE((fx.hideEditor && fx.showEditor));
        CHECK(((s.layer == Layer::Plugin) == s.plugin.isValid() || s.layer == Layer::Library ||
               s.layer == Layer::Settings));
    }
}

// ---- Teclas --------------------------------------------------------------------------------------------------------

TEST_CASE("ws114 keys: 1 to 5 follow the strip, the 6 does nothing and the comma opens Settings", "[ws114][keys]")
{
    const auto map = KeyMap::defaults();
    KeyContext ctx;
    const KeyAction expected[] = {KeyAction::ShowRack, KeyAction::ShowChain, KeyAction::ShowCues,
                                  KeyAction::ShowChannels, KeyAction::ShowMapping};
    for (int digit = 1; digit <= 5; ++digit)
    {
        INFO(digit);
        CHECK(map.resolve(plain(digitKey(digit)), ctx).action == expected[digit - 1]);
        // la franja y las teclas usan el mismo orden
        CHECK(modeForDigit(digit).has_value());
    }
    CHECK_FALSE(map.resolve(plain(digitKey(6)), ctx).consumed()); // WS-227: la 6 no esta asignada
    CHECK_FALSE(map.resolve(plain(digitKey(7)), ctx).consumed());
    CHECK(map.resolve(KeyChord{Key::Comma, true, false, false}, ctx).action == KeyAction::OpenSettings);
    CHECK_FALSE(map.resolve(plain(Key::Comma), ctx).consumed());
}

TEST_CASE("ws114 keys: a snapshot keyTrigger wins over the mode key and no digit becomes reserved", "[ws114][keys]")
{
    auto map = KeyMap::defaults();
    map.setSnapshotKeys({{SnapshotId{1}, "Uno", "3"}, {SnapshotId{2}, "Dos", "F2"}});
    KeyContext ctx;
    const auto three = map.resolve(plain(digitKey(3)), ctx);
    CHECK(three.action == KeyAction::RecallSnapshot); // gana a la tecla de Cues
    CHECK(three.snapshot == SnapshotId{1});
    CHECK(map.rejected().empty());
    // Los dígitos no son teclas reservadas (invalidaría disparadores ya guardados), la 6 tampoco (WS-227).
    for (int digit = 0; digit <= 9; ++digit)
        CHECK_FALSE(isReservedChord(plain(digitKey(digit))));
    // Con un campo de texto con foco, los dígitos son del campo.
    ctx.textFocus = true;
    for (int digit = 1; digit <= 6; ++digit) // la 6 tambien: sin asignar y sin campo
        CHECK_FALSE(map.resolve(plain(digitKey(digit)), ctx).consumed());
    // Pero Ctrl/Cmd+, sigue valiendo (no escribe).
    CHECK(map.resolve(KeyChord{Key::Comma, true, false, false}, ctx).action == KeyAction::OpenSettings);
}

TEST_CASE("ws114 keys: mode keys, panic and recall work with SHOW on", "[ws114][keys][show]")
{
    const auto map = KeyMap::defaults();
    KeyContext ctx;
    ctx.showMode = true;
    for (int digit = 1; digit <= 5; ++digit)
        CHECK(map.resolve(plain(digitKey(digit)), ctx).run());
    CHECK(map.resolve(KeyChord{Key::Space, true, false, false}, ctx).run()); // pánico
    CHECK(map.resolve(plain(Key::PageDown), ctx).run());                     // paso de snapshot
    CHECK(map.resolve(KeyChord{Key::Comma, true, false, false}, ctx).run());
}

// ---- SHOW por contenido: la política de la UI contra la lista común
// ---------------------------------------------------

namespace
{
const std::map<std::string, RackCommand>& rackCommandsByName()
{
    static const std::map<std::string, RackCommand> table = {
        {"SetBypass", RackCommand::SetBypass},
        {"SetChainBypass", RackCommand::SetChainBypass},
        {"SetMute", RackCommand::SetMute},
        {"SetSolo", RackCommand::SetSolo},
        {"SetTrim", RackCommand::SetTrim},
        {"RecallSnapshot", RackCommand::RecallSnapshot},
        {"SaveSnapshot", RackCommand::SaveSnapshot},
        {"RenameSnapshot", RackCommand::RenameSnapshot},
        {"SetSnapshotColour", RackCommand::SetSnapshotColour},
        {"SetSnapshotTrigger", RackCommand::SetSnapshotTrigger},
        {"SetShowMode", RackCommand::SetShowMode},
        {"ResetXruns", RackCommand::ResetXruns},
        {"SetSendLevel", RackCommand::SetSendLevel},
        {"MovePlugin", RackCommand::MovePlugin},
        {"CopyPlugin", RackCommand::CopyPlugin},
        {"RemovePlugin", RackCommand::RemovePlugin},
        {"AddPlugin", RackCommand::AddPlugin},
        {"AddChannel", RackCommand::AddChannel},
        {"RemoveChannel", RackCommand::RemoveChannel},
        {"MoveChannel", RackCommand::MoveChannel},
        {"ChangeDevice", RackCommand::ChangeDevice},
        {"ChangeSampleRate", RackCommand::ChangeSampleRate},
        {"ChangeBufferSize", RackCommand::ChangeBufferSize},
        {"SetPatch", RackCommand::SetPatch},
        {"RunLoopback", RackCommand::RunLoopback},
        {"UpdateSnapshot", RackCommand::UpdateSnapshot},
        {"DeleteSnapshot", RackCommand::DeleteSnapshot},
        {"SetSnapshotKeyTrigger", RackCommand::SetSnapshotKeyTrigger},
        {"Connect", RackCommand::Connect},
        {"Disconnect", RackCommand::Disconnect},
        {"AddSumNode", RackCommand::AddSumNode},
        {"RemoveHostNode", RackCommand::RemoveHostNode},
        {"AddSend", RackCommand::AddSend},
        {"RemoveSend", RackCommand::RemoveSend},
        {"AddBus", RackCommand::AddBus},
        {"ToLinear", RackCommand::ToLinear},
        {"SetSendPre", RackCommand::SetSendPre},
        {"SetSendTarget", RackCommand::SetSendTarget},
        {"SetMidiDevice", RackCommand::SetMidiDevice},
        {"MidiLearn", RackCommand::MidiLearn},
        {"RemoveBinding", RackCommand::RemoveBinding},
        {"ChangeAppearance", RackCommand::ChangeAppearance},
        {"SetPanic", RackCommand::SetPanic},
        {"SetLatencyBudget", RackCommand::SetLatencyBudget},
        {"AddBinding", RackCommand::AddBinding},
        {"UpdateBinding", RackCommand::UpdateBinding},
        {"SetListenOutputs", RackCommand::SetListenOutputs}, // WS-252 (c)
        {"ClearListen", RackCommand::ClearListen},
        {"SetListenLevel", RackCommand::SetListenLevel},
        {"NewSession", RackCommand::NewSession}, // WS-249 (b)
        {"OpenSession", RackCommand::OpenSession},
        {"RevertSession", RackCommand::RevertSession},
    };
    return table;
}

json loadParity()
{
    std::ifstream in(BACKLINEDSP_PARITY_FIXTURE, std::ios::binary);
    REQUIRE(in.good());
    return json::parse(in);
}
} // namespace

TEST_CASE("ws114 parity: ShowModePolicy covers every RackCommand and the table has no stale names",
          "[ws114][show][parity]")
{
    // El último valor del enum es RevertSession: la tabla nombra todos (si alguien añade uno, este test avisa).
    CHECK(rackCommandsByName().size() == static_cast<std::size_t>(RackCommand::RevertSession) + 1);
    std::set<int> seen;
    for (const auto& [name, command] : rackCommandsByName())
    {
        INFO(name);
        CHECK(seen.insert(static_cast<int>(command)).second);
    }
}

TEST_CASE("ws114 parity: the UI policy agrees with the common list, command by command", "[ws114][show][parity]")
{
    const auto parity = loadParity();
    std::set<std::string> covered;
    for (const auto& entry : parity.at("commands"))
    {
        const bool engineLocked = entry.at("locked").get<bool>();
        const bool uiLocked = entry.value("uiLocked", engineLocked);
        // La UI es igual de estricta que el motor o más; nunca menos (el motor es la barrera).
        CHECK((uiLocked || !engineLocked));
        if (!entry.contains("ui"))
            continue;
        for (const auto& name : entry.at("ui"))
        {
            const auto it = rackCommandsByName().find(name.get<std::string>());
            INFO(entry.at("type").get<std::string>() << " -> " << name.get<std::string>());
            REQUIRE(it != rackCommandsByName().end());
            CHECK(isLockedByShowMode(it->second) == uiLocked);
            // Con SHOW activo la política consultable dice lo mismo; sin SHOW todo está permitido.
            CHECK(ShowModePolicy{true}.isAllowed(it->second) == !uiLocked);
            CHECK(ShowModePolicy{false}.isAllowed(it->second));
            covered.insert(name.get<std::string>());
        }
    }
    for (const auto& entry : parity.at("uiOnly"))
    {
        const auto name = entry.at("ui").get<std::string>();
        const auto it = rackCommandsByName().find(name);
        INFO(name);
        REQUIRE(it != rackCommandsByName().end());
        CHECK(isLockedByShowMode(it->second) == entry.at("locked").get<bool>());
        covered.insert(name);
    }
    // Todo RackCommand de la UI está en la lista común (con comando del protocolo o declarado «solo UI»).
    for (const auto& [name, command] : rackCommandsByName())
    {
        (void)command;
        INFO(name);
        CHECK(covered.count(name) == 1);
    }
}

TEST_CASE("ws114 parity: SHOW and panic never give way and the continuous controls stay allowed",
          "[ws114][show][parity]")
{
    const ShowModePolicy show(true);
    for (const auto command :
         {RackCommand::SetPanic, RackCommand::SetShowMode, RackCommand::RecallSnapshot, RackCommand::SetBypass,
          RackCommand::SetChainBypass, RackCommand::SetMute, RackCommand::SetSolo, RackCommand::SetTrim,
          RackCommand::SetSendLevel, RackCommand::SaveSnapshot, RackCommand::ResetXruns})
        CHECK(show.isAllowed(command));
    // Lo que SHOW bloquea es contenido: la apertura de cualquier modo no pasa por la política.
    for (const auto mode : kModes)
        CHECK(canEnter(mode, true) == isModeAvailable(mode));
}

TEST_CASE("ws114 palette: SHOW keeps every mode command and hides only the library drawer", "[ws114][palette][show]")
{
    RackState state;
    state.showMode = true;
    ChannelView c;
    c.id = ChannelId{1};
    state.channels.push_back(c);
    const auto list = buildPaletteCommands(state, true, KeyMap::defaults());
    const auto has = [&](PaletteAction a)
    { return std::any_of(list.begin(), list.end(), [&](const auto& cmd) { return cmd.action == a; }); };
    CHECK(has(PaletteAction::ShowRack));
    CHECK(has(PaletteAction::ShowChain));
    CHECK(has(PaletteAction::ShowCues));
    CHECK(has(PaletteAction::ShowMapping));
    CHECK(has(PaletteAction::ShowChannels));
    CHECK(has(PaletteAction::ShowIo));
    CHECK(has(PaletteAction::OpenSettings));
    CHECK_FALSE(has(PaletteAction::ShowPlugins));
    // Las teclas se anuncian también con SHOW
    for (const auto& cmd : list)
        if (cmd.action == PaletteAction::ShowRack)
            CHECK(cmd.hint == "1");
        else if (cmd.action == PaletteAction::ShowCues)
            CHECK(cmd.hint == "3");
        else if (cmd.action == PaletteAction::ShowChain)
            CHECK(cmd.hint == "2");
}

TEST_CASE("ws114 modebar: the library icon joins the right group before the palette and never overlaps",
          "[ws114][bars][modebar][cab6]")
{
    ModeBarMeasure m;
    m.modeLabelled = {96, 118, 92, 112, 114};
    m.counterW = 170;
    m.latencyW = 100;
    m.libraryW = 44;
    bool sawLabels = false, sawIcons = false;
    for (int width = 1600; width >= 420; width -= 5)
    {
        m.width = width;
        const auto plan = planModeBar(m);
        INFO("width=" << width);
        (plan.labels ? sawLabels : sawIcons) = true;
        if (!plan.fits)
            continue;
        std::vector<Span> spans(plan.mode.begin(), plan.mode.end());
        spans.push_back(plan.library);
        spans.push_back(plan.palette);
        spans.push_back(plan.settings);
        if (plan.showLatency)
            spans.push_back(plan.latency);
        if (plan.showCounter)
            spans.push_back(plan.counter);
        for (std::size_t i = 0; i < spans.size(); ++i)
        {
            CHECK(spans[i].x >= 0);
            CHECK(spans[i].right() <= width);
            for (std::size_t j = i + 1; j < spans.size(); ++j)
            {
                const bool apart = spans[i].right() <= spans[j].x || spans[j].right() <= spans[i].x;
                CHECK(apart);
            }
        }
        CHECK(plan.library.right() <= plan.palette.x); // biblioteca, paleta y Ajustes, en ese orden
        CHECK(plan.palette.right() <= plan.settings.x);
        if (plan.showLatency)
            CHECK(plan.latency.right() <= plan.library.x);
    }
    CHECK(sawLabels);
    CHECK(sawIcons);
    // Sin icono de biblioteca el reparto es el de antes
    m.libraryW = 0;
    m.width = 1600;
    CHECK(planModeBar(m).library.empty());
}
