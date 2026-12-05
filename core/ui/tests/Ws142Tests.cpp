// WS-142: vista Cadena con el lenguaje visual v3. Lógica pura y lectura de fuentes (sin JUCE). Nombres de TEST_CASE
// sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace chain_test;
using namespace backlinedsp::ui;

namespace
{
std::string readSource(const char* relative)
{
    std::ifstream in(std::filesystem::path(BACKLINEDSP_UI_SOURCES_DIR) / relative, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Id de sesión de canal: «ch» seguido de dígitos al principio de una palabra («ch2», «Bus ch3»). Un canal llamado
/// «Coche» no lo es.
bool hasSessionId(const std::string& text)
{
    for (std::size_t i = 0; i + 2 < text.size(); ++i)
        if (text[i] == 'c' && text[i + 1] == 'h' && text[i + 2] >= '0' && text[i + 2] <= '9' &&
            (i == 0 || text[i - 1] == ' '))
            return true;
    return false;
}
} // namespace

TEST_CASE("ws142 chainTitle: no session id and no graph reason in the title", "[ws142][chain][logic]")
{
    auto s = makeSession();
    s.channels[1].id = ch(6);     // posición 2, id 6
    s.channels[0].name = "Coche"; // contiene «ch» pero no es un id de sesión
    s.nextId.ch = 7;
    for (const auto id : {ch(1), ch(6), ch(3)})
    {
        const auto st = buildChainState(s, id);
        REQUIRE(st.valid);
        const auto title = chainTitle(st);
        CHECK_FALSE(hasSessionId(title));                           // ni «ch2» ni «Bus ch3»
        CHECK(title.find(" \xC2\xB7 grafo:") == std::string::npos); // el motivo ya no va en el título
        CHECK(title.find(std::to_string(st.position)) != std::string::npos);
    }
    const auto bajo = buildChainState(s, ch(6));
    CHECK(chainTitle(bajo) == "2 \xC2\xB7 Bajo");
    CHECK(hasSessionId(chainDiagnosticTitle(bajo)));
    CHECK(chainDiagnosticTitle(bajo) == "ch6 \xC2\xB7 Bajo");
}

TEST_CASE("ws142 chainShapeNote: the graph reason moves to the inspector text", "[ws142][chain][logic]")
{
    auto s = makeSession();
    makeParallel(s.channels[1]);
    const auto grafo = buildChainState(s, ch(2));
    REQUIRE(grafo.shape != ChannelShape::Linear);
    CHECK(chainShapeNote(grafo).find(grafo.shapeReason) != std::string::npos); // WS-200: sin «grafo»
    CHECK(chainTitle(grafo).find(grafo.shapeReason) == std::string::npos);
    CHECK(chainDiagnosticTitle(grafo).find("forma: " + grafo.shapeReason) != std::string::npos);
    CHECK(chainShapeNote(buildChainState(s, ch(1))).empty());
}

TEST_CASE("ws142 source: ChainView uses IconButton chevrons and no triangle glyphs", "[ws142][source]")
{
    const auto cpp = readSource("src/ChainView.cpp");
    const auto header = readSource("include/backlinedsp/ui/ChainView.h");
    REQUIRE_FALSE(cpp.empty());
    REQUIRE_FALSE(header.empty());
    // Ningún triángulo pequeño ◂ ▸ (U+25C2, U+25B8) como rótulo.
    CHECK(cpp.find("\\xe2\\x97\\x82") == std::string::npos);
    CHECK(cpp.find("\\xe2\\x96\\xb8") == std::string::npos);
    CHECK(cpp.find("\xE2\x97\x82") == std::string::npos);
    CHECK(cpp.find("\xE2\x96\xB8") == std::string::npos);
    // Los chevrones son los iconos del sistema, los mismos que el panel de plugin.
    CHECK(cpp.find("prev_.setIcon(Icon::ChevronLeft)") != std::string::npos);
    CHECK(cpp.find("next_.setIcon(Icon::ChevronRight)") != std::string::npos);
    CHECK(cpp.find("zoomOut_.setIcon(Icon::Minus)") != std::string::npos);
    // Las herramientas son IconButton, no WsButton.
    for (const char* member : {"close_", "prev_", "next_", "toLinear_", "zoomOut_", "zoomIn_", "addPlugin_", "fit_",
                               "help_", "removeChannel_"})
        CHECK(header.find(std::string("    IconButton ") + member + ";") != std::string::npos);
}
