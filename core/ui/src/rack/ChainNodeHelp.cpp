#include "backlinedsp/ui/rack/ChainNodeHelp.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
std::vector<NodeHelp> buildAll()
{
    std::vector<NodeHelp> v;
    // Primero lo que de verdad es un nodo del lienzo; al final lo que vive en la columna «Salida y envíos» (WS-163 b).
    v.push_back({HelpTopic::Input, "Entrada",
                 "Por aquí entra la señal del canal; «Ent 2 ▾» elige qué entrada de la interfaz.",
                 "Toca «Ent 2 ▾» para elegir otra entrada. Si cambia de mono a estéreo, avisa de que los plugins se "
                 "reiniciarán. De aquí salen los cables hacia el primer plugin o las ramas.",
                 "[Ent 2 ▾] -> plugin -> ..."});
    v.push_back({HelpTopic::Plugin, "Plugin",
                 "Un plugin de la cadena: la señal entra por un lado y sale procesada por el otro.",
                 "Es un módulo como el del Rack: «Abrir» enseña su pantalla y los tres puntos abren su menú. Si admite "
                 "sidechain tiene una celda «KEY»: tócala y elige de qué canal viene la señal que debe vigilar.",
                 "[Entrada] -> [Plugin] -> [Plugin]"});
    v.push_back(
        {HelpTopic::Sum, "Unión ⊕", "Junta varias ramas en una sola señal; se crea y se quita sola.",
         "Aparece al poner un plugin en paralelo («⋯ → + Rama en paralelo»): es un punto ⊕ que suma sus cables y dice "
         "«N ramas». Al quitar una rama, la unión se deshace sola cuando queda una.",
         "     +-> [Plugin A] -+\n[In]--+                +--(⊕ 2 ramas)--> ...\n     +-> [Plugin B] -+"});
    v.push_back(
        {HelpTopic::Sidechain, "Sidechain",
         "Lleva una señal a la entrada de detección (key) de un plugin, p. ej. de un compresor.",
         "Así un compresor reacciona a otro canal y no a su propia señal. Se elige en el propio plugin: toca su celda "
         "«KEY» y elige «Key desde: 3 Bombo». El plugin muestra «KEY ← 3 Bombo».",
         "[Canal 2] --(key)--> [Compresor] <-- [Canal 3]"});
    v.push_back(
        {HelpTopic::Pre, "Salida",
         "Aquí acaba lo de dentro del canal: junta las ramas, sigue al fader y elige la salida.",
         "Aquí se juntan las ramas (lo marca un ⊕). Es un selector: tócalo para elegir la salida del canal. Los "
         "envíos pre-fader toman la señal aquí; el fader y los envíos, en la columna de la derecha.",
         "... -> (⊕) -> [Fader ▸] | columna «Salida y envíos»"});
    v.push_back(
        {HelpTopic::Bus, "Bus", "Canal de mezcla al que envían otros canales; su entrada es la suma de esos envíos.",
         "Recibe lo que otros canales le mandan con un envío y lo procesa con sus plugins, por ejemplo una reverb "
         "común. «RECIBE DE» dice cuántos le mandan: tócalo para ver cada uno y subir su envío.",
         "[RECIBE DE · 2 canales] -> [Plugin] -> salida\n  (toca: 1 Voz -12 · 2 Bajo -15)"});
    v.push_back({HelpTopic::External, "Otro canal",
                 "Señal de otro canal que llega a este: la fuente de un sidechain o de un envío.",
                 "No es un nodo de este canal: marca de dónde viene una señal que entra desde otro canal. Se usa como "
                 "origen de una key; los envíos que llegan a un bus se ven en «RECIBE DE».",
                 "[Otro canal] ~~> [Plugin]"});
    v.push_back({HelpTopic::Trim, "Fader (en la columna)",
                 "El fader del canal no es un nodo: está en la columna de la derecha.",
                 "Es el mismo nivel que el fader del Rack: coge el mando y arrástralo (el carril no lo mueve) o toca "
                 "su valor para escribirlo. Los envíos "
                 "post-fader toman la señal después de él.",
                 "columna:  Fader  ====o=====  -3,0 dB"});
    v.push_back({HelpTopic::Output, "Salida (en la columna)",
                 "Por dónde sale el canal se elige en «Va a», arriba de la columna de la derecha.",
                 "«Va a» dice por qué salida sale el canal («Sal 1-2») y deja elegir otra; «Hasta la PA» da la "
                 "latencia hasta ahí. Con SHOW no cambia.",
                 "columna:  Va a: [Sal 1-2 ▾]\n          Hasta la PA 2,7 ms"});
    v.push_back({HelpTopic::Send, "Envío (en la columna)",
                 "Cada bus tiene una fila en la columna de la derecha: sube su fader para crear el envío.",
                 "Manda una copia de la señal a un bus compartido, como una reverb. Cada fila tiene su fader, M "
                 "(mute) y Post/Pre; a −∞ aún no hay envío.",
                 "columna:  5 Reverb  [Post] [M] [→]\n          ====o=======  -12,0 dB"});
    return v;
}
} // namespace

const std::vector<NodeHelp>& allNodeHelp()
{
    static const std::vector<NodeHelp> all = buildAll();
    return all;
}

const NodeHelp& helpFor(HelpTopic topic)
{
    for (const auto& h : allNodeHelp())
        if (h.topic == topic)
            return h;
    return allNodeHelp().front();
}

HelpTopic helpTopicFor(const ChainNodeView& node, bool channelIsBus) noexcept
{
    switch (node.kind)
    {
    case ChainNodeKind::Input:
        return channelIsBus ? HelpTopic::Bus : HelpTopic::Input;
    case ChainNodeKind::External:
        return HelpTopic::External;
    case ChainNodeKind::Plugin:
        return HelpTopic::Plugin;
    case ChainNodeKind::Sum:
        return HelpTopic::Sum;
    case ChainNodeKind::Send:
        return HelpTopic::Send;
    case ChainNodeKind::Pre:
        return HelpTopic::Pre;
    case ChainNodeKind::Trim:
        return HelpTopic::Trim;
    case ChainNodeKind::Output:
        return HelpTopic::Output;
    }
    return HelpTopic::Input;
}

const NodeHelp* helpForEdge(const ChainEdgeView& edge) noexcept
{
    return edge.port == InputPort::Sidechain ? &helpFor(HelpTopic::Sidechain) : nullptr;
}

const NodeHelp& helpForNode(const ChainNodeView& node, bool channelIsBus)
{
    return helpFor(helpTopicFor(node, channelIsBus));
}

std::string ellipsize(const std::string& text, int maxChars)
{
    if (utf8Length(text) <= maxChars)
        return text;
    int chars = 0;
    std::size_t i = 0;
    while (i < text.size() && chars < maxChars - 1)
    {
        ++i;
        while (i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80)
            ++i; // sigue la secuencia UTF-8 del mismo carácter
        ++chars;
    }
    return text.substr(0, i) + "…";
}

std::string nodeHoverText(const ChainNodeView& node, bool channelIsBus)
{
    const auto& help = helpForNode(node, channelIsBus);
    auto title = help.title;
    if (!node.label.empty() && node.label != help.title)
        title += " · " + ellipsize(node.label, kHoverNameMaxChars);
    return title + "\n" + help.shortText + "\n\n" + help.longText;
}

std::string edgeHoverText(const ChainState& state, const ChainEdgeView& edge)
{
    if (const auto* help = helpForEdge(edge))
        return help->title + "\n" + help->shortText + "\n\n" + help->longText;
    const auto* from = state.findNode(edge.from);
    const auto* to = state.findNode(edge.to);
    std::string text = "Cable\nLleva la señal ";
    if (from != nullptr && to != nullptr)
        text += "de «" + ellipsize(from->label, kHoverNameMaxChars) + "» a «" +
                ellipsize(to->label, kHoverNameMaxChars) + "»";
    else
        text += "de un nodo a otro";
    return text + ". Fuera del modo «?», tócalo para seleccionarlo y ver sus opciones, como quitarlo.";
}

int utf8Length(const std::string& text) noexcept
{
    int n = 0;
    for (const unsigned char c : text)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n;
}

bool isChainEmpty(const ChainState& state) noexcept
{
    if (!state.valid)
        return false;
    return std::none_of(state.nodes.begin(), state.nodes.end(),
                        [](const ChainNodeView& n) { return n.kind == ChainNodeKind::Plugin; });
}

std::string emptyChainText()
{
    return "Este canal aún no tiene plugins: añade uno con «+ Plugin»; después, «⋯ → + Rama en paralelo» crea ramas "
           "paralelas, y la columna de la derecha manda a un bus (sube el fader de su fila).";
}

std::string helpSheetTitle()
{
    return "Tipos de nodo de la cadena";
}

std::string helpManualText()
{
    return "Más detalle en el manual: capítulo «Plugins y cadenas».";
}

std::string helpManualFile()
{
    return "docs/manual/03-plugins-y-cadenas.md";
}
} // namespace backlinedsp::ui
