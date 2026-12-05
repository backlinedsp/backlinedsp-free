// WS-124: lógica pura de la ayuda de la Cadena (qué es cada tipo de nodo) y del inventario de capas sobre el editor
// nativo. Cadenas exactas en UTF-8 (hallazgo de WS-113: un texto con tildes mal codificado no se ve en la app) y
// coherencia entre el inventario, la documentación de la interfaz y la lista de comprobación de la v1. Nombres de
// TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/EditorLayers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::string readFile(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

ChainNodeView node(ChainNodeKind kind)
{
    ChainNodeView n;
    n.kind = kind;
    return n;
}

int sentences(const std::string& text)
{
    int n = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == '.' && (i + 1 == text.size() || text[i + 1] == ' '))
            ++n;
    return n;
}
} // namespace

TEST_CASE("ws124 logic: the node help has every topic once with the exact Spanish texts", "[ws124][logic][help]")
{
    // Las cadenas exactas se escriben con escapes UTF-8 para no depender de la codificación del compilador.
    // WS-203: la «Suma» pasa a «Unión ⊕» (se crea y se quita sola; ya no hay botón «Suma»).
    CHECK(helpFor(HelpTopic::Sum).title == "Uni\xC3\xB3n \xE2\x8A\x95");
    CHECK(helpFor(HelpTopic::Sum).shortText == "Junta varias ramas en una sola se\xC3\xB1"
                                               "al; se crea y se quita sola.");
    // WS-163 (b): Envío, Fader y Salida ya no son nodos del lienzo: viven en la columna y la hoja lo dice.
    CHECK(helpFor(HelpTopic::Send).title == "Env\xC3\xADo (en la columna)");
    CHECK(helpFor(HelpTopic::Send).shortText ==
          "Cada bus tiene una fila en la columna de la derecha: sube su fader para crear el env\xC3\xADo.");
    CHECK(helpFor(HelpTopic::Sidechain).title == "Sidechain");
    CHECK(helpFor(HelpTopic::Sidechain).shortText ==
          "Lleva una se\xC3\xB1"
          "al a la entrada de detecci\xC3\xB3n (key) de un plugin, p. ej. de un compresor.");
    CHECK(helpFor(HelpTopic::Trim).title == "Fader (en la columna)");
    CHECK(helpFor(HelpTopic::Trim).shortText ==
          "El fader del canal no es un nodo: est\xC3\xA1 en la columna de la derecha.");
    CHECK(helpFor(HelpTopic::Input).title == "Entrada");
    CHECK(helpFor(HelpTopic::Output).title == "Salida (en la columna)");
    CHECK(helpFor(HelpTopic::Bus).title == "Bus");
    CHECK(helpFor(HelpTopic::Bus).shortText == "Canal de mezcla al que env\xC3\xAD"
                                               "an otros canales; su entrada es la suma de esos env\xC3\xADos.");
    CHECK(helpFor(HelpTopic::Plugin).title == "Plugin");
    CHECK(helpFor(HelpTopic::Pre).title == "Salida"); // WS-163 (a): antes «Pre»
    CHECK(helpFor(HelpTopic::External).title == "Otro canal");

    std::set<int> seen;
    for (const auto& h : allNodeHelp())
        seen.insert(static_cast<int>(h.topic));
    CHECK(seen.size() == allNodeHelp().size()); // ningún tema repetido
    CHECK(seen.size() == 10);
}

TEST_CASE(
    "ws124 logic: the short text fits in 90 characters, the long one has 2 or 3 sentences and the diagram 1 to 3 lines",
    "[ws124][logic][help]")
{
    for (const auto& h : allNodeHelp())
    {
        INFO(h.title);
        CHECK_FALSE(h.title.empty());
        CHECK(utf8Length(h.shortText) <= kHelpShortMaxChars);
        CHECK(utf8Length(h.shortText) >= 20);
        CHECK(sentences(h.longText) >= 2);
        CHECK(sentences(h.longText) <= 3);
        const int lines = 1 + static_cast<int>(std::count(h.diagram.begin(), h.diagram.end(), '\n'));
        CHECK(lines >= 1);
        CHECK(lines <= 3);
        // Sin dobles codificaciones: ningún Ã ni Â suelto (señal de UTF-8 leído como Latin-1)
        for (const auto* text : {&h.title, &h.shortText, &h.longText})
        {
            CHECK(text->find("\xC3\x83") == std::string::npos);
            CHECK(text->find("\xC3\x82") == std::string::npos);
        }
    }
}

TEST_CASE("ws124 logic: every kind of node maps to its topic and a bus entry is a Bus", "[ws124][logic][help]")
{
    CHECK(helpTopicFor(node(ChainNodeKind::Input), false) == HelpTopic::Input);
    CHECK(helpTopicFor(node(ChainNodeKind::Input), true) == HelpTopic::Bus);
    CHECK(helpTopicFor(node(ChainNodeKind::External), false) == HelpTopic::External);
    CHECK(helpTopicFor(node(ChainNodeKind::Plugin), false) == HelpTopic::Plugin);
    CHECK(helpTopicFor(node(ChainNodeKind::Sum), false) == HelpTopic::Sum);
    CHECK(helpTopicFor(node(ChainNodeKind::Send), false) == HelpTopic::Send);
    CHECK(helpTopicFor(node(ChainNodeKind::Pre), false) == HelpTopic::Pre);
    CHECK(helpTopicFor(node(ChainNodeKind::Trim), false) == HelpTopic::Trim);
    CHECK(helpTopicFor(node(ChainNodeKind::Output), true) == HelpTopic::Output);
    CHECK(&helpForNode(node(ChainNodeKind::Sum), false) == &helpFor(HelpTopic::Sum));
}

TEST_CASE("ws124 logic: only a cable that enters by the key port has its own help", "[ws124][logic][help]")
{
    ChainEdgeView main;
    main.port = InputPort::Main;
    ChainEdgeView key;
    key.port = InputPort::Sidechain;
    CHECK(helpForEdge(main) == nullptr);
    REQUIRE(helpForEdge(key) != nullptr);
    CHECK(helpForEdge(key)->topic == HelpTopic::Sidechain);
}

TEST_CASE("ws124 logic: the empty state is a chain with no plugins and explains what can be done",
          "[ws124][logic][help]")
{
    ChainState st;
    CHECK_FALSE(isChainEmpty(st)); // un canal que no existe no es «vacío»
    st.valid = true;
    st.nodes = {node(ChainNodeKind::Input), node(ChainNodeKind::Pre), node(ChainNodeKind::Trim),
                node(ChainNodeKind::Output)};
    CHECK(isChainEmpty(st));
    st.nodes.push_back(node(ChainNodeKind::Plugin));
    CHECK_FALSE(isChainEmpty(st));
    const auto text = emptyChainText();
    // WS-163 (b): antes decía «Envío» (el botón de la barra) y «sidechain»; ahora remite a la columna de la derecha.
    for (const char* word : {"+ Plugin", "+ Rama en paralelo", "paralelas", "columna de la derecha"})
        CHECK(text.find(word) != std::string::npos);
    CHECK(text.find("Env\xC3\xADo\xC2\xBB") == std::string::npos); // ya no hay botón «Envío»
    CHECK(text.find("a\xC3\xBAn") != std::string::npos);           // «aún» con tilde, en UTF-8
    CHECK(sentences(text) == 1);                                   // una sola frase
}

TEST_CASE("ws124 logic: utf8Length counts characters, not bytes", "[ws124][logic][help]")
{
    CHECK(utf8Length("") == 0);
    CHECK(utf8Length("Suma") == 4);
    CHECK(utf8Length("Env\xC3\xADo") == 5);
    CHECK(utf8Length("se\xC3\xB1"
                     "al") == 5);
}

TEST_CASE("ws124 logic: the sheet texts name the manual chapter", "[ws124][logic][help]")
{
    CHECK_FALSE(helpSheetTitle().empty());
    CHECK(helpManualText().find("manual") != std::string::npos);
    CHECK(helpManualFile() == "docs/manual/03-plugins-y-cadenas.md");
    const auto manual = readFile(BACKLINEDSP_DOCS_MANUAL_CHAINS);
    REQUIRE_FALSE(manual.empty());
    for (const auto* word :
         {"Fader", "Sidechain", "Uni\xC3\xB3n", "Bus"}) // WS-200: «Fader»; WS-203: «Unión» (antes «Suma»)
        CHECK(manual.find(word) != std::string::npos);
    CHECK(manual.find("Tipos de nodo") != std::string::npos); // la hoja «?» tiene su apartado en el manual
}

// ---- Inventario de capas
// -------------------------------------------------------------------------------------------------

TEST_CASE("ws124 logic: the layer inventory has unique ids, a test and a note per row", "[ws124][logic][layers]")
{
    std::set<std::string> ids;
    for (const auto& r : editorLayerRows())
    {
        INFO(r.id);
        CHECK_FALSE(r.id.empty());
        CHECK_FALSE(r.name.empty());
        CHECK_FALSE(r.test.empty());
        CHECK_FALSE(r.note.empty());
        CHECK(ids.insert(r.id).second);
        CHECK(findEditorLayer(r.id) == &r);
        CHECK_FALSE(layerResponseText(r.response).empty());
        CHECK_FALSE(layerStatusText(r.status).empty());
    }
    CHECK(ids.size() >= 20);
    CHECK(findEditorLayer("no-existe") == nullptr);
}

TEST_CASE("ws124 logic: docs 06 and the v1 checklist list every row of the layer matrix",
          "[ws124][logic][layers][docs]")
{
    // WS-284: esos dos documentos son del monorepo y no viajan al espejo público: sin ellos el caso se omite, no falla.
    const auto checklistPath = (std::filesystem::path(BACKLINEDSP_SOURCE_ROOT) / "tasks" / "CHECKLIST-V1.md").string();
    const auto uxPath = (std::filesystem::path(BACKLINEDSP_SOURCE_ROOT) / "docs" / "06-ux-ui.md").string();
    if (!std::filesystem::exists(uxPath) || !std::filesystem::exists(checklistPath))
        SKIP("la documentación de la interfaz o la lista de comprobación de la v1 no existen en este árbol (espejo "
             "público)");
    const auto ux = readFile(uxPath.c_str());
    const auto checklist = readFile(checklistPath.c_str());
    REQUIRE_FALSE(ux.empty());
    REQUIRE_FALSE(checklist.empty());
    CHECK(ux.find("Capas sobre el editor nativo") != std::string::npos);
    for (const auto& r : editorLayerRows())
    {
        INFO(r.id);
        const std::string code = "`" + r.id + "`";
        CHECK(ux.find(code) != std::string::npos);
        CHECK(checklist.find(code) != std::string::npos);
    }
}
