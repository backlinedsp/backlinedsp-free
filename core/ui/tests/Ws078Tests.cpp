// WS-078: biblioteca como cajón. Lógica pura: ancho del cajón por densidad, reparto de los chips de filtro
// («Filtros (n)»), botones «Añadir a» por canal, «excede», chips de parámetros clave y las decisiones de soltar un
// plugin de la biblioteca en una tira (añadir, reemplazar, cupo, SHOW, routing libre y presupuesto). Sin JUCE y sin
// entrada del sistema. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/LibraryDrawerLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
DropInput libraryInput(DropKind kind, int index)
{
    DropInput in;
    in.fromLibrary = true;
    in.to = ChannelId{1};
    in.target = {kind, index};
    in.draggedName = "Pro-Q";
    in.targetName = "Comp";
    in.pluginsUsed = 2;
    in.pluginsMax = EditionLimits::kUnlimited;
    return in;
}

PluginDescription plugin(const char* name, int latencySamples48k)
{
    PluginDescription p;
    p.ref.name = name;
    p.ref.vendor = "FabFilter";
    p.ref.uid = std::string("uid-") + name;
    p.category = "Fx|EQ";
    p.latencySamples48k = latencySamples48k;
    return p;
}
} // namespace

TEST_CASE("ws078 drawer: the width follows the window and the density with their clamps", "[ws078][drawer]")
{
    // Normal y Compacto: 40 % de W entre 360 y 480.
    CHECK(libraryDrawerWidth(1366, false) == 480); // 546 -> tope 480
    CHECK(libraryDrawerWidth(1000, false) == 400);
    CHECK(libraryDrawerWidth(800, false) == 360); // 320 -> suelo 360
    CHECK(libraryDrawerWidth(1920, false) == 480);
    // Táctil: 45 % de W entre 400 y 560.
    CHECK(libraryDrawerWidth(1366, true) == 560); // 615 -> tope 560
    CHECK(libraryDrawerWidth(1000, true) == 450);
    CHECK(libraryDrawerWidth(800, true) == 400);
    CHECK(libraryDrawerWidth(1920, true) == 560);
    // Nunca más ancho que la ventana.
    CHECK(libraryDrawerWidth(300, false) == 300);
    CHECK(libraryDrawerWidth(0, true) == 0);
    // En 1366 el cajón tapa como mucho una tira y media (tira mínima 200-220 px): 480 px = 2,4 tiras de 200.
    CHECK(libraryDrawerWidth(1366, false) <= 480);
}

TEST_CASE("ws078 filters: the button counts active filters and the search or sort do not count", "[ws078][filters]")
{
    LibraryFilter f;
    CHECK(activeFilterCount(f) == 0);
    CHECK(filtersButtonText(0) == "Filtros");
    f.query = "eq";
    f.sort = LibrarySort::Latency;
    CHECK(activeFilterCount(f) == 0);
    f.format = PluginFormatId::Clap;
    f.favoritesOnly = true;
    f.maxLatencyMs = 3.0;
    CHECK(activeFilterCount(f) == 3);
    CHECK(filtersButtonText(3) == "Filtros (3)");
    f.vendor = "Acme";
    f.category = "EQ";
    f.recentOnly = true;
    CHECK(activeFilterCount(f) == 6);
}

TEST_CASE("ws078 filters: the chips that do not fit overflow to the Filters button", "[ws078][filters][overflow]")
{
    const std::vector<int> widths{60, 60, 70, 70, 70, 100, 90};
    // 344 px disponibles, botón «Filtros (n)» de 90 px y 8 px entre elementos.
    const int fit = filterChipsThatFit(widths, 344, 8, 90);
    CHECK(fit == 3); // 90 + 8+60 + 8+60 + 8+70 = 304; el cuarto (70) pasaría de 344
    CHECK(fit < static_cast<int>(widths.size()));
    // Con sitio de sobra caben todos y no hay desbordamiento.
    CHECK(filterChipsThatFit(widths, 1000, 8, 90) == static_cast<int>(widths.size()));
    // Aunque no quepa ningún chip, el botón siempre queda.
    CHECK(filterChipsThatFit(widths, 100, 8, 90) == 0);
    CHECK(filterChipsThatFit(widths, 0, 8, 90) == 0);
    // Ensanchar la fila no quita chips visibles.
    int previous = 0;
    for (int w = 100; w <= 700; w += 25)
    {
        const int now = filterChipsThatFit(widths, w, 8, 90);
        CHECK(now >= previous);
        previous = now;
    }
}

TEST_CASE("ws078 preview: one Add to button per channel with number and name", "[ws078][preview]")
{
    RackState st;
    ChannelView a, b, c;
    a.id = ChannelId{1};
    a.name = "Voz";
    b.id = ChannelId{2};
    c.id = ChannelId{3};
    c.name = "Bus FX";
    c.shape = ChannelShape::Parallel;
    st.channels = {a, b, c};
    const auto targets = addTargets(st);
    REQUIRE(targets.size() == 3);
    CHECK(targets[0].label == "1 \xC2\xB7 Voz");
    CHECK(targets[1].label == "2"); // sin nombre, sólo el número
    CHECK(targets[2].label == "3 \xC2\xB7 Bus FX");
    CHECK(targets[0].editable);
    CHECK_FALSE(targets[2].editable); // un canal con routing libre se edita en la vista Cadena
    CHECK(targets[1].channel == ChannelId{2});
}

TEST_CASE("ws078 card: it exceeds only when its own latency passes the budget and the meta joins vendor and family",
          "[ws078][card]")
{
    const auto slow = plugin("Slow", 480); // 10 ms
    const auto fast = plugin("Fast", 48);  // 1 ms
    const auto unknown = plugin("Unknown", -1);
    CHECK(latencyExceedsBudget(slow, 5.0f));
    CHECK_FALSE(latencyExceedsBudget(fast, 5.0f));
    CHECK_FALSE(latencyExceedsBudget(unknown, 5.0f)); // sin medir no se puede juzgar
    CHECK_FALSE(latencyExceedsBudget(slow, 0.0f));    // sin presupuesto no hay nada que exceder
    CHECK_FALSE(latencyExceedsBudget(fast, 1.0f));    // igual al presupuesto: no excede
    CHECK(libraryCardMeta(fast) == "FabFilter \xC2\xB7 EQ");
    auto noVendor = fast;
    noVendor.ref.vendor.clear();
    CHECK(libraryCardMeta(noVendor) == "EQ");
}

TEST_CASE("ws078 preview: key chips come from the profile, from a loaded instance or say there is no profile",
          "[ws078][preview][keys]")
{
    LibraryPrefs prefs;
    const PluginKey key{PluginFormatId::Vst3, "uid-1"};
    // Sin perfil ni instancia: nada que enseñar.
    auto none = previewKeyChips(prefs, key, nullptr);
    CHECK(none.source == KeyChips::Source::None);
    CHECK(none.labels.empty());

    // Perfil guardado y plugin sin cargar: sólo se conocen los ids.
    prefs.setKeyParams(key, {ParamId{7}, ParamId{9}});
    auto profile = previewKeyChips(prefs, key, nullptr);
    CHECK(profile.source == KeyChips::Source::Profile);
    REQUIRE(profile.labels.size() == 2);
    CHECK(profile.labels[0].find("7") != std::string::npos);

    // Instancia cargada: los nombres salen de sus parámetros (sin el prefijo de grupo).
    std::vector<ParamView> params(3);
    params[0].id = ParamId{7};
    params[0].name = "Dinamica|Threshold";
    params[1].id = ParamId{8};
    params[1].name = "Ratio";
    params[2].id = ParamId{9};
    params[2].name = "Gain";
    auto loaded = previewKeyChips(prefs, key, &params);
    CHECK(loaded.source == KeyChips::Source::Profile);
    REQUIRE(loaded.labels.size() == 2);
    CHECK(loaded.labels[0] == "Threshold");
    CHECK(loaded.labels[1] == "Gain");

    // Sin perfil guardado, la heurística rellena los chips de la instancia.
    LibraryPrefs fresh;
    auto heuristic = previewKeyChips(fresh, key, &params);
    CHECK(heuristic.source == KeyChips::Source::Heuristic);
    CHECK_FALSE(heuristic.labels.empty());
}

TEST_CASE("ws078 drop: a library plugin into a gap adds it without asking", "[ws078][drop]")
{
    const auto d = decideDrop(libraryInput(DropKind::Gap, 2));
    CHECK(d.valid);
    CHECK(d.action == DropAction::Add);
    CHECK(d.gap == 2);
    CHECK_FALSE(d.confirm);
    CHECK(d.hint == "A\xC3\xB1"
                    "adir aqu\xC3\xAD");
    // Con el modificador de copiar no cambia nada: añadir es añadir.
    auto in = libraryInput(DropKind::Gap, 0);
    in.copyModifier = true;
    CHECK(decideDrop(in).action == DropAction::Add);
}

TEST_CASE("ws078 drop: onto a card replaces with an inline confirmation naming both plugins", "[ws078][drop][replace]")
{
    const auto d = decideDrop(libraryInput(DropKind::Card, 1));
    CHECK(d.valid);
    CHECK(d.action == DropAction::Replace);
    CHECK(d.confirm);
    CHECK(d.hint == "Reemplazar");
    CHECK(d.confirmText.find("Comp") != std::string::npos);
    CHECK(d.confirmText.find("Pro-Q") != std::string::npos);
    // Reemplazar un plugin por su mismo tipo no tiene sentido.
    auto same = libraryInput(DropKind::Card, 1);
    same.sameRef = true;
    const auto s = decideDrop(same);
    CHECK_FALSE(s.valid);
    CHECK_FALSE(s.reason.empty());
}

TEST_CASE("ws078 drop: SHOW, the edition limit and free routing say no with a reason", "[ws078][drop][blocked]")
{
    auto show = libraryInput(DropKind::Gap, 0);
    show.showMode = true;
    auto d = decideDrop(show);
    CHECK_FALSE(d.valid);
    CHECK(d.reason.find("SHOW") != std::string::npos);
    show.target = {DropKind::Card, 0};
    CHECK_FALSE(decideDrop(show).valid); // reemplazar también está bloqueado

    auto limit = libraryInput(DropKind::Gap, 0);
    limit.pluginsUsed = 5;
    limit.pluginsMax = 5;
    d = decideDrop(limit);
    CHECK_FALSE(d.valid);
    CHECK(d.reason == pluginLimitReason(5, 5));
    // Reemplazar no aumenta el número de plugins: el cupo no lo impide.
    limit.target = {DropKind::Card, 0};
    CHECK(decideDrop(limit).valid);

    auto graph = libraryInput(DropKind::Gap, 0);
    graph.toEditable = false;
    d = decideDrop(graph);
    CHECK_FALSE(d.valid);
    CHECK(d.reason.find("Cadena") != std::string::npos);

    auto inactive = libraryInput(DropKind::Gap, 0);
    inactive.toActive = false;
    CHECK_FALSE(decideDrop(inactive).valid);
}

TEST_CASE("ws078 drop: going over the latency budget is not allowed and explains how to confirm",
          "[ws078][drop][budget]")
{
    auto in = libraryInput(DropKind::Gap, 0);
    in.budgetExceeded = true;
    in.budgetReason = "Superar\xC3\xA1 el presupuesto de 5 ms: 6,3 ms";
    auto d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK(d.action == DropAction::Add);
    CHECK(d.reason == in.budgetReason);
    in.target = {DropKind::Card, 0};
    d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK(d.action == DropAction::Replace);
    // Sin motivo escrito sigue habiendo uno.
    in.budgetReason.clear();
    CHECK_FALSE(decideDrop(in).reason.empty());
}

TEST_CASE("ws078 drop: the rack drags keep their own rules next to the library ones", "[ws078][drop][regression]")
{
    DropInput in;
    in.to = ChannelId{2};
    in.from = ChannelId{1};
    in.fromIndex = 0;
    in.target = {DropKind::Gap, 2};
    in.pluginsMax = EditionLimits::kUnlimited;
    CHECK(decideDrop(in).action == DropAction::Move);
    in.copyModifier = true;
    CHECK(decideDrop(in).action == DropAction::Copy);
    // Una tarjeta del rack nunca se «añade»: la acción Add es sólo de la biblioteca.
    in.target = {DropKind::Card, 0};
    CHECK(decideDrop(in).action == DropAction::Replace);
}
