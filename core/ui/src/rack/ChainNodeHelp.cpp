#include "backlinedsp/ui/rack/ChainNodeHelp.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <utility>

namespace backlinedsp::ui
{
namespace
{
struct TopicKey
{
    HelpTopic topic;
    const char* name; ///< parte de la clave `help.chainnode.<name>.<campo>` del catálogo
};

/// En el orden de la hoja «?»: primero lo que de verdad es un nodo del lienzo; al final lo que vive en la columna
/// «Salida y envíos» (WS-163 b).
constexpr TopicKey kTopics[] = {{HelpTopic::Input, "input"},       {HelpTopic::Plugin, "plugin"},
                                {HelpTopic::Sum, "sum"},           {HelpTopic::Sidechain, "sidechain"},
                                {HelpTopic::Pre, "pre"},           {HelpTopic::Bus, "bus"},
                                {HelpTopic::External, "external"}, {HelpTopic::Trim, "trim"},
                                {HelpTopic::Output, "output"},     {HelpTopic::Send, "send"}};

void assign(std::string& field, std::string value)
{
    if (field != value)
        field = std::move(value); // sólo si cambió: las referencias ya entregadas siguen valiendo
}

/// WS-346: los textos viven en el catálogo (`i18n/help/<idioma>.json`, claves `help.chainnode.*`) y se releen en cada
/// consulta, así un cambio de idioma se ve enseguida. El vector no cambia de tamaño.
std::vector<NodeHelp>& storage()
{
    static std::vector<NodeHelp> v = []
    {
        std::vector<NodeHelp> built;
        for (const auto& t : kTopics)
        {
            NodeHelp h;
            h.topic = t.topic;
            built.push_back(std::move(h));
        }
        return built;
    }();
    return v;
}

void refresh()
{
    auto& all = storage();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const std::string base = std::string("help.chainnode.") + kTopics[i].name + ".";
        // i18n-keys: help.chainnode.*
        assign(all[i].title, i18n::tr(base + "title"));
        // i18n-keys: help.chainnode.*
        assign(all[i].shortText, i18n::tr(base + "short"));
        // i18n-keys: help.chainnode.*
        assign(all[i].longText, i18n::tr(base + "long"));
        // i18n-keys: help.chainnode.*
        assign(all[i].diagram, i18n::tr(base + "diagram"));
    }
}
} // namespace

const std::vector<NodeHelp>& allNodeHelp()
{
    refresh();
    return storage();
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
    if (from != nullptr && to != nullptr)
    {
        const auto fromName = ellipsize(from->label, kHoverNameMaxChars);
        const auto toName = ellipsize(to->label, kHoverNameMaxChars);
        return i18n::tr("help.chainnode.cable.between", {{"from", fromName}, {"to", toName}});
    }
    return i18n::tr("help.chainnode.cable.generic");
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
    return i18n::tr("help.chainnode.empty");
}

std::string helpSheetTitle()
{
    return i18n::tr("help.chainnode.sheetTitle");
}

std::string helpManualText()
{
    return i18n::tr("help.chainnode.manual");
}

std::string helpManualFile()
{
    return "docs/manual/03-plugins-y-cadenas.md";
}
} // namespace backlinedsp::ui
