// WS-225 (a2): el nombre del canal como botón y bancos de cinco en Táctil estrecho. Lógica pura, sin JUCE: la regla del
// tamaño de banco según la densidad y el ancho (tabla de casos: Normal y Táctil, 1366, 1440, 1552 y 1920), el ancho que
// queda al nombre en la cabecera, los bancos de cinco («1–5», «6–10»…, grupos con cuatro canales y su tira), los grupos
// con el mismo nombre (rótulo con el número del grupo, H2 de QA) y que el banco guardado sigue siendo válido al cambiar
// de tamaño (si el id ya no existe, el primero). Nombres de TEST_CASE sólo ASCII; etiqueta [ws225a2].

#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
LayoutMetrics normal()
{
    return layoutFor(Density::Normal, TextScale::Normal);
}
LayoutMetrics touch()
{
    return layoutFor(Density::Touch, TextScale::Normal);
}

std::uint32_t nextId = 1;

ChannelView input(const std::string& name)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    return c;
}

ChannelView group(const std::string& name)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    c.bus = true;
    c.busRole = BusRole::Group;
    return c;
}

std::vector<ChannelView> inputs(int n)
{
    nextId = 1;
    std::vector<ChannelView> list;
    for (int i = 0; i < n; ++i)
        list.push_back(input("Canal " + std::to_string(i + 1)));
    return list;
}

std::vector<std::string> labels(const std::vector<Bank>& banks)
{
    std::vector<std::string> out;
    for (const auto& b : banks)
        out.push_back(b.label);
    return out;
}

const std::string kDash = "\xE2\x80\x93";
// Borde del nombre con el bloque del número real: Normal 52 px (44 + 8) y Táctil 44 px (40 + 4).
constexpr int kNormalTitleLeft = 52;
constexpr int kTouchTitleLeft = 44;
} // namespace

TEST_CASE("ws225a2 size rule: six in Normal always, five in Touch when six would leave the name under 80 px",
          "[ws225a2][logic]")
{
    struct Row
    {
        int window; ///< ancho de la ventana (el visor de tiras mide eso menos la barra)
        int normal;
        int touch;
    };
    const Row rows[] = {{1024, 6, 5}, {1366, 6, 5}, {1440, 6, 5}, {1536, 6, 5}, {1551, 6, 5},
                        {1552, 6, 6}, {1600, 6, 6}, {1920, 6, 6}, {2560, 6, 6}};
    for (const auto& r : rows)
    {
        INFO("ventana " << r.window);
        const auto n = normal();
        const auto t = touch();
        CHECK(bankSizeFor(n, false, r.window - bankBlockWidth(n), 2, kNormalTitleLeft) == r.normal);
        CHECK(bankSizeFor(t, true, r.window - bankBlockWidth(t), 2, kTouchTitleLeft) == r.touch);
    }
    // El umbral exacto de Táctil: con seis, el nombre mide 80 px o más.
    const auto t = touch();
    for (const int window : {1500, 1551, 1552, 1553, 1700})
    {
        const auto six = layoutBankGrid(t, window - bankBlockWidth(t), 700, 2, 6);
        const bool fits = bankTitleWidth(t, six.stripWidth, kTouchTitleLeft) >= kBankMinTitleWidth;
        CHECK(bankSizeFor(t, true, window - bankBlockWidth(t), 2, kTouchTitleLeft) == (fits ? 6 : 5));
    }
}

TEST_CASE("ws225a2 size rule: the name area after the header lost the quick-access button", "[ws225a2][logic]")
{
    // Normal 1366 con seis (tira de 175 px): 175 - pad 6 - «⋯» 44 - 4 - borde del nombre 52 = 69 px.
    CHECK(bankTitleWidth(normal(), 175, kNormalTitleLeft) == 69);
    // Táctil 1366 con cinco (tira de 195 px): 195 - 8 - 56 - 4 - 44 = 83 px; con seis (161 px): 49 px.
    CHECK(bankTitleWidth(touch(), 195, kTouchTitleLeft) == 83);
    CHECK(bankTitleWidth(touch(), 161, kTouchTitleLeft) == 49);
    // Táctil 1920 con seis (253 px): de sobra.
    CHECK(bankTitleWidth(touch(), 253, kTouchTitleLeft) == 141);
    // Nunca negativo.
    CHECK(bankTitleWidth(touch(), 40, kTouchTitleLeft) == 0);
}

TEST_CASE("ws225a2 banks of five: numbered 1-5, 6-10, groups with four channels and their strip", "[ws225a2][logic]")
{
    const auto banks = computeBanks(inputs(13), 5);
    CHECK(labels(banks) ==
          std::vector<std::string>{"1" + kDash + "5", "6" + kDash + "10", "11" + kDash + "13", "Todos"});
    for (const auto& b : banks)
        if (b.kind == BankKind::Numbered)
            CHECK(b.slots.size() == 5);

    // Un grupo con 9 canales: 4 + 4 + 1 miembros, la tira del grupo en la quinta posición de cada parte.
    auto list = inputs(10);
    auto g = group("Bater\xC3\xAD"
                   "a");
    for (int i = 0; i < 9; ++i)
        list[static_cast<std::size_t>(i)].outBus = g.id;
    list.push_back(g);
    const auto grouped = computeBanks(list, 5);
    std::vector<const Bank*> parts;
    for (const auto& b : grouped)
        if (b.kind == BankKind::Group)
            parts.push_back(&b);
    REQUIRE(parts.size() == 3);
    int members = 0;
    for (const auto* p : parts)
    {
        CHECK(p->slots.size() == 5);
        CHECK(p->groupSlot == 4);
        CHECK(p->slots[4] == g.id);
        for (int j = 0; j < 4; ++j)
            if (p->slots[static_cast<std::size_t>(j)].isValid())
                ++members;
    }
    CHECK(members == 9);
    CHECK(parts[0]->channels().size() == 5);
    CHECK(parts[2]->channels().size() == 2); // un miembro y su grupo
    // Cada canal sigue teniendo su tira en algún banco con cinco.
    for (const auto& c : list)
        CHECK_FALSE(bankIdOfChannel(grouped, c.id).empty());
    // La rejilla de cinco: tiras iguales y la salida sin solaparse.
    const auto t = touch();
    const auto grid = layoutBankGrid(t, 1366 - bankBlockWidth(t), 700, 2, 5);
    REQUIRE(grid.strips.size() == 5);
    CHECK(grid.stripWidth == 195);
    for (std::size_t i = 0; i < grid.strips.size(); ++i)
    {
        CHECK(grid.strips[i].w == 195);
        CHECK(grid.strips[i].right() < grid.output.x);
    }
}

TEST_CASE("ws225a2 banks: the chosen bank stays valid when the size changes, else the first", "[ws225a2][logic]")
{
    auto list = inputs(16);
    const auto five = computeBanks(list, 5); // 1-5, 6-10, 11-15, 16 -> num:1..num:4
    const auto six = computeBanks(list, 6);  // 1-6, 7-12, 13-16 -> num:1..num:3
    CHECK(resolveBankId(five, "num:4") == "num:4");
    CHECK(resolveBankId(six, "num:4") == "num:1"); // ya no existe: el primero
    CHECK(resolveBankId(six, "num:3") == "num:3");
    CHECK(resolveBankId(five, "num:3") == "num:3");
    CHECK(resolveBankId(five, "all") == "all");
    CHECK(resolveBankId(six, "all") == "all");
    // Un banco de grupo con cuatro miembros cabe igual en cinco y en seis.
    auto g = group("Voces");
    for (int i = 0; i < 4; ++i)
        list[static_cast<std::size_t>(i)].outBus = g.id;
    list.push_back(g);
    const std::string id = "grp:" + std::to_string(g.id.value) + ":1";
    CHECK(findBank(computeBanks(list, 5), id) != nullptr);
    CHECK(findBank(computeBanks(list, 6), id) != nullptr);
    // Con cinco miembros solo cabe en seis como un banco; en cinco se parte y la parte 2 deja de existir al volver a
    // seis.
    list[4].outBus = g.id;
    CHECK(findBank(computeBanks(list, 5), "grp:" + std::to_string(g.id.value) + ":2") != nullptr);
    CHECK(findBank(computeBanks(list, 6), "grp:" + std::to_string(g.id.value) + ":2") == nullptr);
    CHECK(resolveBankId(computeBanks(list, 6), "grp:" + std::to_string(g.id.value) + ":2") == "num:1");
}

TEST_CASE("ws225a2 banks: two groups with the same name get the group number in their label (QA H2)",
          "[ws225a2][logic]")
{
    auto list = inputs(4);
    auto a = group("Bater\xC3\xAD"
                   "a"); // posición 5
    auto b = group("Bater\xC3\xAD"
                   "a"); // posición 6
    list[0].outBus = a.id;
    list[1].outBus = a.id;
    list[2].outBus = b.id;
    list[3].outBus = b.id;
    list.push_back(a);
    list.push_back(b);
    const auto banks = computeBanks(list);
    std::set<std::string> groupLabels, spoken;
    for (const auto& bank : banks)
        if (bank.kind == BankKind::Group)
        {
            groupLabels.insert(bank.label);
            spoken.insert(bank.spoken);
        }
    CHECK(groupLabels == std::set<std::string>{"Bater\xC3\xAD"
                                               "a 5",
                                               "Bater\xC3\xAD"
                                               "a 6"});
    CHECK(spoken == std::set<std::string>{"Banco Bater\xC3\xAD"
                                          "a 5",
                                          "Banco Bater\xC3\xAD"
                                          "a 6"});
    // Con un solo grupo con ese nombre, el rótulo no cambia; un grupo sin canales no cuenta como repetido.
    auto single = inputs(4);
    auto only = group("Bater\xC3\xAD"
                      "a");
    auto empty = group("Bater\xC3\xAD"
                       "a");
    single[0].outBus = only.id;
    single.push_back(only);
    single.push_back(empty);
    bool found = false;
    for (const auto& bank : computeBanks(single))
        if (bank.kind == BankKind::Group)
        {
            CHECK(bank.label == "Bater\xC3\xAD"
                                "a");
            found = true;
        }
    CHECK(found);
    // Dos grupos con el mismo nombre, uno partido: si los rótulos no chocan, no se añade número
    auto big = inputs(7);
    auto x = group("Bater\xC3\xAD"
                   "a");
    auto y = group("Bater\xC3\xAD"
                   "a");
    for (int i = 0; i < 7; ++i)
        big[static_cast<std::size_t>(i)].outBus = x.id;
    big[0].outBus = y.id;
    big.push_back(x);
    big.push_back(y);
    std::set<std::string> split;
    for (const auto& bank : computeBanks(big))
        if (bank.kind == BankKind::Group)
            split.insert(bank.label);
    // x se parte en «Batería 1» y «Batería 2» y y es «Batería»: los tres rótulos son distintos, así que no hace falta
    // número
    CHECK(split == std::set<std::string>{"Baterí"
                                         "a 1",
                                         "Baterí"
                                         "a 2",
                                         "Baterí"
                                         "a"});
}

TEST_CASE("ws225a2 name fit: the letter shrinks step by step to 13 px before an ellipsis", "[ws225a2][logic]")
{
    // Fuente de mentira: cada letra mide 0,5 x tamaño (px), con 6 letras («Bombo» + 1) a 19 px = 57 px.
    const auto widthOf = [](int letters)
    { return [letters](float size) { return static_cast<int>(letters * 0.5f * size + 0.5f); }; };
    // Cabe a su tamaño: no cambia
    auto fit = stripNameFit(100, 19.0f, kStripNameMinSize, widthOf(10)); // 95 px
    CHECK(fit.size == 19.0f);
    CHECK_FALSE(fit.truncated);
    // No cabe: baja de 0,5 en 0,5 hasta el primero que cabe (10 letras en 80 px: 16 px -> 80 px)
    fit = stripNameFit(80, 19.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 16.0f);
    CHECK_FALSE(fit.truncated);
    // Justo: 79 px -> 15,5 px (77,5 -> 78 px redondeado, cabe)
    fit = stripNameFit(79, 19.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 15.5f);
    CHECK_FALSE(fit.truncated);
    // Ni al mínimo (13 px): 10 letras = 65 px; en 64 se queda en 13 px y se corta
    fit = stripNameFit(64, 19.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 13.0f);
    CHECK(fit.truncated);
    fit = stripNameFit(65, 19.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 13.0f);
    CHECK_FALSE(fit.truncated);
    // Sin sitio alguno: mínimo y corta
    fit = stripNameFit(0, 19.0f, kStripNameMinSize, widthOf(3));
    CHECK(fit.size == 13.0f);
    CHECK(fit.truncated);
    // Un máximo menor que el mínimo (texto grande de otra escala): nunca sube de su máximo
    fit = stripNameFit(10, 12.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 12.0f);
    CHECK(fit.truncated);
    fit = stripNameFit(200, 12.0f, kStripNameMinSize, widthOf(10));
    CHECK(fit.size == 12.0f);
    CHECK_FALSE(fit.truncated);
    // Monótona: más sitio nunca da letra más pequeña
    float previous = 0.0f;
    for (int available = 0; available <= 120; ++available)
    {
        const auto f = stripNameFit(available, 19.0f, kStripNameMinSize, widthOf(10));
        CHECK(f.size >= previous);
        CHECK(f.size >= kStripNameMinSize);
        CHECK(f.size <= 19.0f);
        previous = f.size;
    }
}

TEST_CASE("ws225a2 banks: a group label that clashes with ANY other label of the bar gets the group number (QA H4)",
          "[ws225a2][logic]")
{
    const std::string batteria = "Bater\xC3\xAD"
                                 "a";
    struct Row
    {
        const char* what;
        std::string groupName;
        bool withFx; ///< hay un bus de efecto, luego banco «Buses»
        std::string expected;
    };
    const std::vector<Row> rows = {
        {"nombre normal: sin cambios", batteria, true, batteria},
        {"como «Todos» (siempre hay)", "Todos", false, "Todos 6"},
        {"como «Buses» con banco Buses", "Buses", true, "Buses 6"},
        {"«Buses» sin banco Buses: sin choque", "Buses", false, "Buses"},
        {"como un banco numerado", "1" + kDash + "5", false, "1" + kDash + "5 6"},
    };
    for (const auto& row : rows)
    {
        INFO(row.what);
        auto list = inputs(5);         // «1–5» es un banco numerado con 5 canales de 6
        auto g = group(row.groupName); // posición 6
        list[0].outBus = g.id;
        list.push_back(g);
        if (row.withFx)
        {
            ChannelView fx;
            fx.id = ChannelId{nextId++};
            fx.name = "Reverb";
            fx.bus = true;
            list.push_back(fx);
        }
        const auto banks = computeBanks(list, 6);
        // Los numerados de seis llaman «1–5» a cinco canales: el choque con el rótulo es real
        const Bank* groupBank = nullptr;
        for (const auto& b : banks)
            if (b.kind == BankKind::Group)
                groupBank = &b;
        REQUIRE(groupBank != nullptr);
        CHECK(groupBank->label == row.expected);
        CHECK(groupBank->spoken == "Banco " + row.expected);
        // Ningún rótulo ni nombre accesible repetido en toda la barra
        std::set<std::string> seenLabels, seenSpoken;
        for (const auto& b : banks)
        {
            CHECK(seenLabels.insert(b.label).second);
            CHECK(seenSpoken.insert(b.spoken).second);
        }
    }
    // Un grupo llamado «Todos» que se parte en «Todos 1» y «Todos 2»: ninguno choca con «Todos» (el de la barra)
    auto list = inputs(7);
    auto g = group("Todos"); // posición 8
    for (int i = 0; i < 7; ++i)
        list[static_cast<std::size_t>(i)].outBus = g.id;
    list.push_back(g);
    std::set<std::string> labelsOfGroup;
    for (const auto& b : computeBanks(list, 6))
        if (b.kind == BankKind::Group)
            labelsOfGroup.insert(b.label);
    CHECK(labelsOfGroup == std::set<std::string>{"Todos 1", "Todos 2"}); // distintos de «Todos»: sin número
    // Un grupo llamado como la parte de otro («Batería 1»): choca con «Batería 1» de la otra y ambos llevan número
    auto two = inputs(8);
    auto a = group(batteria);        // posición 9: 6 miembros -> partes «Batería 1» y «Batería 2»
    auto b = group(batteria + " 1"); // posición 10
    for (int i = 0; i < 6; ++i)
        two[static_cast<std::size_t>(i)].outBus = a.id;
    two[6].outBus = b.id;
    two.push_back(a);
    two.push_back(b);
    std::set<std::string> all, spoken;
    for (const auto& bank : computeBanks(two, 5))
        if (bank.kind == BankKind::Group)
        {
            CHECK(all.insert(bank.label).second);
            CHECK(spoken.insert(bank.spoken).second);
        }
    CHECK(all.size() >= 3);
}
