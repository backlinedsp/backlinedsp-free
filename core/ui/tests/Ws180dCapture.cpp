// WS-180 (d): capturas de la vista Cadena «Consola» SIN ventana: monta RackView fuera del escritorio y guarda PNG con
// createComponentSnapshot. No roba el primer plano ni abre ningun dispositivo de audio. No forma parte de ctest; se
// lanza a mano. Sirve igual contra el codigo anterior (capturas «antes») que
// contra el nuevo («despues»): la lamina de estados de nodo usa el gancho `stateLookup` y sólo se compila con
// WS180D_AFTER.
//
// Uso: backlinedsp-ws180d-capture <directorio-de-salida> [--only=<subcadena>] [--walk]
//   --walk: sólo el recorrido de uso (08-funcionamiento): toques por los manejadores, lo observado por la salida
//   estándar

#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/RackView.h"

#include <iostream>

using namespace chain_test;

namespace
{
SessionModel demoSession()
{
    auto s = makeSession();
    s.name = "Directo sala A";
    s.channels[0].name = "Voz principal";
    s.channels[0].color = "#4C8DFF";
    s.channels[1].name = "Bajo DI";
    s.channels[1].color = "#3DDC84";
    s.channels[2].name = "Bus FX";
    s.channels[2].color = "#F59E42";
    s.channels[3].name = "Guitarra";
    s.channels[3].color = "#E06AA8";
    s.plugins[0].label = "EQ voz";
    s.plugins[1].label = "Din\xC3\xA1mica voz";
    s.plugins[2].label = "Comp bajo";
    s.plugins[3].label = "EQ bajo";
    s.plugins[4].label = "Reverb sala";
    return s;
}

/// Paralelo con suma propia en ch2 (Comp bajo y EQ bajo en ramas, unidas por una Suma) y el EQ en bypass.
void buildParallelSum(MockEngine& e)
{
    e.disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
    e.connect(ch(2), epIn(), epPlugin(4), InputPort::Main);
    e.addSumNode(ch(2));
    std::uint32_t sum = 0;
    for (const auto& n : e.chainState(ch(2)).nodes)
        if (n.kind == ChainNodeKind::Sum)
            sum = nodeNumber(n.id);
    e.disconnect(ch(2), epPlugin(4), epPre(), InputPort::Main);
    e.disconnect(ch(2), epPlugin(3), epPre(), InputPort::Main);
    e.connect(ch(2), epPlugin(3), epNode(sum), InputPort::Main);
    e.connect(ch(2), epPlugin(4), epNode(sum), InputPort::Main);
    e.connect(ch(2), epNode(sum), epPre(), InputPort::Main);
    e.setBypass(pl(4), true);
}

/// Envios de ch1 a un bus y a la key de Comp bajo; ch2 con la entrada de ch1 como key (paralelo).
void buildSendsAndKey(MockEngine& e)
{
    e.disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
    e.connect(ch(2), epIn(), epPlugin(4), InputPort::Main);
    e.connect(ch(2), epPlugin(3), epPre(), InputPort::Main);
    e.connect(ch(2), epOther(1), epPlugin(3), InputPort::Sidechain);
    e.addSend(ch(1), SendTarget::toBus(ch(3)), false);
    e.addSend(ch(1), SendTarget::toSidechain(pl(3)), false);
    e.addSend(ch(2), SendTarget::toBus(ch(3)), true);
    const auto sends = e.chainState(ch(1)).sends;
    if (!sends.empty())
        e.setSendLevel(ch(1), sends.front().id, -6.0f, false);
}

void save(juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}

struct Rig
{
    Rig(Density d, ThemeMode t, int w, int h, void (*build)(MockEngine&)) : density(d), theme(t)
    {
        engine = std::make_unique<MockEngine>(demoSession(), EditionLimits::unlimited());
        if (build != nullptr)
            build(*engine);
        RackViewOptions options;
        options.density = d;
        options.theme = t;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(w, h);
    }
    ChainView& chain() const
    {
        return *rack->chainView();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    Density density;
    ThemeMode theme;
};

struct Size
{
    int w, h;
};

juce::String tagOf(Density d, Size s, ThemeMode t)
{
    return juce::String(d == Density::Touch ? "touch" : "normal") + "-" + juce::String(s.w) + "x" + juce::String(s.h) +
           (t == ThemeMode::Dark ? "-dark" : "-light");
}

#if defined(WS180D_AFTER)
/// Lamina de estados del nodo de plugin y de los nodos que no son plugins (sin RackView: sólo el lienzo).
void stateSheet(Density d, ThemeMode t, const juce::File& file)
{
    ChainState st;
    st.valid = true;
    st.channel = ch(1);
    st.position = 1;
    st.name = "Estados";
    st.freeForm = true;
    const auto plug = [&](std::uint32_t n, const char* label, int col, int row, const char* fmt, PluginFamily fam)
    {
        ChainNodeView v;
        v.id = plNode(n);
        v.kind = ChainNodeKind::Plugin;
        v.label = label;
        v.plugin = pl(n);
        v.column = col;
        v.row = row;
        v.format = fmt;
        v.family = fam;
        v.latencyMs = 1.3f;
        v.sidechainable = false;
        return v;
    };
    auto active = plug(1, "EQ voz", 1, 0, "VST3", PluginFamily::EqFilter);
    auto bypass = plug(2, "De-esser", 1, 1, "VST3", PluginFamily::Dynamics);
    bypass.bypass = true;
    auto missing = plug(3, "Plugin ausente", 1, 2, "VST3", PluginFamily::Other);
    missing.missing = true;
    auto open = plug(4, "Reverb plate", 2, 0, "CLAP", PluginFamily::Reverb);
    auto over = plug(5, "Delay tape", 2, 1, "VST3", PluginFamily::DelayMod);
    auto hidden = plug(6, "Compresor", 2, 2, "VST3", PluginFamily::Dynamics);
    auto sc = plug(7, "Comp bajo", 3, 0, "VST3", PluginFamily::Dynamics);
    sc.sidechainable = true;
    sc.badge = "SC <- ch2";
    auto loading = plug(8, "Cargando", 3, 1, "VST3", PluginFamily::Other);
    auto failed = plug(9, "Fallido", 3, 2, "VST3", PluginFamily::Other);
    auto limit = plug(10, "Limite Free", 3, 3, "VST3", PluginFamily::Other);
    auto noEditor = plug(11, "Sin editor", 2, 3, "VST3", PluginFamily::Other);
    auto selected = plug(12, "Seleccionado", 1, 3, "VST3", PluginFamily::EqFilter);
    ChainNodeView in;
    in.id = inNode(1);
    in.kind = ChainNodeKind::Input;
    in.label = "Ent 1";
    in.column = 0;
    in.row = 0;
    ChainNodeView sum;
    sum.id = makeNodeId(NodeSpace::Host, 1);
    sum.kind = ChainNodeKind::Sum;
    sum.label = "Suma";
    sum.column = 0;
    sum.row = 1;
    ChainNodeView send;
    send.id = makeNodeId(NodeSpace::Host, 2);
    send.kind = ChainNodeKind::Send;
    send.label = "Bus FX";
    send.column = 0;
    send.row = 2;
    ChainNodeView out;
    out.id = outNode(1);
    out.kind = ChainNodeKind::Output;
    out.label = "Sal 1";
    out.column = 0;
    out.row = 3;
    st.nodes = {in,   sum,    send,     out,      active, bypass,  missing, open,
                over, hidden, noEditor, selected, sc,     loading, failed,  limit};
    SendView sv;
    sv.id = send.id;
    sv.toBus = ch(3);
    sv.destination = "Bus FX";
    sv.gainDb = -6.0f;
    st.sends = {sv};
    st.columnCount = 4;
    st.rowCount = 4;
    ChainEdgeView e1{in.id, active.id, InputPort::Main, false, 0.f, 0.f};
    ChainEdgeView e2{active.id, bypass.id, InputPort::Main, false, 0.f, 0.f};
    ChainEdgeView e3{open.id, sc.id, InputPort::Sidechain, false, 0.f, 0.f};
    ChainEdgeView e4{bypass.id, over.id, InputPort::Main, true, 0.f, 0.f};
    st.edges = {e1, e2, e3, e4};

    ChainCanvas canvas;
    canvas.setStyle(Theme(t), d);
    FloatingSet floating;
    floating.open(pl(4));
    floating.open(pl(5));
    floating.setPanicOver(pl(5), true);
    floating.open(pl(6));
    floating.setPanicHidden(pl(6), true);
    canvas.setFloating(&floating);
    canvas.editorLookup = [](const ChainNodeView& n) -> EditorKnowledge
    {
        if (n.plugin == pl(11))
            return {true, false};
        return {true, true};
    };
    canvas.stateLookup = [](const ChainNodeView& n) -> CardState
    {
        if (n.plugin == pl(8))
            return CardState::Loading;
        if (n.plugin == pl(9))
            return CardState::Failed;
        if (n.plugin == pl(10))
            return CardState::Inactive;
        return CardState::Active;
    };
    canvas.setState(st);
    canvas.setSelection(selected.id, -1);
    canvas.setSize(canvas.contentWidth(), canvas.contentHeight());
    save(canvas, file);
}
#endif

#if defined(WS180D_AFTER)
/// Recorrido de uso de la Cadena con los mismos manejadores que un toque real (sin entrada del sistema). Imprime lo que
/// se observa tras cada paso y guarda una captura (`08-NN-*.png`).
void walk(Density d, const juce::File& out)
{
    const auto word = [](ChainView& v, NodeId n)
    {
        auto* cell = dynamic_cast<ModuleBypassCell*>(v.canvas().bypassFor(n));
        return cell != nullptr ? std::string(cell->look().label) : std::string("-");
    };
    const auto say = [&](const std::string& text) { std::cout << text << "\n"; };
    Rig r(d, ThemeMode::Dark, 1366, 768, nullptr);
    r.rack->floatingEditors().setAreasOverride({{0, 0, 1920, 1040}});
    r.rack->floatingEditors().setDisplayOverride(0);
    r.engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main); // Comp bajo y EQ bajo quedan sueltos
    r.rack->runAction("view:chain:ch2");
    auto& v = r.chain();
    auto& canvas = v.canvas();
    std::string lastStatus;
    const auto previousStatus = v.onStatus;
    v.onStatus = [&](const juce::String& text, NoticeClass cls)
    {
        lastStatus = text.toStdString();
        if (previousStatus)
            previousStatus(text, cls);
    };
    const juce::String tag = d == Density::Touch ? "touch" : "normal";
    int step = 0;
    const auto shot = [&](const char* name)
    {
        save(*r.rack,
             out.getChildFile("08-" + juce::String(++step).paddedLeft('0', 2) + "-" + name + "-" + tag + ".png"));
    };
    const auto a = plNode(3);
    const auto b = plNode(4);
    say(std::string("== Recorrido de la Cadena, densidad ") + (d == Density::Touch ? "Tactil" : "Normal") + " ==");
    say("1. Canal 2 en la Cadena. Comp bajo: LED '" + word(v, a) + "', EQ bajo: LED '" + word(v, b) + "'");
    {
        const auto* box = canvas.geometry().find(a);
        const auto pa = nodeParts(*box, false);
        say("   Medidas del nodo Comp bajo: nodo " + std::to_string(box->rect.w) + "x" + std::to_string(box->rect.h) +
            ", celda ON/BYP " + std::to_string(pa.bypass.w) + "x" + std::to_string(pa.bypass.h) + ", nombre " +
            std::to_string(pa.name.w) + " px, ojo " + std::to_string(pa.eye.w) + "x" + std::to_string(pa.eye.h) +
            ", puerto de " + std::to_string(2 * portRadius(d)) + " px");
    }
    shot("inicio");

    const auto name = nodeParts(*canvas.geometry().find(a), false).name;
    v.tapCanvas(name.x + name.w / 2, name.y + name.h / 2);
    say("2. Toque en el nombre de Comp bajo: seleccionado=" +
        std::string(v.selectedNode() == a ? "Comp bajo" : "otro") +
        ", panel lateral visible=" + (v.sidePanelVisible() ? "si" : "no"));
    shot("seleccion-por-nombre");

    canvas.bypassFor(a)->onClick();
    say("3. Toque en ON de Comp bajo: bypass del motor=" +
        std::string(r.engine->session().plugins[2].bypass ? "si" : "no") + ", LED '" + word(v, a) +
        "', seleccion sin cambio=" + (v.selectedNode() == a ? "si" : "no"));
    shot("bypass-activado");
    canvas.bypassFor(a)->onClick();
    say("4. Otro toque: bypass=" + std::string(r.engine->session().plugins[2].bypass ? "si" : "no") + ", LED '" +
        word(v, a) + "'");

    const auto menu = canvas.geometry().find(a)->menuButton;
    v.tapCanvas(menu.x + menu.w / 2, menu.y + menu.h / 2);
    std::string ids;
    for (const auto& e : v.overlayEntries())
        ids += (e.separator ? "" : e.id + " ");
    say("5. Toque en los tres puntos: menu abierto=" + std::string(v.overlayOpen() ? "si" : "no") +
        ", entradas: " + ids);
    shot("menu-del-nodo");
    v.chooseEntry("bypass");
    say("6. Entrada Bypass del menu: bypass=" + std::string(r.engine->session().plugins[2].bypass ? "si" : "no") +
        ", LED '" + word(v, a) + "'");
    v.toggleBypass(a);

    const auto out3 = canvas.geometry().find(a)->outPoint;
    v.tapCanvas(out3.x, out3.y);
    say("7. Toque en la salida de Comp bajo: armada=" + std::string(v.connecting() ? "si" : "no"));
    shot("salida-armada");
    const auto in4 = canvas.geometry().find(b)->inMainPoint;
    const auto edgesBefore = v.state().edges.size();
    const auto edgesText = [](ChainView& view)
    {
        std::string text;
        for (const auto& e : view.state().edges)
        {
            const auto* from = view.state().findNode(e.from);
            const auto* to = view.state().findNode(e.to);
            text += (from != nullptr ? from->label : std::string("?")) +
                    (e.port == InputPort::Sidechain ? " =key=> " : " -> ") +
                    (to != nullptr ? to->label : std::string("?")) + "; ";
        }
        return text;
    };
    const auto cablesAntes = edgesText(v);
    v.tapCanvas(in4.x, in4.y);
    say("8. Toque en la entrada de EQ bajo: cables " + std::to_string(edgesBefore) + " -> " +
        std::to_string(v.state().edges.size()) + ", armada=" + (v.connecting() ? "si" : "no") + ", ultimo aviso: '" +
        lastStatus + "'");
    say("   antes:   " + cablesAntes);
    say("   despues: " + edgesText(v));
    shot("cable-creado");

    for (std::size_t i = 0; i < v.state().edges.size(); ++i)
        if (v.state().edges[i].from == a && v.state().edges[i].to == b)
        {
            const auto& e = v.state().edges[i];
            const auto mid = bezierAt(edgeCurve(edgeStart(canvas.geometry(), e), edgeEnd(canvas.geometry(), e)), 0.5);
            v.tapCanvas(mid.x, mid.y);
            say("9. Toque sobre el cable nuevo: cable seleccionado=" +
                std::string(v.selectedEdge() == static_cast<int>(i) ? "si" : "no") +
                ", panel lateral visible=" + (v.sidePanelVisible() ? "si" : "no"));
            shot("cable-seleccionado");
        }

    auto* eye = canvas.eyeFor(a);
    if (eye != nullptr)
    {
        eye->onClick();
        say("10. Toque en el ojo de Comp bajo: ventanas flotantes=" + std::to_string(r.rack->floatingCount()) +
            ", seleccion sin cambio (cable)=" + (v.selectedEdge() >= 0 ? "si" : "no") +
            ", ojo encendido=" + (canvas.eyeFor(a)->isToggled() ? "si" : "no"));
        shot("ojo-abierto");
        canvas.eyeFor(a)->onClick();
        say("11. Otro toque en el ojo: ventanas flotantes=" + std::to_string(r.rack->floatingCount()));
    }

    r.engine->setShowMode(true);
    v.refresh();
    canvas.bypassFor(b)->onClick();
    say("12. Con SHOW activo, toque en ON de EQ bajo: bypass del motor=" +
        std::string(r.engine->session().plugins[3].bypass ? "si" : "no") + " (sigue operativo, como el menu)");
    shot("show-bypass");
    const auto before = v.state().edges.size();
    v.tapCanvas(out3.x, out3.y);
    say("13. Con SHOW, toque en una salida: armada=" + std::string(v.connecting() ? "si" : "no") +
        " (bloqueado), cables " + std::to_string(before) + " -> " + std::to_string(v.state().edges.size()));

    // Conexion armada: ON/BYP y el ojo no actuan, valen como el cuerpo (conecta o cancela y selecciona)
    r.engine->setShowMode(false);
    v.refresh();
    r.engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
    v.refresh();
    const bool bypassB = r.engine->session().plugins[3].bypass;
    v.tapCanvas(canvas.geometry().find(a)->outPoint.x, canvas.geometry().find(a)->outPoint.y);
    shot("armada-antes-de-tocar-onbyp");
    const auto armedCables = v.state().edges.size();
    canvas.bypassFor(b)->onClick();
    say("14. Armada desde Comp bajo, toque en ON/BYP de EQ bajo: bypass de EQ bajo " +
        std::string(bypassB ? "si" : "no") + " -> " + (r.engine->session().plugins[3].bypass ? "si" : "no") +
        " (no cambia), armada=" + (v.connecting() ? "si" : "no") + ", cables " + std::to_string(armedCables) + " -> " +
        std::to_string(v.state().edges.size()) + " (conecta como el cuerpo)");
    shot("conectado-por-onbyp");
    v.tapCanvas(canvas.geometry().find(a)->outPoint.x, canvas.geometry().find(a)->outPoint.y);
    const auto windowsBefore = r.rack->floatingCount();
    canvas.eyeFor(a)->onClick();
    say("15. Armada, toque en el ojo de Comp bajo (el propio origen): ventanas " + std::to_string(windowsBefore) +
        " -> " + std::to_string(r.rack->floatingCount()) + " (no abre), armada=" + (v.connecting() ? "si" : "no") +
        ", seleccionado=" + (v.selectedNode() == a ? "Comp bajo" : "otro"));
}
#endif
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws180d-capture <directorio> [--only=<subcadena>]\n";
        return 2;
    }
    const juce::File out(argv[1]);
    juce::String only;
    bool doWalk = false;
    for (int i = 2; i < argc; ++i)
    {
        if (juce::String(argv[i]).startsWith("--only="))
            only = juce::String(argv[i]).fromFirstOccurrenceOf("=", false, false);
        if (juce::String(argv[i]) == "--walk")
            doWalk = true;
    }
#if defined(WS180D_AFTER)
    if (doWalk) // sólo el recorrido de uso (08-funcionamiento)
    {
        for (const Density d : {Density::Normal, Density::Touch})
            walk(d, out);
        return 0;
    }
#else
    (void)doWalk;
#endif
    const auto want = [&](const juce::String& name) { return only.isEmpty() || name.contains(only); };
    const auto file = [&](const juce::String& name) { return out.getChildFile(name + ".png"); };

    const Size sizes[] = {{1366, 768}, {1920, 1080}};
    for (const Density d : {Density::Normal, Density::Touch})
        for (const auto s : sizes)
            for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
            {
                const auto tag = tagOf(d, s, t);
                if (want("lineal"))
                {
                    Rig r(d, t, s.w, s.h, nullptr);
                    r.rack->runAction("view:chain:ch1");
                    save(*r.rack, file("cadena-lineal-" + tag));
                }
                if (want("paralelo"))
                {
                    Rig r(d, t, s.w, s.h, buildParallelSum);
                    r.rack->runAction("view:chain:ch2");
                    save(*r.rack, file("cadena-paralelo-suma-" + tag));
                }
                if (want("envio"))
                {
                    Rig r(d, t, s.w, s.h, buildSendsAndKey);
                    r.rack->runAction("view:chain:ch1");
                    save(*r.rack, file("cadena-envio-" + tag));
                    r.rack->runAction("view:chain:ch2");
                    save(*r.rack, file("cadena-sidechain-" + tag));
                }
            }

    // Nodo seleccionado y salida armada (el «cable en arrastre»: la conexion es en dos toques), 1366x768.
    for (const Density d : {Density::Normal, Density::Touch})
        for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
        {
            const auto tag = tagOf(d, sizes[0], t);
            if (want("seleccion"))
            {
                Rig r(d, t, 1366, 768, buildSendsAndKey);
                r.rack->runAction("view:chain:ch2");
                r.chain().selectNode(plNode(3));
                save(*r.rack, file("cadena-seleccion-" + tag));
            }
            if (want("bypass-seleccionado"))
            {
                Rig r(d, t, 1366, 768, buildParallelSum);
                r.rack->runAction("view:chain:ch2");
                auto& view = r.chain();
                for (std::size_t i = 0; i < view.state().edges.size(); ++i)
                    if (view.state().edges[i].to == plNode(4) && view.state().edges[i].port == InputPort::Main)
                        view.selectEdge(static_cast<int>(i));
                save(*r.rack, file("cadena-cable-bypass-seleccionado-" + tag));
            }
            if (want("armada"))
            {
                Rig r(d, t, 1366, 768, nullptr);
                r.engine->disconnect(ch(2), epPlugin(3), epPlugin(4), InputPort::Main);
                r.rack->runAction("view:chain:ch2");
                r.rack->runAction("chain:out:pl3");
                save(*r.rack, file("cadena-armada-" + tag));
            }
        }
#if defined(WS180D_AFTER)
    if (want("estados"))
        for (const Density d : {Density::Normal, Density::Touch})
            for (const ThemeMode t : {ThemeMode::Dark, ThemeMode::Light})
                stateSheet(d, t, file("lamina-estados-" + tagOf(d, sizes[0], t)));
#endif
    return 0;
}
