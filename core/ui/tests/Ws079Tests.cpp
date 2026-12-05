// WS-079: lógica pura de la pantalla de plugin v2 (sin JUCE): rejilla de la sección Clave, búsqueda, grupos plegables,
// A/B del estado del plugin y "Escuchar sin plugin". Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/PluginScreenV2Logic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
ParamView param(std::uint32_t id, float value, bool automatable = true, bool readOnly = false)
{
    ParamView p;
    p.id = ParamId{id};
    p.value = value;
    p.automatable = automatable;
    p.readOnly = readOnly;
    return p;
}

std::vector<ParamView> liveParams(float a, float b)
{
    // 1 y 2 participan; 3 es de sólo lectura (medidor) y 4 no es automatizable
    return {param(1, a), param(2, b), param(3, 0.7f, true, true), param(4, 0.1f, false)};
}

ParamRow rowNamed(const std::string& name)
{
    ParamRow r;
    r.displayName = name;
    return r;
}
} // namespace

TEST_CASE("ws079 keyGrid: de 2 a 4 columnas segun el ancho y nunca mas que tarjetas", "[ws079][logic][grid]")
{
    const auto m = layoutFor(Density::Normal, TextScale::Normal); // ctl 44, gap 8, tarjeta minima 220
    CHECK(keyCardMinWidth(m) == 5 * m.ctl);

    CHECK(keyGrid(460, 8, m).columns == 2);
    CHECK(keyGrid(700, 8, m).columns == 3);
    CHECK(keyGrid(1000, 8, m).columns == 4);
    CHECK(keyGrid(2400, 8, m).columns == 4); // tope
    CHECK(keyGrid(300, 8, m).columns == 2);  // suelo: nunca una sola columna con varias tarjetas

    const auto few = keyGrid(1500, 3, m);
    CHECK(few.columns == 3);
    CHECK(few.rows == 1);
    CHECK(keyGrid(1500, 1, m).columns == 1);
    CHECK(keyGrid(1500, 0, m).rows == 0);

    const auto g = keyGrid(1000, 9, m);
    CHECK(g.rows == 3);
    CHECK(g.columns * g.cardWidth + (g.columns - 1) * m.gap <= 1000);
    CHECK(g.cardWidth >= keyCardMinWidth(m));

    // En Tactil la tarjeta minima es mas ancha: el mismo ancho da menos columnas
    const auto touch = layoutFor(Density::Touch, TextScale::Normal);
    CHECK(keyGrid(1000, 8, touch).columns == 3);
    CHECK(keyGrid(1000, 8, touch).columns < keyGrid(1000, 8, m).columns);
}

TEST_CASE("ws079 busqueda: sin tildes ni mayusculas y por nombre", "[ws079][logic][search]")
{
    CHECK(normalizeSearch("  \xC3\x81Taque  ") == "ataque");
    CHECK(normalizeSearch("Reducci\xC3\xB3n") == "reduccion");
    CHECK(normalizeSearch("   ").empty());

    CHECK(paramMatches(rowNamed("Reducci\xC3\xB3n"), normalizeSearch("REDUCCION")));
    CHECK(paramMatches(rowNamed("Ganancia"), "gan"));
    CHECK(paramMatches(rowNamed("Ganancia"), ""));
    CHECK_FALSE(paramMatches(rowNamed("Ganancia"), "frecuencia"));
}

TEST_CASE("ws079 grupos plegables: por defecto, alternar, abrir todo", "[ws079][logic][groups]")
{
    GroupOpenState state;
    CHECK(state.isOpen("Banda 1", true));
    CHECK_FALSE(state.isOpen("Banda 1", false));
    CHECK_FALSE(state.toggle("Banda 1", true)); // abierto por defecto -> cerrado
    CHECK_FALSE(state.isOpen("Banda 1", true));
    CHECK(state.toggle("Banda 1", true));
    state.setAll({"Banda 1", "Banda 2"}, true);
    CHECK(state.isOpen("Banda 2", false));
    state.setAll({"Banda 1", "Banda 2"}, false);
    CHECK_FALSE(state.isOpen("Banda 1", true));
    state.clear();
    CHECK(state.isOpen("Banda 1", true));
}

TEST_CASE("ws079 A/B: la primera vez que se pasa a B es una copia del vivo", "[ws079][logic][ab]")
{
    AbState ab;
    CHECK(ab.active() == AbSlot::A);
    CHECK_FALSE(ab.hasB());
    CHECK(ab.differences(liveParams(0.2f, 0.5f)) == 0);

    const auto changes = ab.switchTo(AbSlot::B, liveParams(0.2f, 0.5f));
    CHECK(changes.empty()); // B nace igual que A: no hay nada que enviar
    CHECK(ab.active() == AbSlot::B);
    CHECK(ab.hasB());
    CHECK(ab.differences(liveParams(0.2f, 0.5f)) == 0);
    CHECK(ab.switchTo(AbSlot::B, liveParams(0.2f, 0.5f)).empty()); // ya es el activo
}

TEST_CASE("ws079 A/B: al cambiar solo se envia lo que difiere y solo de parametros automatizables",
          "[ws079][logic][ab]")
{
    AbState ab;
    (void)ab.switchTo(AbSlot::B, liveParams(0.2f, 0.5f));
    // El usuario ajusta B: el parametro 1 sube a 0.8; el 2 no se mueve
    const auto toA = ab.switchTo(AbSlot::A, liveParams(0.8f, 0.5f));
    REQUIRE(toA.size() == 1);
    CHECK(toA[0] == ParamChange{ParamId{1}, 0.2f});
    CHECK(ab.active() == AbSlot::A);

    // Vivo = A (0.2, 0.5); B guardado = (0.8, 0.5): difiere 1
    CHECK(ab.differences(liveParams(0.2f, 0.5f)) == 1);
    const auto toB = ab.switchTo(AbSlot::B, liveParams(0.2f, 0.5f));
    REQUIRE(toB.size() == 1);
    CHECK(toB[0] == ParamChange{ParamId{1}, 0.8f});

    // Ni el medidor (3) ni el no automatizable (4) entran jamas
    for (const auto& c : toA)
        CHECK((c.id.value == 1 || c.id.value == 2));
    for (const auto& c : toB)
        CHECK((c.id.value == 1 || c.id.value == 2));
}

TEST_CASE("ws079 A/B: una diferencia por debajo del umbral no se envia", "[ws079][logic][ab]")
{
    AbState ab;
    (void)ab.switchTo(AbSlot::B, liveParams(0.5f, 0.5f));
    const auto changes = ab.switchTo(AbSlot::A, liveParams(0.5f + AbState::kEpsilon * 0.5f, 0.5f));
    CHECK(changes.empty());
    CHECK(ab.differences(liveParams(0.5f, 0.5f)) == 0);
}

TEST_CASE("ws079 A/B: copiar A a B con A activo y con B activo", "[ws079][logic][ab]")
{
    {
        AbState ab; // A activo: B pasa a ser el vivo, nada que enviar
        CHECK(ab.copyAToB(liveParams(0.3f, 0.6f)).empty());
        CHECK(ab.hasB());
        CHECK(ab.differences(liveParams(0.3f, 0.6f)) == 0);
    }
    {
        AbState ab; // B activo y distinto: el vivo vuelve a ser A y B se descarta
        (void)ab.switchTo(AbSlot::B, liveParams(0.3f, 0.6f));
        const auto changes = ab.copyAToB(liveParams(0.9f, 0.1f));
        REQUIRE(changes.size() == 2);
        CHECK(changes[0] == ParamChange{ParamId{1}, 0.3f});
        CHECK(changes[1] == ParamChange{ParamId{2}, 0.6f});
        CHECK(ab.active() == AbSlot::B);
        CHECK(ab.differences(liveParams(0.3f, 0.6f)) == 0);
    }
}

TEST_CASE("ws079 A/B: texto de la diferencia y reinicio", "[ws079][logic][ab]")
{
    CHECK(abDifferenceText(0) == "Iguales");
    CHECK(abDifferenceText(1) == "1 difiere");
    CHECK(abDifferenceText(5) == "5 difieren");
    AbState ab;
    (void)ab.switchTo(AbSlot::B, liveParams(0.1f, 0.1f));
    ab.reset();
    CHECK(ab.active() == AbSlot::A);
    CHECK_FALSE(ab.hasB());
}

TEST_CASE("ws079 escuchar sin plugin: pulsar pone el bypass y soltar lo quita", "[ws079][logic][hold]")
{
    HoldBypass hold;
    CHECK(hold.press(false) == HoldBypass::Action::Engage);
    CHECK(hold.held());
    CHECK_FALSE(hold.engaged()); // hasta que el motor acepte
    hold.confirm(true);
    CHECK(hold.engaged());
    CHECK(hold.press(false) == HoldBypass::Action::None); // un segundo contacto no repite
    CHECK(hold.release() == HoldBypass::Action::Release);
    CHECK_FALSE(hold.held());
    CHECK_FALSE(hold.engaged());
    CHECK(hold.release() == HoldBypass::Action::None); // soltar de mas no hace nada
}

TEST_CASE("ws079 escuchar sin plugin: ya en bypass o rechazado no se toca nada", "[ws079][logic][hold]")
{
    HoldBypass already;
    CHECK(already.press(true) == HoldBypass::Action::None); // ya estaba en bypass: no hay nada que escuchar
    CHECK(already.release() == HoldBypass::Action::None);   // y al soltar no se le quita el bypass al usuario

    HoldBypass rejected;
    CHECK(rejected.press(false) == HoldBypass::Action::Engage);
    rejected.confirm(false); // el motor lo rechazo
    CHECK_FALSE(rejected.engaged());
    CHECK(rejected.release() == HoldBypass::Action::None);
}
