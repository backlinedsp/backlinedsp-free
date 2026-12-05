// WS-204: la key (sidechain) se elige en el plugin que la recibe, sobre el Rack completo con MockEngine (widgets JUCE
// sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre la celda «KEY» de la Cadena
// (que el rótulo «KEY ← 12 Coros L» cabe entero en Normal y Táctil), el recorrido celda -> lista -> «3 Bombo», el
// puerto key, SHOW, «Key desde…» en el Rack y la ayuda enlazada. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainStrip.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// Doce canales de directo y un bus; «Comp bajo» (pl3) y «EQ bajo» (pl4) en el 2.
SessionModel liveSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const char* names[] = {"Voz",     "Bajo",    "Bombo",    "Caja",   "Tom 1",   "Tom 2",
                           "Aereo L", "Aereo R", "Guitarra", "Teclas", "Coros R", "Coros L"};
    std::uint32_t id = 1;
    for (const char* name : names)
    {
        s.channels.push_back(makeChannel(id, name, static_cast<int>(id), static_cast<int>(id)));
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    ChannelModel bus = makeChannel(13, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    s.channels.push_back(bus);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo")};
    s.plugins[0].sidechainChannels = 2; // «Comp bajo»: se sabe que tiene bus de key (WS-204: sólo entonces hay celda)
    s.plugins[1].sidechainChannels = 0; // «EQ bajo» no tiene bus de key: sin celda
    s.nextId.ch = 14;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal)
    {
        engine = std::make_unique<MockEngine>(liveSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(ch(2));
        // Se espía lo que la vista cuenta al usuario, reenviándolo igualmente.
        const auto forwardResult = chain->onResult;
        chain->onResult = [this, forwardResult](CommandResult r, const juce::String& text)
        {
            results.push_back(r);
            if (text.isNotEmpty())
                ++okNotices;
            if (forwardResult)
                forwardResult(r, text);
        };
        const auto forwardStatus = chain->onStatus;
        chain->onStatus = [this, forwardStatus](const juce::String& text, NoticeClass cls)
        {
            statuses.push_back(text.toStdString());
            if (forwardStatus)
                forwardStatus(text, cls);
        };
    }

    ModuleKeyCell* cell(PluginId plugin) const
    {
        return chain->canvas().keyCellFor(makeNodeId(NodeSpace::Plugin, plugin.value));
    }
    int keySends(PluginId target) const
    {
        int n = 0;
        for (const auto& c : engine->session().channels)
            for (const auto& s : c.sends)
                if (s.toSidechain == target)
                    ++n;
        return n;
    }
    /// Cuántos avisos ha recibido el usuario desde que se creó el rig: textos de estado, textos de «hecho» y
    /// resultados que no son Ok.
    int notices() const
    {
        int failed = 0;
        for (const auto r : results)
            failed += r == CommandResult::Ok || r == CommandResult::NoChange ? 0 : 1;
        return static_cast<int>(statuses.size()) + okNotices + failed;
    }

    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
    std::vector<CommandResult> results;
    std::vector<std::string> statuses;
    int okNotices = 0;
};

std::vector<std::string> linkedHelpIds(juce::Component& root)
{
    std::vector<std::string> ids;
    const std::function<void(juce::Component&)> walk = [&](juce::Component& c)
    {
        if (dynamic_cast<WsButton*>(&c) != nullptr)
            ids.push_back(help::idOf(c).toStdString());
        for (auto* child : c.getChildren())
            walk(*child);
    };
    walk(root);
    return ids;
}

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws204 widget: la celda KEY esta en el plugin que admite key y no en el que no",
                 "[ws204][widget][chain][key]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density);
        auto* comp = r.cell(pl(3));
        REQUIRE(comp != nullptr);
        CHECK(comp->isVisible());
        CHECK(comp->getHeight() >= controlHeight(density)); // 44 / 56 px
        CHECK(comp->getWidth() >= controlHeight(density));
        CHECK(comp->displayText() == "KEY");
        CHECK(help::idOf(*comp) == "chain.node-key");
        CHECK(r.cell(pl(4)) == nullptr); // «EQ bajo» no tiene bus de key
        const auto* box = r.chain->geometry().find(plNode(4));
        REQUIRE(box != nullptr);
        CHECK(box->keyCell.empty());
        CHECK(box->inKeyZone.empty());
        CHECK_FALSE(r.chain->tapKeyCell(plNode(4)));
        CHECK_FALSE(r.chain->overlayOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: celda, lista y 3 Bombo, y el cambio ya se ve sin ningun aviso",
                 "[ws204][widget][chain][key]")
{
    Rig r;
    auto* cell = r.cell(pl(3));
    REQUIRE(cell != nullptr);
    REQUIRE(r.keySends(pl(3)) == 0);

    cell->onClick(); // el toque en la celda (CADENA, ›, celda «KEY»)
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().title().toStdString() == "Key desde: Comp bajo");
    const auto& entries = r.chain->overlayEntries();
    REQUIRE(entries.size() == 13);
    CHECK(entries.front().id == kKeyNoneId);
    CHECK(entries.front().text.rfind("\xE2\x80\x94", 0) == 0); // «—» (y «· actual» mientras no hay key)
    CHECK(entries[1].text == "1 Voz");
    const auto bombo =
        std::find_if(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.id == "key:3"; });
    REQUIRE(bombo != entries.end());
    CHECK(bombo->text == "3 Bombo");
    CHECK_FALSE(bombo->dimmed);

    REQUIRE(r.chain->chooseEntry("key:3")); // el segundo toque
    CHECK_FALSE(r.chain->overlayOpen());
    CHECK(r.keySends(pl(3)) == 1);
    cell = r.cell(pl(3));
    REQUIRE(cell != nullptr);
    CHECK(cell->displayText() == "KEY \xE2\x86\x90 3 Bombo");
    CHECK(r.notices() == 0); // el cambio ya se ve en la celda: ni «hecho» ni estado
    REQUIRE(r.results.size() == 1);
    CHECK(r.results.front() == CommandResult::Ok);

    // Cambiar de origen y quitar la key: siempre un solo envío y, de nuevo, ningún aviso.
    cell->onClick();
    REQUIRE(r.chain->chooseEntry("key:4"));
    CHECK(r.keySends(pl(3)) == 1);
    CHECK(r.cell(pl(3))->displayText() == "KEY \xE2\x86\x90 4 Caja");
    r.cell(pl(3))->onClick();
    REQUIRE(r.chain->chooseEntry(kKeyNoneId));
    CHECK(r.keySends(pl(3)) == 0);
    CHECK(r.cell(pl(3))->displayText() == "KEY");
    CHECK(r.notices() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws204 widget: el rotulo KEY lleva el canal entero (3 Bombo, 12 Coros L) en Normal y Tactil",
                 "[ws204][widget][chain][key]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        Rig r(density);
        for (const auto& [channel, expected] :
             {std::pair<std::uint32_t, const char*>{3, "KEY \xE2\x86\x90 3 Bombo"},
              std::pair<std::uint32_t, const char*>{12, "KEY \xE2\x86\x90 12 Coros L"}})
        {
            REQUIRE(applyKeySource(*r.engine, pl(3), ch(channel)) == CommandResult::Ok);
            r.chain->refresh();
            auto* cell = r.cell(pl(3));
            REQUIRE(cell != nullptr);
            INFO(expected);
            CHECK(cell->displayText().toStdString() == expected); // entero, sin «…»
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: un nombre de canal muy largo se acorta pero el numero no",
                 "[ws204][widget][chain][key]")
{
    auto session = liveSession();
    session.channels[11].name = "Coros de la banda de metales";
    MockEngine engine(session, EditionLimits::unlimited());
    RackViewOptions options;
    options.animate = false;
    RackView rack(engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(2));
    REQUIRE(applyKeySource(engine, pl(3), ch(12)) == CommandResult::Ok);
    chain->refresh();
    auto* cell = chain->canvas().keyCellFor(plNode(3));
    REQUIRE(cell != nullptr);
    const auto text = cell->displayText().toStdString();
    CHECK(text.rfind("KEY \xE2\x86\x90 12 ", 0) == 0);
    CHECK(text.find("\xE2\x80\xA6") != std::string::npos);
    CHECK(text != "KEY \xE2\x86\x90 12 Coros de la banda de metales");
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: el puerto key sin conexion a medias abre la lista; con una armada conecta",
                 "[ws204][widget][chain][key]")
{
    Rig r;
    const auto* box = r.chain->geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    // Sin conexión a medias: tocar el puerto key abre «Key desde…» (antes decía «toca primero la salida»).
    r.chain->tapCanvas(box->inKeyPoint.x, box->inKeyPoint.y);
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->overlayEntries().size() == 13);
    r.chain->closeOverlay();

    // Con una salida armada, el puerto key conecta como hoy y no abre nada.
    const auto* in = r.chain->geometry().find(inNode(2));
    REQUIRE(in != nullptr);
    r.chain->tapOutPort(inNode(2));
    REQUIRE(r.chain->connectSource() == inNode(2));
    r.chain->tapCanvas(box->inKeyPoint.x, box->inKeyPoint.y);
    CHECK_FALSE(r.chain->overlayOpen());
    const auto& st = r.chain->state();
    const bool wired = std::any_of(st.edges.begin(), st.edges.end(), [&](const ChainEdgeView& e)
                                   { return e.to == plNode(3) && e.port == InputPort::Sidechain; });
    CHECK(wired);

    // Y con una conexión armada, tocar la celda KEY hace lo mismo que el puerto (conecta a la key, no abre la lista).
    r.chain->clearSelection();
    r.chain->tapOutPort(inNode(2));
    REQUIRE(r.chain->connectSource() == inNode(2));
    const auto* box2 = r.chain->geometry().find(plNode(3));
    REQUIRE(box2 != nullptr);
    r.chain->tapCanvas(box2->keyCell.x + box2->keyCell.w / 2, box2->keyCell.y + box2->keyCell.h / 2);
    CHECK_FALSE(r.chain->overlayOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: tocar la celda en el lienzo (HitKind KeyCell) abre la lista",
                 "[ws204][widget][chain][key]")
{
    Rig r;
    const auto* box = r.chain->geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    REQUIRE_FALSE(box->keyCell.empty());
    const int x = box->keyCell.x + box->keyCell.w / 2;
    const int y = box->keyCell.y + box->keyCell.h / 2;
    REQUIRE(r.chain->canvas().hitAt({x, y}).kind == HitKind::KeyCell);
    r.chain->tapCanvas(x, y);
    CHECK(r.chain->overlayOpen());
    CHECK(r.chain->selectedNode() == NodeId{}); // abrir la lista no selecciona el nodo
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: con SHOW la lista se ve atenuada, dice por que y no cambia nada",
                 "[ws204][widget][chain][key][show]")
{
    Rig r;
    REQUIRE(applyKeySource(*r.engine, pl(3), ch(3)) == CommandResult::Ok);
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.chain->refresh();
    auto* cell = r.cell(pl(3));
    REQUIRE(cell != nullptr);
    CHECK(cell->displayText() == "KEY \xE2\x86\x90 3 Bombo"); // se lee, aunque no se cambie
    cell->onClick();
    REQUIRE(r.chain->overlayOpen());
    CHECK(r.chain->choicePanel().message().toStdString() == keyShowReason());
    for (const auto& e : r.chain->overlayEntries())
        CHECK(e.dimmed);
    REQUIRE(r.chain->chooseEntry("key:4"));
    CHECK_FALSE(r.chain->overlayOpen());
    CHECK(r.keySends(pl(3)) == 1);   // sigue el del Bombo
    REQUIRE(r.statuses.size() == 1); // un solo aviso: el motivo
    CHECK(r.statuses.front() == keyShowReason());
    CHECK(r.results.empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws204 widget: una opcion que cerraria un bucle sale atenuada y explica el motivo al tocarla",
                 "[ws204][widget][chain][key]")
{
    // Bombo -> key del Comp bajo (ch3 -> ch2): para un plugin del Bombo, el Bajo cerraría el bucle.
    // Se monta un plugin en el Bombo para probar la lista desde su lado.
    auto session = liveSession();
    session.channels[2].chain = {PluginId{5}};
    session.plugins.push_back(makePlugin(5, "Gate bombo"));
    session.plugins.back().sidechainChannels = 2;
    session.nextId.pl = 6;
    MockEngine engine(session, EditionLimits::unlimited());
    REQUIRE(applyKeySource(engine, pl(3), ch(3)) == CommandResult::Ok); // Bombo -> Bajo
    RackViewOptions options;
    options.animate = false;
    RackView rack(engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(3));
    std::vector<std::string> said;
    chain->onStatus = [&](const juce::String& t, NoticeClass) { said.push_back(t.toStdString()); };
    auto* cell = chain->canvas().keyCellFor(plNode(5));
    REQUIRE(cell != nullptr);
    cell->onClick();
    REQUIRE(chain->overlayOpen());
    const auto bajo = std::find_if(chain->overlayEntries().begin(), chain->overlayEntries().end(),
                                   [](const ChoiceEntry& e) { return e.id == "key:2"; });
    REQUIRE(bajo != chain->overlayEntries().end());
    CHECK(bajo->dimmed);
    REQUIRE(chain->chooseEntry("key:2"));
    REQUIRE(said.size() == 1);
    CHECK(said.front().find("bucle") != std::string::npos);
    int keys = 0;
    for (const auto& c : engine.session().channels)
        for (const auto& s : c.sends)
            keys += s.toSidechain == pl(5) ? 1 : 0;
    CHECK(keys == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: Key desde... esta en el menu del slot del Rack y abre la misma lista",
                 "[ws204][widget][rack][key]")
{
    // Las entradas del menú: sólo en los plugins que admiten key, antes del separador de «Quitar».
    const auto withKey = slotMenuEntries(false, false, true);
    const auto without = slotMenuEntries(false, false, false);
    const auto find = [](const std::vector<SlotMenuEntry>& list)
    { return std::find_if(list.begin(), list.end(), [](const SlotMenuEntry& e) { return e.id == kMenuKeyFrom; }); };
    REQUIRE(find(withKey) != withKey.end());
    CHECK(find(without) == without.end());
    CHECK(find(withKey)->text.toStdString() == "Key desde\xE2\x80\xA6");
    CHECK(withKey.size() == without.size() + 1);
    CHECK(slotMenuEntries(false, true, true).back().id == kMenuRemove);
    const auto locked = slotMenuEntries(false, true, true);
    CHECK(find(locked)->text.toStdString().find("(bloqueado)") != std::string::npos);
    CHECK(find(locked)->dimmed);

    Rig r;
    // El menú de «Comp bajo» (vista previa sin ventana) lleva la entrada; el de «EQ bajo» (sin bus de key), no.
    auto* column = r.rack->column(1);
    REQUIRE(column != nullptr);
    {
        auto preview = column->makeMenuPreview(pl(3), 240);
        REQUIRE(preview != nullptr);
        auto previewWithout = column->makeMenuPreview(pl(4), 240);
        REQUIRE(previewWithout != nullptr);
        CHECK(preview->getHeight() > previewWithout->getHeight()); // una fila más
    }
    // Elegirla en el menú abre el panel con la misma lista que la Cadena.
    REQUIRE(static_cast<bool>(column->onChoice));
    SlotChoice choice;
    choice.action = SlotAction::KeyFrom;
    column->onChoice(pl(3), choice);
    REQUIRE(r.rack->keyMenuOpen());
    auto* panel = r.rack->keyMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(panel->entries().size() == 13);
    CHECK(panel->title().toStdString() == "Key desde: Comp bajo");
    REQUIRE(r.rack->chooseKeyMenuEntry("key:3"));
    CHECK_FALSE(r.rack->keyMenuOpen());
    CHECK(r.keySends(pl(3)) == 1);
    // Ahora la Cadena del canal 2 lo dice en la celda.
    r.chain->refresh();
    REQUIRE(r.cell(pl(3)) != nullptr);
    CHECK(r.cell(pl(3))->displayText() == "KEY \xE2\x86\x90 3 Bombo");
    // Y quitarla desde el Rack con «—».
    column->onChoice(pl(3), choice);
    REQUIRE(r.rack->keyMenuOpen());
    REQUIRE(r.rack->chooseKeyMenuEntry(kKeyNoneId));
    CHECK(r.keySends(pl(3)) == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: con SHOW el menu del Rack abre la lista atenuada y el motivo sale una vez",
                 "[ws204][widget][rack][key][show]")
{
    Rig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.rack->openKeyMenu(pl(3));
    REQUIRE(r.rack->keyMenuOpen());
    auto* panel = r.rack->keyMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(panel->message().toStdString() == keyShowReason());
    for (const auto& e : panel->entries())
        CHECK(e.dimmed);
    REQUIRE(r.rack->chooseKeyMenuEntry("key:3"));
    CHECK(r.keySends(pl(3)) == 0);
    CHECK_FALSE(r.rack->keyMenuOpen());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws204 widget: la ayuda de la celda, el puerto y las opciones existe, es corta y esta enlazada",
                 "[ws204][widget][chain][help][key]")
{
    for (const char* id : {"chain.node-key", "chain.key-port", "chain.key-option", "chain.key-option-off"})
    {
        INFO(id);
        const auto text = helpText(id);
        REQUIRE_FALSE(text.empty());
        CHECK(juce::String::fromUTF8(text.c_str()).length() <= 320);
    }
    Rig r;
    // La celda lleva su ayuda.
    REQUIRE(r.cell(pl(3)) != nullptr);
    CHECK(help::idOf(*r.cell(pl(3))) == "chain.node-key");
    // Con «?», el lienzo explica el puerto key y la celda por punto.
    const auto* box = r.chain->geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    const auto port = r.chain->canvas().helpAt({box->inKeyPoint.x, box->inKeyPoint.y});
    REQUIRE(port.has_value());
    CHECK(port->text.toStdString() == helpText("chain.key-port"));
    const auto cellHelp =
        r.chain->canvas().helpAt({box->keyCell.x + box->keyCell.w / 2, box->keyCell.y + box->keyCell.h / 2});
    REQUIRE(cellHelp.has_value());
    CHECK(cellHelp->text.toStdString() == helpText("chain.node-key"));
    // Las opciones de la lista: cada botón lleva la ayuda de key (la atenuada, la suya).
    REQUIRE(applyKeySource(*r.engine, pl(3), ch(3)) == CommandResult::Ok);
    r.chain->refresh();
    r.cell(pl(3))->onClick();
    REQUIRE(r.chain->overlayOpen());
    auto ids = linkedHelpIds(r.chain->choicePanel());
    int options = 0;
    for (const auto& id : ids)
        options += id == "chain.key-option" ? 1 : 0;
    CHECK(options == 13); // todas las de la lista (sólo hay un botón más, «Cancelar», con su propia ayuda)
    CHECK(std::count(ids.begin(), ids.end(), "chain.choice-cancel") == 1);
    r.chain->closeOverlay();
    // Con SHOW, las opciones atenuadas llevan la ayuda de «no disponible» de la key.
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    r.chain->refresh();
    r.cell(pl(3))->onClick();
    REQUIRE(r.chain->overlayOpen());
    ids = linkedHelpIds(r.chain->choicePanel());
    CHECK(std::count(ids.begin(), ids.end(), "chain.key-option-off") == 13);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws204 widget: un plugin con bus desconocido no tiene celda ni Key desde y se ve como antes",
                 "[ws204][widget][chain][key]")
{
    auto session = liveSession();
    session.plugins[0].sidechainChannels.reset(); // «Comp bajo» nunca cargó: no se sabe si tiene bus de key
    MockEngine engine(session, EditionLimits::unlimited());
    RackViewOptions options;
    options.animate = false;
    RackView rack(engine, options);
    rack.setSize(1366, 768);
    rack.showMode(Mode::Chain);
    auto* chain = rack.chainView();
    REQUIRE(chain != nullptr);
    chain->setChannel(ch(2));
    CHECK(chain->canvas().keyCellFor(plNode(3)) == nullptr);
    const auto* box = chain->geometry().find(plNode(3));
    REQUIRE(box != nullptr);
    CHECK(box->keyCell.empty());
    CHECK_FALSE(box->inKeyZone.empty()); // el puerto key sigue como antes
    const auto parts = nodeParts(*box, false);
    CHECK_FALSE(parts.identity.empty()); // miniatura y línea de estado como antes
    CHECK_FALSE(parts.status.empty());
    // Tocar el puerto key sin conexión armada no abre la lista (comportamiento anterior).
    chain->tapCanvas(box->inKeyPoint.x, box->inKeyPoint.y);
    CHECK_FALSE(chain->overlayOpen());
    // Y el menú del slot del Rack no ofrece «Key desde…».
    const auto* slot = &engine.state().channels[1].slots[0];
    CHECK_FALSE(slot->keyKnown);
    CHECK_FALSE(slot->noSidechain);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws204 widget: los estados no normales de un plugin con celda KEY se leen en la meta y la celda no los tapa",
    "[ws204][widget][chain][key]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        ChainState st;
        st.valid = true;
        st.channel = ch(1);
        st.freeForm = true;
        st.columnCount = 3;
        st.rowCount = 2;
        const auto plug = [](std::uint32_t n, const char* label, int col, int row)
        {
            ChainNodeView v;
            v.id = plNode(n);
            v.kind = ChainNodeKind::Plugin;
            v.plugin = pl(n);
            v.label = label;
            v.column = col;
            v.row = row;
            v.format = "VST3";
            v.sidechainable = true;
            v.keyKnown = true;
            return v;
        };
        auto bypass = plug(1, "Bypass", 0, 0);
        bypass.bypass = true;
        auto loading = plug(2, "Cargando", 1, 0);
        auto failed = plug(3, "Fallido", 2, 0);
        auto missing = plug(4, "Ausente", 0, 1);
        missing.missing = true;
        auto limit = plug(5, "Limite", 1, 1);
        st.nodes = {bypass, loading, failed, missing, limit};

        ChainCanvas canvas;
        canvas.setStyle(Theme(ThemeMode::Dark), density);
        canvas.stateLookup = [&](const ChainNodeView& n) -> CardState
        {
            if (n.plugin == pl(2))
                return CardState::Loading;
            if (n.plugin == pl(3))
                return CardState::Failed;
            if (n.plugin == pl(5))
                return CardState::Inactive;
            return CardState::Active;
        };
        canvas.setState(st);
        canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
        for (const auto& n : st.nodes)
        {
            INFO(n.label);
            const auto* box = canvas.geometry().find(n.id);
            REQUIRE(box != nullptr);
            const auto parts = nodeParts(*box, false);
            REQUIRE_FALSE(parts.key.empty());
            auto* key = canvas.keyCellFor(n.id);
            REQUIRE(key != nullptr);
            CHECK(key->isVisible());
            // La línea de meta (donde se lee el estado) existe, está arriba de la celda y dentro de la celda del
            // nombre.
            REQUIRE_FALSE(parts.meta.empty());
            CHECK(parts.meta.bottom() <= parts.key.y);
            CHECK(parts.meta.x >= parts.name.x);
            CHECK(parts.meta.right() <= parts.name.right());
            CHECK(parts.title.bottom() <= parts.key.y);
            // La celda del bypass (LED + palabra) sigue a la vista y no se solapa con la celda KEY.
            auto* led = canvas.bypassFor(n.id);
            REQUIRE(led != nullptr);
            CHECK_FALSE(led->getBounds().intersects(key->getBounds()));
        }
        // Y el texto de la meta de cada estado no normal existe y cabe en el ancho de su línea de meta.
        const auto check = [&](CardState state, bool missingPlugin, const char* nodeLabel)
        {
            INFO(nodeLabel);
            const auto options = stateCaptionOptions(state, missingPlugin);
            REQUIRE_FALSE(options.empty());
            CHECK(stateCaption(state, missingPlugin) == options.front());
            const auto font = FontRegistry::instance().consoleFont(ConsoleRole::Stat, density);
            const auto node = std::find_if(st.nodes.begin(), st.nodes.end(),
                                           [&](const ChainNodeView& n) { return n.label == nodeLabel; });
            REQUIRE(node != st.nodes.end());
            const auto parts = nodeParts(*canvas.geometry().find(node->id), false);
            // Alguna variante cabe entera en la línea de meta (la vista pinta la primera que cabe).
            const bool fits =
                std::any_of(options.begin(), options.end(), [&](const juce::String& option)
                            { return juce::GlyphArrangement::getStringWidthInt(font, option) <= parts.meta.w; });
            CHECK(fits);
        };
        check(CardState::Loading, false, "Cargando");
        check(CardState::Failed, false, "Fallido");
        check(CardState::Failed, true, "Ausente");
        check(CardState::Inactive, false, "Limite");
        // El bypass lo dice el LED («BYP»), el nombre tachado y el rayado; con la celda KEY visible.
        auto* led = dynamic_cast<ModuleBypassCell*>(canvas.bypassFor(plNode(1)));
        REQUIRE(led != nullptr);
        CHECK(std::string(led->look().label) == "BYP");
    }
}

TEST_CASE_METHOD(JuceFixture, "ws204 widget: la lista abre desplazada para dejar a la vista la opcion actual",
                 "[ws204][widget][chain][key]")
{
    Rig r;
    REQUIRE(applyKeySource(*r.engine, pl(3), ch(13)) == CommandResult::Ok); // «13 Bus FX»: más allá de la novena fila
    r.chain->refresh();
    r.cell(pl(3))->onClick();
    REQUIRE(r.chain->overlayOpen());
    auto& panel = r.chain->choicePanel();
    const auto& entries = panel.entries();
    const auto current = std::find_if(entries.begin(), entries.end(), [](const ChoiceEntry& e) { return e.current; });
    REQUIRE(current != entries.end());
    CHECK(current->id == "key:13");
    const auto index = static_cast<int>(current - entries.begin());
    CHECK(index >= 9);
    // El botón de la opción actual está dentro del área visible del visor.
    WsButton* button = nullptr;
    int seen = 0;
    const std::function<void(juce::Component&)> walk = [&](juce::Component& c)
    {
        if (auto* b = dynamic_cast<WsButton*>(&c); b != nullptr && help::idOf(c) == "chain.key-option")
        {
            if (seen++ == index)
                button = b;
        }
        for (auto* child : c.getChildren())
            walk(*child);
    };
    walk(panel);
    REQUIRE(button != nullptr);
    juce::Viewport* viewport = nullptr;
    for (auto* child : panel.getChildren())
        if (auto* v = dynamic_cast<juce::Viewport*>(child))
            viewport = v;
    REQUIRE(viewport != nullptr);
    const auto visible = viewport->getViewArea();
    CHECK(visible.getY() > 0); // se desplazó
    CHECK(visible.contains(button->getBounds()));
}
