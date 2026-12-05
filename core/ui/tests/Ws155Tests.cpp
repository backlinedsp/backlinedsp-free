// WS-155: lógica pura del ojo («ver el plugin en una ventana flotante») del Rack y de la Cadena: estado, orden que
// sale, qué slots lo muestran, criterio de espacio en la tarjeta y sitio en el nodo de la Cadena. Sin JUCE ni ventanas.
// Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SlotView slot(std::uint32_t id, const std::string& label = "Plugin")
{
    SlotView s;
    s.id = PluginId{id};
    s.label = label;
    return s;
}
} // namespace

TEST_CASE("ws155 eye: status follows the floating set and what the plugin can do", "[ws155][eye]")
{
    EyeInput in;
    CHECK(eyeStatusFor(in) == EyeStatus::Closed);

    in.open = true;
    CHECK(eyeStatusFor(in) == EyeStatus::Open);

    in = {};
    in.present = false;
    CHECK(eyeStatusFor(in) == EyeStatus::Hidden);

    in = {};
    in.missing = true;
    CHECK(eyeStatusFor(in) == EyeStatus::Unavailable);

    in = {};
    in.unavailable = true;
    CHECK(eyeStatusFor(in) == EyeStatus::Unavailable);

    in = {};
    in.editorKnown = true;
    in.hasEditor = false;
    CHECK(eyeStatusFor(in) == EyeStatus::NoEditor);

    // Sin dato de editor (aún no llegó el detalle) el ojo se ofrece: el motor decide al abrir
    in = {};
    in.editorKnown = false;
    in.hasEditor = false;
    CHECK(eyeStatusFor(in) == EyeStatus::Closed);

    // Una ventana abierta se puede cerrar aunque el plugin falle después o pierda el editor
    in = {};
    in.open = true;
    in.missing = true;
    in.unavailable = true;
    in.editorKnown = true;
    in.hasEditor = false;
    CHECK(eyeStatusFor(in) == EyeStatus::Open);
}

TEST_CASE("ws155 eye: only Closed and Open answer to a touch and each emits one order", "[ws155][eye]")
{
    CHECK(eyeEnabled(EyeStatus::Closed));
    CHECK(eyeEnabled(EyeStatus::Open));
    CHECK_FALSE(eyeEnabled(EyeStatus::Hidden));
    CHECK_FALSE(eyeEnabled(EyeStatus::NoEditor));
    CHECK_FALSE(eyeEnabled(EyeStatus::Unavailable));

    CHECK(eyeOrderFor(EyeStatus::Closed) == EyeOrder::Open);
    CHECK(eyeOrderFor(EyeStatus::Open) == EyeOrder::Close);
    CHECK(eyeOrderFor(EyeStatus::Hidden) == EyeOrder::None);
    CHECK(eyeOrderFor(EyeStatus::NoEditor) == EyeOrder::None);
    CHECK(eyeOrderFor(EyeStatus::Unavailable) == EyeOrder::None);
}

TEST_CASE("ws155 eye: every slot with a plugin gets an eye and the open ones come from the floating set",
          "[ws155][eye]")
{
    std::vector<SlotView> slots = {slot(1, "EQ"), slot(2, "Comp"), slot(3, "Rev"), slot(4, "Falta"), slot(5, "Limit")};
    slots[3].missing = true;
    slots[4].active = false; // inactivo por el límite de la edición
    FloatingSet floating;
    REQUIRE(floating.open(PluginId{2}) == FloatingSet::Result::Opened);

    const auto lookup = [](const SlotView& s) -> EditorKnowledge
    {
        if (s.id == PluginId{3})
            return {true, false}; // sin editor propio
        return {true, true};
    };
    const auto eyes = eyeSlotsOf(slots, &floating, lookup);
    REQUIRE(eyes.size() == 5);
    CHECK(eyes[0].plugin == PluginId{1});
    CHECK(eyes[0].status == EyeStatus::Closed);
    CHECK(eyes[1].status == EyeStatus::Open);
    CHECK(eyes[2].status == EyeStatus::NoEditor);
    CHECK(eyes[3].status == EyeStatus::Unavailable);
    CHECK(eyes[4].status == EyeStatus::Unavailable);

    // Sin conjunto de ventanas (nullptr): ninguno está abierto
    const auto none = eyeSlotsOf(slots, nullptr, lookup);
    CHECK(none[1].status == EyeStatus::Closed);

    // Varias abiertas a la vez
    REQUIRE(floating.open(PluginId{1}) == FloatingSet::Result::Opened);
    const auto several = eyeSlotsOf(slots, &floating, lookup);
    CHECK(several[0].status == EyeStatus::Open);
    CHECK(several[1].status == EyeStatus::Open);
    CHECK(several[2].status == EyeStatus::NoEditor);
}

TEST_CASE("ws155 eye: help ids and accessible names say what the eye does in each state", "[ws155][eye]")
{
    CHECK(std::string(eyeHelpId(EyeStatus::Closed)) == "plugin.eye");
    CHECK(std::string(eyeHelpId(EyeStatus::Open)) == "plugin.eye");
    CHECK(std::string(eyeHelpId(EyeStatus::NoEditor)) == "plugin.eye-noeditor");
    CHECK(std::string(eyeHelpId(EyeStatus::Unavailable)) == "plugin.eye-unavailable");

    CHECK(eyeAccessibleName(EyeStatus::Closed, "Pro-Q") == "Ver Pro-Q en una ventana flotante");
    CHECK(eyeAccessibleName(EyeStatus::Open, "Pro-Q") == "Cerrar la ventana flotante de Pro-Q");
    CHECK(eyeAccessibleName(EyeStatus::NoEditor, "Pro-Q").find("sin editor propio") != std::string::npos);
    CHECK(eyeAccessibleName(EyeStatus::Unavailable, "Pro-Q").find("no disponible") != std::string::npos);
}

TEST_CASE("ws155 eye: the card only keeps the eye when the name still has its reduced minimum width", "[ws155][eye]")
{
    CHECK(eyeTextMin(96) == 60); // 5/8 del mínimo del nombre
    CHECK(eyeFitsCard(120, 96));
    CHECK(eyeFitsCard(60, 96));
    CHECK_FALSE(eyeFitsCard(59, 96));
    CHECK_FALSE(eyeFitsCard(0, 96));
    CHECK(eyeTextMin(84) == 52);
}

TEST_CASE("ws155 chain: the eye of a plugin node sits below the menu button in the right column, one touch target",
          "[ws155][chain]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        ChainState state;
        state.valid = true;
        state.columnCount = 2;
        state.rowCount = 1;
        ChainNodeView input;
        input.id = makeNodeId(NodeSpace::ChannelInput, 1);
        input.kind = ChainNodeKind::Input;
        input.column = 0;
        ChainNodeView plugin;
        plugin.id = makeNodeId(NodeSpace::Plugin, 7);
        plugin.kind = ChainNodeKind::Plugin;
        plugin.plugin = PluginId{7};
        plugin.label = "Compresor";
        plugin.column = 1;
        state.nodes = {input, plugin};
        const auto geometry = computeChainGeometry(state, density, 1.0);
        const auto* box = geometry.find(plugin.id);
        REQUIRE(box != nullptr);
        const int ctl = controlHeight(density);

        const auto eye = nodeEyeRect(*box, false);
        REQUIRE_FALSE(eye.empty());
        CHECK(eye.w >= ctl); // objetivo táctil de la densidad
        CHECK(eye.h >= ctl);
        // WS-180 (d): columna derecha del módulo: «...» arriba y el ojo debajo (antes: a la izquierda de «...»)
        CHECK(eye.x == box->menuButton.x);
        CHECK(eye.y >= box->menuButton.bottom());
        CHECK(eye.x >= box->rect.x);
        CHECK(eye.bottom() <= box->rect.bottom());
        // No toca ningún puerto ni el medidor
        for (const auto& zone : {box->outZone, box->inMainZone, box->inKeyZone})
        {
            const bool overlaps = !zone.empty() && eye.x < zone.right() && zone.x < eye.right() &&
                                  eye.y < zone.bottom() && zone.y < eye.bottom();
            CHECK_FALSE(overlaps);
        }
        const auto parts = nodeParts(*box, false);
        CHECK(parts.title.right() <= eye.x); // el título (en la celda del nombre) termina antes de la columna del ojo
        CHECK(parts.title.w >= 10);
        CHECK(parts.meter.right() <= eye.x); // el medidor también

        // Hit-test: tocar el ojo ya no es tocar «...» ni un puerto
        const IPoint centre{eye.x + eye.w / 2, eye.y + eye.h / 2};
        CHECK(hitTest(state, geometry, centre, ctl / 2).kind == HitKind::Node);
        const auto menu = box->menuButton;
        CHECK(hitTest(state, geometry, {menu.x + menu.w / 2, menu.y + menu.h / 2}, ctl / 2).kind ==
              HitKind::MenuButton);

        // Otros nodos y la vista general: sin ojo
        const auto* inputBox = geometry.find(input.id);
        REQUIRE(inputBox != nullptr);
        CHECK(nodeEyeRect(*inputBox, false).empty());
        CHECK(nodeEyeRect(*box, true).empty());
    }
}
