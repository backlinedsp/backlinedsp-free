// WS-301 (j): extracción de los textos de la vista Cadena a claves `app.chain.*`. Lógica pura. Comprueba que (1) toda
// clave que el código del grupo pide existe en `es`; (2) los textos en español no cambian, variante por variante
// (plurales, plantillas con marcadores, con y sin nombre, cada rama); (3) con `qps-ploc` los textos de la lógica del
// grupo salen entre ⟦ ⟧ y ninguno se queda en español. Cada test fija el idioma él mismo y lo devuelve a `es` al
// terminar. Nombres de TEST_CASE sólo ASCII.
#include "ChainTestSupport.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainState.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace chain_test;

namespace
{
/// Devuelve la biblioteca al español al salir del caso, pase lo que pase.
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

constexpr const char* kOpen = "\xE2\x9F\xA6";  // «⟦»
constexpr const char* kClose = "\xE2\x9F\xA7"; // «⟧»

bool wrapped(const std::string& text)
{
    return text.rfind(kOpen, 0) == 0 && text.size() >= 3 && text.compare(text.size() - 3, 3, kClose) == 0;
}

bool hasMarks(const std::string& text)
{
    return text.find(kOpen) != std::string::npos && text.find(kClose) != std::string::npos;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::vector<std::string> texts(const std::vector<ChoiceEntry>& entries)
{
    std::vector<std::string> out;
    for (const auto& e : entries)
        if (!e.separator)
            out.push_back(e.text);
    return out;
}

ChainNodeView node(ChainNodeKind kind, const std::string& label)
{
    ChainNodeView n;
    n.id = makeNodeId(NodeSpace::Host, 7);
    n.kind = kind;
    n.label = label;
    return n;
}

ChainState linear(const std::string& name)
{
    ChainState st;
    st.valid = true;
    st.channel = ch(2);
    st.position = 2;
    st.name = name;
    return st;
}
} // namespace

TEST_CASE("ws301 j toda clave del grupo que el codigo pide existe en es", "[ws301][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex literal(R"re("(app\.(?:chain|rack|shell|topbar|overview)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    int files = 0;
    for (const char* name : {"ChainView", "ChainOutputColumn", "ChainStrip", "ChainTabs", "ChainLogic", "ChainState"})
        for (const auto& dir : {root / "core/ui/src", root / "core/ui/src/rack",
                                root / "core/ui/include/backlinedsp/ui", root / "core/ui/include/backlinedsp/ui/rack"})
            for (const char* ext : {".cpp", ".h"})
            {
                const auto file = dir / (std::string(name) + ext);
                if (!fs::exists(file))
                    continue;
                ++files;
                const auto text = readAll(file);
                for (std::sregex_iterator it(text.begin(), text.end(), literal), end; it != end; ++it)
                    keys.insert((*it)[1].str());
            }
    CHECK(files >= 12);
    CHECK(keys.size() > 150); // lee de verdad las fuentes
    int chainKeys = 0;
    for (const auto& key : keys)
    {
        INFO(key);
        CHECK(i18n::has(key));
        chainKeys += key.rfind("app.chain.", 0) == 0 ? 1 : 0;
    }
    CHECK(chainKeys > 150);
}

TEST_CASE("ws301 j es no cambia: uniones, plurales y plantillas de la Cadena", "[ws301][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));

    CHECK(joinText("a", "b") == "a \xC2\xB7 b");
    // H1 (QA): el resumen del diálogo «Nuevo grupo» de la Cadena es el de siempre («Este canal…», no «El canal…»)
    CHECK(i18n::tr("app.chain.newGroup.summary") ==
          "Este canal sale por el grupo en vez de por su salida; otros canales pueden salir por el mismo.");
    CHECK(i18n::tr("app.rack.newGroup.summary") !=
          i18n::tr("app.chain.newGroup.summary")); // el del Rack sigue siendo el suyo
    CHECK(i18n::tr("app.rack.newGroup.title") == "Nuevo grupo");
    CHECK(i18n::tr("app.rack.newGroup.name") == "Nombre");
    CHECK(i18n::tr("app.rack.newGroup.create") == "Crear");
    CHECK(i18n::tr("app.rack.keyFrom", {{"label", "EQ"}}) == "Key desde: EQ");
    CHECK(i18n::tr("app.rack.toast.pluginAdded") == "Plugin a\xC3\xB1"
                                                    "adido");
    CHECK(i18n::tr("app.rack.strip.fader") == "Fader del canal");
    CHECK(i18n::tr("app.rack.route.current", {{"text", "x"}}) == "x  \xC2\xB7 actual");
    CHECK(i18n::tr("app.shell.mode.chain") == "Cadena");
    CHECK(i18n::tr("app.shell.action.cancel") == "Cancelar");
    CHECK(i18n::tr("app.rack.strip.title", {{"n", 2}, {"name", "Bajo"}}) == "Canal 2: Bajo");
    CHECK(i18n::tr("app.rack.output.title") == "Salida");
    CHECK(i18n::tr("app.rack.fader") == "Fader");
    CHECK(i18n::tr("app.rack.mark.mute") == "M");
    CHECK(i18n::tr("app.rack.mark.bypass") == "B");
    CHECK(i18n::tr("app.rack.drag.replace") == "Reemplazar");
    CHECK(i18n::tr("app.rack.strip.addPlugin") == "A\xC3\xB1"
                                                  "adir plugin");

    // «RECIBE DE · N canal(es)» y las ramas: 0, 1 y n
    CHECK(i18n::tr("app.chain.receives.title", {{"count", 1}}) == "RECIBE DE \xC2\xB7 1 canal");
    CHECK(i18n::tr("app.chain.receives.title", {{"count", 4}}) == "RECIBE DE \xC2\xB7 4 canales");
    CHECK(i18n::tr("app.chain.join.branches", {{"count", 0}}) == "0 ramas");
    CHECK(i18n::tr("app.chain.join.branches", {{"count", 1}}) == "1 rama");
    CHECK(i18n::tr("app.chain.join.branches", {{"count", 3}}) == "3 ramas");
    CHECK(i18n::tr("app.chain.node.sum", {{"count", 1}}) == "\xE2\x8A\x95 1 rama");
    CHECK(i18n::tr("app.chain.node.sum", {{"count", 2}}) == "\xE2\x8A\x95 2 ramas");
    CHECK(i18n::tr("app.chain.node.send", {{"n", 3}}) == "Env\xC3\xADo 3");

    // Avisos de reinicio: el plugin / los n plugins, con y sin nombre
    CHECK(pluginsRestartNotice(1, "Voz") == "El plugin de Voz se reiniciar\xC3\xA1");
    CHECK(pluginsRestartNotice(1, "") == "El plugin de este canal se reiniciar\xC3\xA1");
    CHECK(pluginsRestartNotice(3, "Bajo") == "Los 3 plugins de Bajo se reiniciar\xC3\xA1n");
    CHECK(pluginsRestartNotice(2, "") == "Los 2 plugins de este canal se reiniciar\xC3\xA1n");

    // Menús del nodo: bypass, bloqueado y cada tipo
    ChainNodeView plugin = node(ChainNodeKind::Plugin, "EQ");
    CHECK(texts(nodeMenuEntries(plugin, false, true)) ==
          std::vector<std::string>{"Bypass", "+ Rama en paralelo", "+ Plugin detr\xC3\xA1s", "Quitar plugin"});
    plugin.bypass = true;
    CHECK(texts(nodeMenuEntries(plugin, false, true)).front() == "Quitar bypass");
    CHECK(texts(nodeMenuEntries(plugin, false, false)).front() == "+ Rama en paralelo");
    CHECK(texts(nodeMenuEntries(plugin, true, true)) ==
          std::vector<std::string>{"Quitar bypass", "+ Rama en paralelo  (bloqueado)",
                                   "+ Plugin detr\xC3\xA1s  (bloqueado)", "Quitar plugin  (bloqueado)"});
    ChainNodeView sum = node(ChainNodeKind::Sum, "x");
    sum.inputs = 1;
    CHECK(texts(nodeMenuEntries(sum, false, true)) ==
          std::vector<std::string>{"+ Plugin detr\xC3\xA1s", "Quitar suma"});
    sum.inputs = 2;
    CHECK(texts(nodeMenuEntries(sum, false, true)) == std::vector<std::string>{"+ Plugin detr\xC3\xA1s"});
    CHECK(texts(nodeMenuEntries(node(ChainNodeKind::Send, "x"), false, true)) ==
          std::vector<std::string>{"Quitar env\xC3\xADo"});

    // Tipos de nodo y tomas
    CHECK(kindText(ChainNodeKind::Input) == "ENTRADA");
    CHECK(kindText(ChainNodeKind::External) == "OTRO CANAL");
    CHECK(kindText(ChainNodeKind::Plugin) == "PLUGIN");
    CHECK(kindText(ChainNodeKind::Sum) == "SUMA");
    CHECK(kindText(ChainNodeKind::Send) == "ENV\xC3\x8DO");
    CHECK(kindText(ChainNodeKind::Pre) == "SALIDA");
    CHECK(kindText(ChainNodeKind::Trim) == "FADER");
    CHECK(kindText(ChainNodeKind::Output) == "SALIDA");
    CHECK(tapText(true) == "pre-fader");
    CHECK(tapText(false) == "post-fader");
    CHECK(endOfChannelLabel() == "Fader \xE2\x96\xB8");

    // Estado y meta de un nodo: cada rama y cada separador
    auto st = linear("Bajo");
    ChainNodeView p = node(ChainNodeKind::Plugin, "Comp");
    p.format = "VST3";
    p.latencyMs = 1.3f;
    p.pathLatencyMs = 2.7f;
    p.missing = true;
    p.bypass = true;
    p.badge = "KEY \xE2\x86\x90 1 Voz";
    auto s = nodeStatus(st, p);
    CHECK(s.text == "FALTA \xC2\xB7 BYPASS \xC2\xB7 KEY \xE2\x86\x90 1 Voz");
    p.missing = false;
    p.bypass = false;
    p.badge.clear();
    CHECK(nodeStatus(st, p).text.empty());
    st.latencyFromEngine = true;
    st.pathLatencyKnown = true;
    CHECK(nodeMetaText(st, p) == "VST3 \xC2\xB7 1,3 ms \xC2\xB7 ruta 2,7 ms");
    st.latencyFromEngine = false;
    CHECK(nodeMetaText(st, p) == "VST3 \xC2\xB7 1,3 ms");
    ChainNodeView send = node(ChainNodeKind::Send, "x");
    st.sends.push_back(SendView{send.id, ch(3), PluginId{}, "Bus FX", false, -3.0f, false});
    CHECK(nodeMetaText(st, send) == "ENV\xC3\x8DO \xC2\xB7 post-fader \xC2\xB7 \xE2\x88\x92"
                                    "3,0 dB");
    st.sends[0].mute = true;
    CHECK(nodeStatus(st, send).text == "MUTE");
    ChainNodeView out = node(ChainNodeKind::Output, "x");
    CHECK(nodeMetaText(st, out) == "SALIDA");
    out.badge = "Sal 1-2";
    CHECK(nodeMetaText(st, out) == "SALIDA \xC2\xB7 Sal 1-2");

    // Ramas que se unen y su PDC
    ChainNodeView join = node(ChainNodeKind::Sum, "x");
    join.inputs = 1;
    CHECK(joinCaption(st, join) == "1 rama");
    join.inputs = 2;
    CHECK(joinCaption(st, join) == "2 ramas");
    st.edges.push_back({plNode(1), join.id, InputPort::Main, false, 0.0f, 1.4f});
    CHECK(joinCaption(st, join) == "2 ramas \xC2\xB7 PDC +1,4 ms");

    // Títulos y notas
    CHECK(chainTitle(st) == "2 \xC2\xB7 Bajo");
    CHECK(chainDiagnosticTitle(st) == "ch2 \xC2\xB7 Bajo");
    st.isBus = true;
    CHECK(chainDiagnosticTitle(st) == "Bus ch2 \xC2\xB7 Bajo");
    st.isBus = false;
    CHECK(chainShapeNote(st).empty());
    st.shape = ChannelShape::Parallel;
    st.shapeReason = shapeReasonText(ChannelShape::Parallel);
    CHECK(chainDiagnosticTitle(st) == "ch2 \xC2\xB7 Bajo \xC2\xB7 forma: ramas en paralelo");
    CHECK(chainShapeNote(st) == "Este canal tiene ramas en paralelo: en el Rack se ve resumido y se edita aqu\xC3\xAD");
    CHECK(shapeReasonText(ChannelShape::HostNodes) == "bloques propios (suma o env\xC3\xADo)");
    CHECK(shapeReasonText(ChannelShape::SidechainRouting) == "una key de otro canal");
    CHECK(shapeReasonText(ChannelShape::NotAChain) == "conexiones libres");

    // Latencias: con y sin dato, con calificativo y con PDC
    auto lat = linear("Voz");
    lat.totalLatencyMs = 2.7f;
    CHECK(paLatencyText(lat) == "Hasta la PA 2,7 ms (estimada)");
    lat.latencyFromEngine = true;
    CHECK(paLatencyText(lat) == "Hasta la PA 2,7 ms (motor)");
    CHECK(routeLatencyText(lat, NodeId{}) == "Latencia del canal: 2,7 ms (motor)");
    lat.compensationMs = 1.4f;
    CHECK(routeLatencyText(lat, NodeId{}) == "Latencia del canal: 2,7 ms (motor), PDC +1,4 ms");
    lat.latencyFromEngine = false;
    CHECK(routeLatencyText(lat, NodeId{}) == "Latencia del canal: 2,7 ms (estimada)");
    CHECK(outputLatencyQualifier(lat) == "(estimada)");
    lat.pathLatencyKnown = false;
    lat.totalLatencyMs = 0.0f;
    CHECK(paLatencyText(lat) == "Hasta la PA: sin dato del motor");
    CHECK(routeLatencyText(lat, NodeId{}) == "Latencia del canal: sin dato del motor");
    ChainNodeView lp = node(ChainNodeKind::Plugin, "Comp");
    lp.latencySamples = 64;
    lp.latencyMs = 1.3f;
    lat.nodes.push_back(lp);
    lat.latencyFromEngine = true;
    CHECK(routeLatencyText(lat, lp.id) == "Latencia de Comp: 1,3 ms (motor)");
    ChainNodeView lq = node(ChainNodeKind::Output, "Fader");
    lq.id = makeNodeId(NodeSpace::Host, 9);
    lat.nodes.push_back(lq);
    CHECK(routeLatencyText(lat, lq.id) == "Latencia por ruta: sin dato del motor");
    lat.pathLatencyKnown = true;
    lat.nodes.back().pathLatencyMs = 2.7f;
    CHECK(routeLatencyText(lat, lq.id) == "Ruta hasta Fader: 2,7 ms (motor)");

    // Armado de un cable, con y sin nodo
    auto armed = linear("Voz");
    ChainNodeView src = node(ChainNodeKind::Plugin, "EQ voz");
    armed.nodes.push_back(src);
    CHECK(armedBarText(armed, src.id) == "Conectando desde \xC2\xAB"
                                         "EQ voz\xC2\xBB \xC2\xB7 toca una entrada");
    CHECK(armedText(armed, src.id) == "Conectando desde \xC2\xAB"
                                      "EQ voz\xC2\xBB \xC2\xB7 toca una entrada (Esc o tocar fuera cancela)");
    CHECK(armedBarText(armed, NodeId{}) == "Conectando desde \xC2\xAB"
                                           "salida\xC2\xBB \xC2\xB7 toca una entrada");

    // Tomas de los envíos
    SendTap tap;
    CHECK(sendTapText(armed, tap) == "Final del canal");
    tap.kind = SendTap::Kind::Pre;
    CHECK(sendTapText(armed, tap) == "Final del canal, antes del fader");
    tap.kind = SendTap::Kind::Input;
    CHECK(sendTapText(armed, tap) == "Entrada (seca)");
    tap.kind = SendTap::Kind::Plugin;
    tap.plugin = PluginId{99};
    CHECK(sendTapText(armed, tap) == "Despu\xC3\xA9s de un plugin que ya no est\xC3\xA1");
    armed.nodes.back().plugin = PluginId{4};
    tap.plugin = PluginId{4};
    CHECK(sendTapText(armed, tap) == "Despu\xC3\xA9s de \xC2\xAB"
                                     "EQ voz\xC2\xBB");
    tap.kind = SendTap::Kind::Node;
    CHECK(sendTapText(armed, tap) == "Despu\xC3\xA9s de una suma que ya no est\xC3\xA1");
    SendRow row;
    row.busName = "5 Reverb";
    row.fromName = "1 Voz";
    CHECK(sendTapMenuTitle(row, false) == "Toma del env\xC3\xAD"
                                          "o a 5 Reverb");
    CHECK(sendTapMenuTitle(row, true) == "Toma del env\xC3\xAD"
                                         "o de 1 Voz a 5 Reverb");

    // Avisos del bus de efecto y mensajes sueltos
    CHECK(effectBusButtonText() == "+ Bus de efecto");
    CHECK(effectBusShowReason() == "Con SHOW no se crean buses: el routing est\xC3\xA1 bloqueado");
    CHECK(effectBusCreatedText("Reverb") == "Bus \xC2\xAB"
                                            "Reverb\xC2\xBB creado: sube su fila para enviarle");
    CHECK(sendMissingShowReason() == "Este env\xC3\xAD"
                                     "o a\xC3\xBAn no existe: cr\xC3\xA9"
                                     "alo fuera del SHOW");
    CHECK(sendNeedsFaderNotice() == "Sube el fader para crear el env\xC3\xAD"
                                    "o");
    CHECK(keyShowReason() == "Bloqueado por el modo SHOW: el routing no cambia durante el show");
    CHECK(levelEntryHelpText() == "Escribe un nivel entre \xE2\x88\x92"
                                  "60 y +6 dB (o \xE2\x88\x92\xE2\x88\x9E)");

    // Aviso de latencia al cambiar la salida: una y varias salidas
    std::vector<OutputLatencyChange> changes(1);
    changes[0].ports = {1, 2};
    changes[0].name = "la salida 1-2";
    changes[0].beforeMs = 1.3f;
    changes[0].afterMs = 2.7f;
    const std::string tail =
        ". Los dem\xC3\xA1s canales que salen por ah\xC3\xAD se retrasan o adelantan para seguir alineados.";
    CHECK(routeLatencyWarningText(changes) == "La salida 1-2 pasar\xC3\xA1 de 1,3 a 2,7 ms" + tail);
    changes.push_back(changes[0]);
    changes[1].name = "la salida 3";
    changes[1].beforeMs = 2.0f;
    changes[1].afterMs = 3.5f;
    CHECK(routeLatencyWarningText(changes) ==
          "La salida 1-2 pasar\xC3\xA1 de 1,3 a 2,7 ms; la salida 3 pasar\xC3\xA1 de 2,0 a 3,5 ms" + tail);
    CHECK(routeLatencyWarningText({}).empty());
    CHECK(routeLatencyWarningTitle("Voz") == "\xC2\xBF"
                                             "Cambiar la salida de \xC2\xAB"
                                             "Voz\xC2\xBB?");
    const auto keep = routeLatencyWarningEntries();
    REQUIRE(keep.size() == 2);
    CHECK(keep[0].text == "No cambiar");
    CHECK(keep[1].text == "Cambiar");
}

TEST_CASE("ws301 j es no cambia: sesiones con envios, keys, grupos y buses", "[ws301][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));

    auto engine = makeEngine();
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(3)), true) == CommandResult::Ok);
    REQUIRE(engine->addSend(ch(4), SendTarget::toSidechain(pl(3)), false) == CommandResult::Ok);
    const auto& rack = engine->state();

    // Bus que recibe: título y resumen, con 2 y con 3 canales, y sin ninguno
    auto rx = busReceives(rack, ch(3));
    CHECK(rx.channels == 2);
    CHECK(rx.title == "RECIBE DE \xC2\xB7 2 canales");
    CHECK(rx.summary == "1 Voz 0 \xC2\xB7 2 Bajo 0");
    REQUIRE(engine->addSend(ch(4), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    rx = busReceives(engine->state(), ch(3));
    CHECK(rx.title == "RECIBE DE \xC2\xB7 3 canales");
    CHECK(rx.summary == "1 Voz 0 \xC2\xB7 2 Bajo 0 \xC2\xB7 +1");
    {
        auto lonely = makeEngine();
        const auto none = busReceives(lonely->state(), ch(3));
        CHECK(none.title == "RECIBE DE \xC2\xB7 ning\xC3\xBAn canal");
        CHECK(none.summary == "Toca para enviarle un canal");
        REQUIRE(lonely->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
        CHECK(busReceives(lonely->state(), ch(3)).title == "RECIBE DE \xC2\xB7 1 canal");
    }

    // Keys: destino, origen, insignia, fila del canal y celda «KEY»
    const auto session = engine->session();
    const auto target = sidechainTargetName(session, pl(3));
    CHECK(target == "Key de Comp bajo \xC2\xB7 2 Bajo");
    CHECK(sidechainTargetName(session, pl(99)) == "Key de ?");
    CHECK(sidechainBadge(session, pl(3)) == "KEY \xE2\x86\x90 4 Guitarra");
    const auto rows = channelKeyRows(rack, ch(4));
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].text == "KEY \xE2\x86\x92 Comp bajo \xC2\xB7 2 Bajo");
    const auto width = [](const std::string& text) { return static_cast<int>(text.size()); };
    CHECK(keyCellText({}, 100, width) == "KEY");
    CHECK(keyCellText({"3 Bombo"}, 100, width) == "KEY \xE2\x86\x90 3 Bombo");
    CHECK(keyCellText({"3 Bombo", "4 Caja"}, 100, width) == "KEY \xE2\x86\x90 3 Bombo, 4 Caja");
    // «KEY ← » mide 8 bytes (la flecha ocupa 3): «3 Bombo +1» cabe y la lista entera no
    CHECK(keyCellText({"3 Bombo", "4 Caja"}, 20, width) == "KEY \xE2\x86\x90 3 Bombo +1");
    CHECK(keyCellText({"12 Coros L", "4 Caja"}, 20, width) == "KEY \xE2\x86\x90 12 Cor\xE2\x80\xA6 +1");

    // Opciones de la key: entradas y motivos
    std::vector<KeySourceEntry> entries(2);
    entries[0].text = "1 Voz";
    entries[0].current = true;
    entries[1].text = "Por un cable";
    entries[1].current = true;
    entries[1].cable = true;
    const auto choices = keySourceChoices(entries);
    REQUIRE(choices.size() == 2);
    CHECK(choices[0].text == "1 Voz  \xC2\xB7 actual");
    CHECK(choices[1].text == "Por un cable");

    // Grupos: nombre repetido y miembros
    CHECK(groupNameProblem(rack, "Bajo") == "Ya hay un canal llamado \xC2\xAB"
                                            "Bajo\xC2\xBB: elige otro nombre");
    CHECK(groupMembersText(rack, ch(3)).empty());
}

TEST_CASE("ws301 j qps-ploc: la logica de la Cadena sale entre marcas", "[ws301][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));

    // Textos enteros: cada uno entre ⟦ ⟧
    CHECK(wrapped(i18n::tr("app.chain.join", {{"a", "x"}, {"b", "y"}})));
    CHECK(wrapped(pluginsRestartNotice(1, "Voz")));
    CHECK(wrapped(pluginsRestartNotice(3, "")));
    CHECK(wrapped(kindText(ChainNodeKind::Plugin)));
    CHECK(wrapped(tapText(true)));
    CHECK(wrapped(endOfChannelLabel()));
    CHECK(wrapped(effectBusButtonText()));
    CHECK(wrapped(effectBusShowReason()));
    CHECK(wrapped(effectBusCreatedText("Reverb")));
    CHECK(wrapped(sendMissingShowReason()));
    CHECK(wrapped(sendNeedsFaderNotice()));
    CHECK(wrapped(keyShowReason()));
    CHECK(wrapped(levelEntryHelpText()));
    CHECK(wrapped(routeLatencyWarningTitle("Voz")));
    CHECK(wrapped(shapeReasonText(ChannelShape::Parallel)));
    CHECK(wrapped(shapeReasonText(ChannelShape::HostNodes)));
    CHECK(wrapped(shapeReasonText(ChannelShape::SidechainRouting)));
    CHECK(wrapped(shapeReasonText(ChannelShape::NotAChain)));
    for (const auto& e : routeLatencyWarningEntries())
        CHECK(wrapped(e.text));

    // Los menús del nodo: ningún texto en español
    ChainNodeView plugin = node(ChainNodeKind::Plugin, "EQ");
    for (const auto& text : texts(nodeMenuEntries(plugin, false, true)))
        CHECK(wrapped(text));
    for (const auto& text : texts(nodeMenuEntries(plugin, true, true)))
        CHECK(hasMarks(text));
    plugin.bypass = true;
    CHECK(wrapped(texts(nodeMenuEntries(plugin, false, true)).front()));

    // Frases con marcadores: las partes traducidas salen marcadas y el dato del usuario, tal cual
    auto st = linear("Bajo");
    CHECK(chainDiagnosticTitle(st) == "ch2 \xC2\xB7 Bajo"); // informe de diagnóstico: sólo español (ADR-0019 §11)
    st.shape = ChannelShape::Parallel;
    st.shapeReason = shapeReasonText(ChannelShape::Parallel);
    CHECK(hasMarks(chainShapeNote(st)));
    CHECK(chainShapeNote(st).find("Bajo") == std::string::npos);
    CHECK(chainDiagnosticTitle(st).rfind("ch2 \xC2\xB7 Bajo \xC2\xB7 forma: ", 0) == 0);
    st.totalLatencyMs = 2.7f;
    CHECK(hasMarks(paLatencyText(st)));
    CHECK(hasMarks(routeLatencyText(st, NodeId{})));
    st.pathLatencyKnown = false;
    st.totalLatencyMs = 0.0f;
    CHECK(wrapped(paLatencyText(st)));
    CHECK(wrapped(routeLatencyText(st, NodeId{})));

    // La Cadena de un bus sin envíos y con ellos
    auto engine = makeEngine();
    const auto none = busReceives(engine->state(), ch(3));
    CHECK(wrapped(none.title));
    CHECK(wrapped(none.summary));
    REQUIRE(engine->addSend(ch(1), SendTarget::toBus(ch(3)), false) == CommandResult::Ok);
    CHECK(wrapped(busReceives(engine->state(), ch(3)).title));

    // Los títulos de las tomas
    SendRow row;
    row.busName = "5 Reverb";
    row.fromName = "1 Voz";
    CHECK(wrapped(sendTapMenuTitle(row, true)));
    CHECK(wrapped(sendTapMenuTitle(row, false)));
    CHECK(wrapped(sendTapText(st, SendTap{})));

    // La celda «Va a», la meta y el estado se entregan por piezas: marcadas, sin trocear texto traducido
    CHECK(wrapped(routeCellText(st)));
    CHECK(routeCellValue(st) == "\xE2\x80\x94");
    ChainNodeView plugin2 = node(ChainNodeKind::Plugin, "Comp");
    plugin2.format = "VST3";
    const auto meta = nodeMeta(st, plugin2);
    CHECK(hasMarks(meta.full));
    CHECK(hasMarks(meta.detail));
    st.pathLatencyKnown = true;
    st.totalLatencyMs = 2.7f;
    CHECK(hasMarks(outputLatencyWithQualifier(st)));
}

TEST_CASE("ws301 j ronda 2 es no cambia: meta, estado y latencia por piezas", "[ws301][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    auto st = linear("Bajo");
    st.latencyFromEngine = true;
    st.pathLatencyKnown = true;

    // Plugin con y sin formato, con y sin ruta del motor
    ChainNodeView p = node(ChainNodeKind::Plugin, "Comp");
    p.format = "VST3";
    p.latencyMs = 1.3f;
    p.pathLatencyMs = 2.7f;
    auto m = nodeMeta(st, p);
    CHECK(m.full == "VST3 \xC2\xB7 1,3 ms \xC2\xB7 ruta 2,7 ms");
    CHECK(m.withoutRoute == "VST3 \xC2\xB7 1,3 ms");
    CHECK(m.withoutUnit == "VST3 \xC2\xB7 1,3");
    CHECK(m.detail == m.full);
    p.format.clear();
    m = nodeMeta(st, p);
    CHECK(m.full == "PLUGIN \xC2\xB7 1,3 ms \xC2\xB7 ruta 2,7 ms");
    CHECK(m.detail == "1,3 ms \xC2\xB7 ruta 2,7 ms");
    st.latencyFromEngine = false;
    m = nodeMeta(st, p);
    CHECK(m.full == "PLUGIN \xC2\xB7 1,3 ms");
    CHECK(m.detail == "1,3 ms");
    CHECK(m.full == nodeMetaText(st, p));

    // Envío, puertos y tipos sin meta propia
    ChainNodeView send = node(ChainNodeKind::Send, "x");
    CHECK(nodeMeta(st, send).full == "ENV\xC3\x8DO");
    CHECK(nodeMeta(st, send).detail.empty());
    st.sends.push_back(SendView{send.id, ch(3), PluginId{}, "Bus FX", true, 0.0f, false});
    m = nodeMeta(st, send);
    CHECK(m.full == "ENV\xC3\x8DO \xC2\xB7 pre-fader \xC2\xB7 +0,0 dB");
    CHECK(m.detail == "pre-fader \xC2\xB7 +0,0 dB");
    ChainNodeView out = node(ChainNodeKind::Output, "x");
    out.badge = "Sal 1-2";
    CHECK(nodeMeta(st, out).full == "SALIDA \xC2\xB7 Sal 1-2");
    CHECK(nodeMeta(st, out).detail == "Sal 1-2");
    out.badge.clear();
    CHECK(nodeMeta(st, out).detail.empty());
    CHECK(nodeMeta(st, node(ChainNodeKind::Sum, "x")).detail.empty());

    // Estado: `detail` deja fuera BYPASS y FALTA, pero no la key ni MUTE
    ChainNodeView q = node(ChainNodeKind::Plugin, "Comp");
    q.missing = true;
    q.bypass = true;
    q.badge = "KEY \xE2\x86\x90 1 Voz";
    auto s = nodeStatus(st, q);
    CHECK(s.text == "FALTA \xC2\xB7 BYPASS \xC2\xB7 KEY \xE2\x86\x90 1 Voz");
    CHECK(s.detail == "KEY \xE2\x86\x90 1 Voz");
    q.badge.clear();
    CHECK(nodeStatus(st, q).detail.empty());
    st.sends[0].mute = true;
    CHECK(nodeStatus(st, send).detail == "MUTE");

    // Celda «Va a» y latencia con calificativo
    CHECK(routeCellText(st) == "Va a: \xE2\x80\x94");
    ChainNodeView pre = node(ChainNodeKind::Pre, "x");
    pre.badge = "Sal 1-2";
    st.nodes.push_back(pre);
    CHECK(routeCellValue(st) == "Sal 1-2");
    CHECK(routeCellText(st) == "Va a: Sal 1-2");
    st.totalLatencyMs = 2.7f;
    CHECK(outputLatencyWithQualifier(st) == "2,7 ms (estimada)");
    st.latencyFromEngine = true;
    CHECK(outputLatencyWithQualifier(st) == "2,7 ms (motor)");
    st.pathLatencyKnown = false;
    st.latencyFromEngine = false;
    CHECK(outputLatencyWithQualifier(st) == "2,7 ms (motor)");
    CHECK(outputLatencyWithQualifier(linear("x")).empty() == (outputLatencyCaption(linear("x")).empty()));

    // Nombre de la salida física en el aviso de latencia: «la salida 1-2» sin cortar «Sal 1-2»
    i18n::setLanguage("qps-ploc");
    const auto warn = i18n::tr("app.chain.routeLatency.output", {{"ports", "1-2"}});
    CHECK(wrapped(warn));
    CHECK(warn.find("1-2") != std::string::npos);
}

TEST_CASE("ws301 j los estados y notas de los nodos con qps-ploc no dejan espanol", "[ws301][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    auto st = linear("Voz");
    ChainNodeView p = node(ChainNodeKind::Plugin, "Comp");
    p.missing = true;
    p.bypass = true;
    const auto status = nodeStatus(st, p).text;
    CHECK(hasMarks(status));
    CHECK(status.find("FALTA") == std::string::npos);
    CHECK(status.find("BYPASS") == std::string::npos);
    ChainNodeView send = node(ChainNodeKind::Send, "x");
    st.sends.push_back(SendView{send.id, ch(3), PluginId{}, "Bus FX", false, -3.0f, true});
    CHECK(nodeStatus(st, send).text.find("MUTE") == std::string::npos);
    CHECK(hasMarks(nodeStatus(st, send).text));
    CHECK(hasMarks(nodeMetaText(st, send)));
}
