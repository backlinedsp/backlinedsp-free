// WS-225 (a): bancos de seis faders en el Rack. Lógica pura, sin JUCE: la lista de bancos (tabla de casos de CA1: 4, 6,
// 7, 13 y 40 canales; grupos de 2, 5, 6 y 11; grupo vacío; grupo que sale por otro grupo; buses de efecto; canal sin
// salida), cuándo hace falta la barra, la geometrí" "a exacta de seis tiras iguales en Normal y Táctil a 1366 y 1920
// (CA2), el punto de actividad (CA5), las marcas de mute y solo, los nombres accesibles (CA8) y la preferencia
// `rackBank` (CA4). Nombres de TEST_CASE sólo ASCII; etiqueta [ws225a].

#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
const std::string kDash = "\xE2\x80\x93";

LayoutMetrics normal()
{
    return layoutFor(Density::Normal, TextScale::Normal);
}
LayoutMetrics touch()
{
    return layoutFor(Density::Touch, TextScale::Normal);
}

std::uint32_t nextId = 1;

ChannelView input(const char* name)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    return c;
}

ChannelView bus(const char* name, BusRole role)
{
    ChannelView c;
    c.id = ChannelId{nextId++};
    c.name = name;
    c.bus = true;
    c.busRole = role;
    return c;
}

std::vector<ChannelView> inputs(int n)
{
    nextId = 1;
    std::vector<ChannelView> list;
    for (int i = 0; i < n; ++i)
        list.push_back(input(("Canal " + std::to_string(i + 1)).c_str()));
    return list;
}

std::vector<std::string> labels(const std::vector<Bank>& banks)
{
    std::vector<std::string> out;
    for (const auto& b : banks)
        out.push_back(b.label);
    return out;
}

/// `members` canales de entrada que salen por un grupo «Baterí" "a» (que va al final de la lista).
std::vector<ChannelView> withGroup(int members)
{
    auto list = inputs(members);
    auto group = bus("Bater\xC3\xAD"
                     "a",
                     BusRole::Group);
    for (auto& c : list)
        c.outBus = group.id;
    list.push_back(group);
    return list;
}

struct TempDir
{
    TempDir()
    {
        path = std::filesystem::temp_directory_path() / "ws225a-prefs";
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    std::filesystem::path path;
};
} // namespace

TEST_CASE("ws225a banks: numbered banks of six for 4, 6, 7, 13 and 40 channels", "[ws225a][logic]")
{
    struct Row
    {
        int channels;
        std::vector<std::string> expected;
    };
    const std::vector<Row> rows = {{4, {"1" + kDash + "4", "Todos"}},
                                   {6, {"1" + kDash + "6", "Todos"}},
                                   {7, {"1" + kDash + "6", "7", "Todos"}},
                                   {13, {"1" + kDash + "6", "7" + kDash + "12", "13", "Todos"}},
                                   {40,
                                    {"1" + kDash + "6", "7" + kDash + "12", "13" + kDash + "18", "19" + kDash + "24",
                                     "25" + kDash + "30", "31" + kDash + "36", "37" + kDash + "40", "Todos"}}};
    for (const auto& row : rows)
    {
        INFO("canales " << row.channels);
        const auto banks = computeBanks(inputs(row.channels));
        CHECK(labels(banks) == row.expected);
        CHECK(banks.back().kind == BankKind::All); // «Todos» siempre al final
        for (const auto& b : banks)
            if (b.kind == BankKind::Numbered)
            {
                CHECK(static_cast<int>(b.slots.size()) == kBankSize);
                CHECK(b.groupSlot == -1);
            }
    }
    // Ids estables y distintos.
    const auto banks = computeBanks(inputs(13));
    CHECK(banks[0].id == "num:1");
    CHECK(banks[1].id == "num:2");
    CHECK(banks[2].id == "num:3");
    CHECK(banks.back().id == "all");
    // Un banco numerado con los canales de entrada en orden.
    const auto channels = banks[1].channels();
    REQUIRE(channels.size() == 6);
    CHECK(channels.front().value == 7);
    CHECK(channels.back().value == 12);
    // Spoken: «Banco 1 a 6», «Banco 13».
    CHECK(banks[0].spoken == "Banco 1 a 6");
    CHECK(banks[2].spoken == "Banco 13");
}

TEST_CASE("ws225a banks: a group has its own bank with the group strip last, split from six members up",
          "[ws225a][logic]")
{
    struct Row
    {
        int members;
        int groupBanks;
    };
    for (const auto& row : {Row{2, 1}, Row{5, 1}, Row{6, 2}, Row{11, 3}})
    {
        INFO("miembros " << row.members);
        const auto list = withGroup(row.members);
        const auto banks = computeBanks(list);
        std::vector<const Bank*> groupBanks;
        for (const auto& b : banks)
            if (b.kind == BankKind::Group)
                groupBanks.push_back(&b);
        REQUIRE(static_cast<int>(groupBanks.size()) == row.groupBanks);
        const auto groupId = list.back().id;
        int members = 0;
        for (std::size_t i = 0; i < groupBanks.size(); ++i)
        {
            const auto& b = *groupBanks[i];
            CHECK(b.groupSlot == kBankSize - 1);
            CHECK(b.slots[static_cast<std::size_t>(b.groupSlot)] == groupId); // la tira del grupo, la última
            CHECK(b.group == groupId);
            CHECK(b.part == static_cast<int>(i) + 1);
            CHECK(b.parts == row.groupBanks);
            const auto text = std::string("Bater\xC3\xAD"
                                          "a");
            CHECK(b.label == (row.groupBanks > 1 ? text + " " + std::to_string(i + 1) : text));
            for (int j = 0; j < b.groupSlot; ++j)
                if (b.slots[static_cast<std::size_t>(j)].isValid())
                    ++members;
            // Un banco de grupo nunca pasa de cinco miembros.
            CHECK(static_cast<int>(b.channels().size()) <= kBankSize);
        }
        CHECK(members == row.members); // todos los miembros, ni uno más ni uno menos
        // El grupo con canales no aparece en «Buses» (no hay ningún bus más).
        for (const auto& b : banks)
            CHECK(b.kind != BankKind::Buses);
    }
    // Con 11 miembros: 5 + 5 + 1, y los de entrada también están en los numerados (misma tira lógica en dos bancos).
    const auto banks = computeBanks(withGroup(11));
    CHECK(bankIdOfChannel(banks, ChannelId{1}) == "num:1"); // el primer banco donde está
    int appearances = 0;
    for (const auto& b : banks)
        if (std::find(b.slots.begin(), b.slots.end(), ChannelId{1}) != b.slots.end())
            ++appearances;
    CHECK(appearances == 2);
}

TEST_CASE("ws225a banks: an empty group, effect buses and a channel without output go to the right bank",
          "[ws225a][logic]")
{
    auto list = inputs(3);
    const auto fx = bus("Reverb", BusRole::Fx);
    const auto empty = bus("Sala", BusRole::Group);
    list.push_back(fx);
    list.push_back(empty);
    const auto banks = computeBanks(list);
    // Un grupo sin canales no tiene banco propio: su tira está en «Buses», junto al bus de efecto.
    CHECK(labels(banks) == std::vector<std::string>{"1" + kDash + "3", "Buses", "Todos"});
    const auto& buses = banks[1];
    CHECK(buses.kind == BankKind::Buses);
    CHECK(buses.groupSlot == -1);
    CHECK(buses.slots[0] == fx.id);
    CHECK(buses.slots[1] == empty.id);
    CHECK_FALSE(buses.slots[2].isValid());
    // Los canales de entrada sin salida a ningún grupo sólo están en su banco numerado.
    CHECK(bankIdOfChannel(banks, ChannelId{1}) == "num:1");
    CHECK(bankIdOfChannel(banks, fx.id) == "buses:1");
    CHECK(bankIdOfChannel(banks, ChannelId{99}).empty());
}

TEST_CASE("ws225a banks: a group that goes out through another group is a member of that group's bank",
          "[ws225a][logic]")
{
    auto list = inputs(4);
    auto drums = bus("Bater\xC3\xAD"
                     "a",
                     BusRole::Group);
    auto master = bus("Master", BusRole::Group);
    list[0].outBus = drums.id;
    list[1].outBus = drums.id;
    drums.outBus = master.id; // «Baterí" "a» sale por «Master»
    list[2].outBus = master.id;
    list.push_back(drums);
    list.push_back(master);
    const auto banks = computeBanks(list);
    const Bank* drumsBank = nullptr;
    const Bank* masterBank = nullptr;
    for (const auto& b : banks)
    {
        if (b.kind == BankKind::Group && b.group == drums.id)
            drumsBank = &b;
        if (b.kind == BankKind::Group && b.group == master.id)
            masterBank = &b;
    }
    REQUIRE(drumsBank != nullptr);
    REQUIRE(masterBank != nullptr);
    CHECK(drumsBank->channels().size() == 3); // dos miembros y su grupo
    // «Master» tiene como miembros al canal 3 y al grupo «Baterí" "a», y su propia tira la última.
    CHECK(masterBank->slots[0] == list[2].id);
    CHECK(masterBank->slots[1] == drums.id);
    CHECK(masterBank->slots[5] == master.id);
    // Sin bucles: ninguna tira es miembro de sí misma.
    for (const auto& b : banks)
        if (b.kind == BankKind::Group)
            for (int j = 0; j < b.groupSlot; ++j)
                CHECK(b.slots[static_cast<std::size_t>(j)] != b.group);
}

TEST_CASE("ws225a banks: every channel has a strip in some bank and the selection falls back to the first",
          "[ws225a][logic]")
{
    auto list = withGroup(8);
    list.push_back(bus("FX 1", BusRole::Fx));
    list.push_back(bus("FX 2", BusRole::Fx));
    const auto banks = computeBanks(list);
    for (const auto& c : list)
        CHECK_FALSE(bankIdOfChannel(banks, c.id).empty());
    CHECK(resolveBankId(banks, "num:2") == "num:2");
    CHECK(resolveBankId(banks, "") == banks.front().id);
    CHECK(resolveBankId(banks, "grp:999:1") == banks.front().id); // se quitó el grupo
    CHECK(resolveBankId(banks, "all") == "all");
    CHECK(findBank(banks, "nada") == nullptr);
    // Con más de seis buses, «Buses» se parte.
    auto many = inputs(2);
    for (int i = 0; i < 7; ++i)
        many.push_back(bus("FX", BusRole::Fx));
    const auto split = computeBanks(many);
    CHECK(split[1].label == "Buses 1");
    CHECK(split[2].label == "Buses 2");
    CHECK(split[2].channels().size() == 1);
}

TEST_CASE("ws225a bar: only when the channels do not fit in one row with today's minimum width", "[ws225a][logic]")
{
    const auto n = normal();
    const auto t = touch();
    // Normal 1366 x 700: caben 4 y 5 (231 px por tira); con 6 baja a 191 px, por debajo de los 200 de hoy.
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1366, 700, 4, 2)));
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1366, 700, 5, 2)));
    CHECK(needsBankBar(layoutRackGrid(n, 1366, 700, 6, 2)));
    CHECK(needsBankBar(layoutRackGrid(n, 1366, 700, 15, 2)));
    // En 1920 caben hasta 8 en una fila (211 px por tira); con 9 ya no.
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1920, 900, 6, 2)));
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1920, 900, 8, 2)));
    CHECK(needsBankBar(layoutRackGrid(n, 1920, 900, 9, 2)));
    CHECK(needsBankBar(layoutRackGrid(n, 1920, 900, 13, 2)));
    // Táctil: la fila que se desplaza (WS-146) también cuenta como «no caben».
    CHECK(needsBankBar(layoutRackGrid(t, 1366, 700, 13, 2, true)));
    // Sin canales o con pocos, nunca.
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1366, 700, 0, 2)));
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 1024, 640, 1, 2)));
    // Con 4 canales, nunca: ni en las ventanas minimas de WS-085 ni en una estrecha que parte la fila.
    CHECK_FALSE(needsBankBar(layoutRackGrid(n, 860, 760, 4, 2)));
    CHECK_FALSE(needsBankBar(layoutRackGrid(t, 1180, 560, 4, 2, true)));
    CHECK(needsBankBar(layoutRackGrid(n, 1024, 640, 5, 2)));
}

TEST_CASE("ws225a geometry: six equal strips in one row, bar and output do not overlap", "[ws225a][geometry]")
{
    struct Row
    {
        const char* name;
        LayoutMetrics m;
        int window;
        int strip; ///< ancho exacto de cada una de las seis tiras
        int output;
    };
    // Ancho del visor = ventana - margen izquierdo - barra. Normal: margin 12, gap 8, barra 88, salida 144.
    // Táctil: margin 16, gap 12, barra 96, salida 184.
    const Row rows[] = {{"Normal 1366", normal(), 1366, 175, 144},
                        {"Normal 1920", normal(), 1920, 267, 144},
                        {"Tactil 1366", touch(), 1366, 161, 184},
                        {"Tactil 1920", touch(), 1920, 253, 184}};
    for (const auto& r : rows)
    {
        INFO(r.name);
        const int viewW = r.window - bankBlockWidth(r.m);
        const auto g = layoutBankGrid(r.m, viewW, 700, 2);
        REQUIRE(g.strips.size() == static_cast<std::size_t>(kBankSize));
        CHECK(g.stripWidth == r.strip);
        CHECK(g.outputWidth == r.output);
        for (std::size_t i = 0; i < g.strips.size(); ++i)
        {
            CHECK(g.strips[i].w == r.strip); // seis iguales, al píxel
            CHECK(g.strips[i].h == g.rowHeight);
            CHECK(g.strips[i].y == r.m.gap);
            CHECK(g.strips[i].x >= r.m.margin);
            CHECK(g.strips[i].right() < g.output.x); // nunca pegada a la salida
            if (i > 0)
                CHECK(g.strips[i].x == g.strips[i - 1].right() + r.m.gap);
        }
        CHECK(g.strips.front().x == r.m.margin);
        CHECK(g.output.right() == viewW - r.m.margin); // la salida pega con el margen derecho
        // La barra (en la ventana) acaba antes de donde empieza el visor.
        CHECK(r.m.margin + bankBarWidth(r.m) == bankBlockWidth(r.m));
        CHECK(bankBlockWidth(r.m) + g.strips.front().x > r.m.margin + bankBarWidth(r.m));
        CHECK(g.rowHeight == 700 - 2 * r.m.gap);
        CHECK(g.clientHeight == g.rowHeight + windowChrome(r.m));
        // Los pixeles que sobran de repartir van al hueco previo a la salida, no a una tira.
        const int slack = g.output.x - g.strips.back().right();
        CHECK(slack >= r.m.gap);
        CHECK(slack < r.m.gap + kBankSize);
    }
}

TEST_CASE("ws225a bar: narrow windows keep today's Rack (no bar below 150 px per strip)", "[ws225a][geometry]")
{
    CHECK(bankBarViable(normal(), 1366, 2));
    CHECK(bankBarViable(normal(), 1280, 2));
    CHECK(bankBarViable(touch(), 1366, 2));
    CHECK_FALSE(bankBarViable(normal(), 1024, 2));
    CHECK_FALSE(bankBarViable(touch(), 1180, 2));
    CHECK(bankBarViable(normal(), 1920, 2));
}

TEST_CASE("ws225a geometry: M, S and B keep at least 36 px at 1366 in Normal and Touch", "[ws225a][geometry]")
{
    for (const auto& m : {normal(), touch()})
    {
        const int viewW = 1366 - bankBlockWidth(m);
        const auto g = layoutBankGrid(m, viewW, 700, 2);
        const int inner = g.stripWidth - 2 * m.stripPad;
        const int gap = buttonGapFor(m, inner);
        const int buttonW = (inner - 2 * gap) / 3;
        INFO("tira " << g.stripWidth << " boton " << buttonW);
        CHECK(buttonW >= 36);
        CHECK(buttonW >= 43);
    }
}

TEST_CASE("ws225a geometry: the bar keeps 44 px (Normal) and 56 px (Touch) buttons and scrolls when they do not fit",
          "[ws225a][geometry]")
{
    for (const auto& m : {normal(), touch()})
    {
        const auto list = withGroup(30); // 5 numerados, 6 partes de «Baterí" "a», «Todos»
        const auto banks = computeBanks(list);
        const auto few = computeBanks(inputs(13));
        const auto roomy = layoutBankBar(m, bankBarWidth(m), 700, few);
        CHECK_FALSE(roomy.scrolls);
        const auto tight = layoutBankBar(m, bankBarWidth(m), 400, banks);
        CHECK(tight.scrolls);
        REQUIRE(tight.buttons.size() == banks.size());
        for (const auto& b : tight.buttons)
        {
            CHECK(b.h == m.ctl); // objetivo táctil completo (44 / 56)
            CHECK(b.w == bankBarWidth(m));
        }
        // «Todos» va fijo al pie, fuera de la lista que se desplaza.
        const auto& all = tight.buttons.back();
        CHECK(all.bottom() == 400);
        CHECK(all.y >= tight.listArea.bottom());
        for (std::size_t i = 0; i + 1 < tight.buttons.size(); ++i)
        {
            CHECK(tight.buttons[i].bottom() <= tight.listContentHeight);
            if (i > 0)
                CHECK(tight.buttons[i].y >= tight.buttons[i - 1].bottom()); // sin solapes
        }
    }
}

TEST_CASE("ws225a activity: silence, signal and red, with the red held for two seconds", "[ws225a][logic]")
{
    CHECK(activityOf(kMinDb) == BankActivity::Silent);
    CHECK(activityOf(-50.0f) == BankActivity::Silent);
    CHECK(activityOf(-49.9f) == BankActivity::Signal);
    CHECK(activityOf(-12.0f) == BankActivity::Signal);
    CHECK(activityOf(-0.1f) == BankActivity::Signal);
    CHECK(activityOf(0.0f) == BankActivity::Clip);
    CHECK(activityOf(3.0f) == BankActivity::Clip);
    CHECK(maxPeakDb({}) == kMinDb);
    CHECK(maxPeakDb({-40.0f, -3.0f, -20.0f}) == -3.0f);

    BankActivityHold hold;
    CHECK(hold.shown() == BankActivity::Silent);
    CHECK_FALSE(hold.update(kMinDb, 0));
    CHECK(hold.update(-20.0f, 100));
    CHECK(hold.shown() == BankActivity::Signal);
    CHECK(hold.update(1.0f, 200));
    CHECK(hold.shown() == BankActivity::Clip);
    CHECK_FALSE(hold.update(-30.0f, 1000)); // sigue rojo: una saturación breve se ve
    CHECK(hold.shown() == BankActivity::Clip);
    CHECK_FALSE(hold.update(-30.0f, 2199));
    CHECK(hold.update(-30.0f, 2200)); // pasaron 2 s desde la última vez
    CHECK(hold.shown() == BankActivity::Signal);
    CHECK(hold.update(kMinDb, 2300));
    CHECK(hold.shown() == BankActivity::Silent);
}

TEST_CASE("ws225a marks: a single symbol for a mute or a solo in a bank, and accessible names", "[ws225a][logic]")
{
    auto list = inputs(13);
    const auto banks = computeBanks(list);
    CHECK_FALSE(marksOf(banks[1], list).any());
    CHECK(markGlyph({}).empty());
    list[7].mute = true; // canal 8: está en el banco 2
    CHECK(marksOf(banks[1], list).mute);
    CHECK_FALSE(marksOf(banks[0], list).any());
    CHECK(markGlyph(marksOf(banks[1], list)) == "M");
    list[8].solo = true;
    CHECK(markGlyph(marksOf(banks[1], list)) == "S"); // el solo manda sobre el mute
    CHECK(markGlyph({false, true}) == "S");

    CHECK(bankAccessibleName(banks[0], BankActivity::Signal, {}, false) == "Banco 1 a 6, con se\xC3\xB1"
                                                                           "al");
    CHECK(bankAccessibleName(banks[0], BankActivity::Clip, {}, false) == "Banco 1 a 6, saturando");
    CHECK(bankAccessibleName(banks[1], BankActivity::Silent, {true, true}, false) == "Banco 7 a 12, sin se\xC3\xB1"
                                                                                     "al, con solo, con mute");
    CHECK(bankAccessibleName(banks[0], BankActivity::Signal, {}, true) == "Banco 1 a 6, con se\xC3\xB1"
                                                                          "al, seleccionado");
    CHECK(bankAccessibleName(banks.back(), BankActivity::Silent, {}, false) == "Todos los canales, vista general");
}

TEST_CASE("ws225a prefs: rackBank is saved, read back and an old file gives the first bank", "[ws225a][prefs]")
{
    TempDir dir;
    {
        UiPrefs prefs(dir.path);
        CHECK_FALSE(prefs.load()); // no hay archivo
        CHECK_FALSE(prefs.rackBank.has_value());
        prefs.rackBank = "grp:14:1";
        REQUIRE(prefs.save());
    }
    {
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        REQUIRE(prefs.rackBank.has_value());
        CHECK(*prefs.rackBank == "grp:14:1");
    }
    // Un archivo antiguo (sin `rackBank`) y uno con el valor de otro tipo: sin fijar, así que el primero.
    for (const char* text :
         {"{\"version\":1,\"theme\":\"dark\"}", "{\"version\":1,\"rackBank\":3}", "{\"version\":1,\"rackBank\":\"\"}"})
    {
        std::ofstream(dir.path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc) << text;
        UiPrefs prefs(dir.path);
        REQUIRE(prefs.load());
        CHECK_FALSE(prefs.rackBank.has_value());
        const auto banks = computeBanks(inputs(13));
        CHECK(resolveBankId(banks, prefs.rackBank.value_or("")) == banks.front().id);
    }
    // Un archivo dañado no rompe nada.
    std::ofstream(dir.path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc) << "{ no es json";
    UiPrefs broken(dir.path);
    CHECK_FALSE(broken.load());
    CHECK_FALSE(broken.rackBank.has_value());
}
