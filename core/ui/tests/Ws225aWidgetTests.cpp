// WS-225 (a): bancos de seis faders sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en el
// escritorio, ninguna entrada simulada del SO, ningún dispositivo). Cubre: el Rack sin barra idéntico al de hoy (CA3),
// con 13 canales y un grupo la barra y las seis tiras iguales en Normal y Táctil a 1366 y 1920 (CA2), un toque en un
// botón con el orden real de eventos de JUCE (mouseDown y mouseUp) que cambia de banco y lo recuerda entre sesiones
// (CA4, también con SHOW), «Todos» con la disposición de hoy, el punto de actividad con los niveles del MockEngine
// (CA5), el banco de grupo y su cambio al tocar un «Va a» (CA6), la misma tira lógica en dos bancos y las acciones de
// la tira dentro de un banco (CA7) y los nombres accesibles (CA8). Nombres de TEST_CASE sólo ASCII; etiqueta [ws225a].

#include "ChainTestSupport.h"
#include "backlinedsp/ui/RackView.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr std::uint32_t kGroup = 14;
constexpr std::uint32_t kFx = 15;

/// 13 canales de entrada («Canal 1»…«Canal 13»), el grupo «Bateria» (ch14: recibe los canales 3, 4, 5 y 9) y un bus de
/// efecto «Reverb» (ch15).
SessionModel session(int inputs = 13, bool withGroup = true)
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    for (int i = 1; i <= inputs; ++i)
    {
        auto c = makeChannel(static_cast<std::uint32_t>(i), ("Canal " + std::to_string(i)).c_str(), i, 1);
        if (withGroup && (i == 3 || i == 4 || i == 5 || i == 9))
            c.outBus = ChannelId{kGroup};
        s.channels.push_back(c);
    }
    if (withGroup)
    {
        auto group = makeChannel(kGroup,
                                 "Bater\xC3\xAD"
                                 "a",
                                 0, 1);
        group.kind = ChannelKind::Bus;
        group.busRole = BusRole::Group;
        s.channels.push_back(group);
        auto fx = makeChannel(kFx, "Reverb", 0, 1);
        fx.kind = ChannelKind::Bus;
        s.channels.push_back(fx);
    }
    s.nextId.ch = 16;
    s.nextId.pl = 1;
    return s;
}

struct TempDir
{
    explicit TempDir(const char* name)
    {
        path = std::filesystem::temp_directory_path() / (std::string("ws225a-") + name);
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

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768, int inputs = 13,
                 bool withGroup = true, const std::filesystem::path& prefsDir = {})
        : density(d)
    {
        engine = std::make_unique<MockEngine>(session(inputs, withGroup), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        if (!prefsDir.empty())
            rack->setUiPrefsDirectory(prefsDir);
        rack->setSize(width, height);
    }
    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;

    /// Un toque como lo entrega JUCE: mouseDown y mouseUp en el centro del botón.
    void tap(juce::Component& c)
    {
        const auto centre = c.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&](int clicks)
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), centre, juce::ModifierKeys(),
                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, centre, now, clicks, false);
        };
        c.mouseDown(event(1));
        c.mouseUp(event(1));
    }
    void tapBank(const std::string& id)
    {
        auto* b = rack->bankBar().button(id);
        REQUIRE(b != nullptr);
        REQUIRE(b->isVisible());
        tap(*b);
    }
    ChannelColumn* columnOf(std::uint32_t channel)
    {
        for (int i = 0; i < static_cast<int>(rack->grid().strips.size()) + 20; ++i)
        {
            if (i >= rack->columnCount())
                break;
            if (rack->column(i)->channelId().value == channel)
                return rack->column(i);
        }
        return nullptr;
    }
    std::vector<std::uint32_t> visibleChannels()
    {
        std::vector<std::uint32_t> ids;
        for (int i = 0; i < rack->columnCount(); ++i)
            if (rack->column(i)->isVisible())
                ids.push_back(rack->column(i)->channelId().value);
        return ids;
    }
};

std::vector<std::string> bankLabels(RackView& rack)
{
    std::vector<std::string> out;
    for (const auto& b : rack.banks())
        out.push_back(b.label);
    return out;
}
} // namespace

TEST_CASE("ws225a widget: with 4 channels there is no bar and the Rack is today's", "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig(Density::Normal, 1366, 768, 4, false);
    CHECK_FALSE(rig.rack->bankBarShown());
    CHECK_FALSE(rig.rack->bankBar().isVisible());
    CHECK_FALSE(rig.rack->bankMode());
    const auto today = layoutRackGrid(layoutFor(Density::Normal, currentTextScale()),
                                      rig.rack->rackViewport().getWidth(), rig.rack->rackViewport().getHeight(), 4, 2);
    CHECK(rig.rack->grid().strips == today.strips);
    CHECK(rig.rack->grid().output == today.output);
    CHECK(rig.rack->grid().rows == 1);
    for (int i = 0; i < rig.rack->columnCount(); ++i)
        CHECK(rig.rack->column(i)->isVisible());
    CHECK(rig.visibleChannels().size() == 4);
    // La salida «Σ» en la misma fila.
    CHECK(rig.rack->outputSection().getY() == rig.rack->grid().output.y);
}

TEST_CASE("ws225a widget: with 13 channels and a group the bar appears on the left with six equal strips",
          "[ws225a][widget]")
{
    JuceFixture juce;
    struct Case
    {
        Density density;
        int width;
        int height;
        int strip;
        int size; ///< WS-225 (a2): seis por banco; en Táctil a 1366, cinco (el nombre no cabría con seis)
    };
    for (const auto& c : {Case{Density::Normal, 1366, 768, 175, 6}, Case{Density::Normal, 1920, 1080, 267, 6},
                          Case{Density::Touch, 1366, 768, 195, 5}, Case{Density::Touch, 1920, 1080, 253, 6}})
    {
        INFO("densidad " << (c.density == Density::Touch ? "tactil" : "normal") << " ancho " << c.width);
        Rig rig(c.density, c.width, c.height);
        auto& rack = *rig.rack;
        const auto m = layoutFor(c.density, currentTextScale());
        REQUIRE(rack.bankBarShown());
        REQUIRE(rack.bankMode());
        CHECK(rack.bankBar().isVisible());
        const std::string dash = "\xE2\x80\x93";
        const std::vector<std::string> expectedLabels = c.size == 6 ? std::vector<std::string>{"1" + dash + "6",
                                                                                               "7" + dash + "12",
                                                                                               "13",
                                                                                               "Bater\xC3\xAD"
                                                                                               "a",
                                                                                               "Buses",
                                                                                               "Todos"}
                                                                    : std::vector<std::string>{"1" + dash + "5",
                                                                                               "6" + dash + "10",
                                                                                               "11" + dash + "13",
                                                                                               "Bater\xC3\xAD"
                                                                                               "a",
                                                                                               "Buses",
                                                                                               "Todos"};
        CHECK(bankLabels(rack) == expectedLabels);
        CHECK(rack.bankSize() == c.size);
        CHECK(rack.selectedBankId() == "num:1");
        // La barra está a la izquierda, de alto completo y sin tocar el visor de tiras ni la salida.
        const auto bar = rack.bankBar().getBounds();
        CHECK(bar.getX() == m.margin);
        CHECK(bar.getWidth() == bankBarWidth(m));
        const auto viewport = rack.rackViewport().getBounds();
        CHECK(bar.getRight() <= viewport.getX());
        CHECK_FALSE(rack.scrollsHorizontally());
        CHECK_FALSE(rack.scrollsVertically());
        // Seis tiras del mismo ancho exacto, en una fila, con el fader de alto completo.
        const auto& grid = rack.grid();
        REQUIRE(static_cast<int>(grid.strips.size()) == c.size);
        std::vector<ChannelColumn*> shown;
        for (int i = 0; i < rack.columnCount(); ++i)
            if (rack.column(i)->isVisible())
                shown.push_back(rack.column(i));
        REQUIRE(static_cast<int>(shown.size()) == c.size);
        for (auto* col : shown)
        {
            CHECK(col->getWidth() == c.strip);
            CHECK(col->getHeight() == grid.rowHeight);
            CHECK(col->getY() == m.gap);
            CHECK(col->getHeight() > 0);
        }
        // En orden y sin solaparse.
        for (std::size_t i = 1; i < shown.size(); ++i)
            CHECK(shown[i]->getX() >= shown[i - 1]->getRight() + m.gap);
        // La salida a la derecha, tras las seis, sin tocar la barra.
        const auto outRight = rack.outputSection().getBounds();
        CHECK(outRight.getX() > shown.back()->getRight());
        CHECK(outRight.getRight() <= viewport.getWidth());
        // Nada se sale del visor.
        for (auto* col : shown)
            CHECK(col->getRight() <= viewport.getWidth());
    }
}

TEST_CASE("ws225a widget: a tap changes the bank, shows its channels and the group bank puts the group last",
          "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{1, 2, 3, 4, 5, 6});
    CHECK(rack.bankBar().button("num:1")->isSelected());

    rig.tapBank("num:2");
    CHECK(rack.selectedBankId() == "num:2");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{7, 8, 9, 10, 11, 12});
    CHECK(rack.bankBar().button("num:2")->isSelected());
    CHECK_FALSE(rack.bankBar().button("num:1")->isSelected());

    rig.tapBank("num:3"); // un solo canal: la tira ocupa la primera posición
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{13});
    CHECK(rig.columnOf(13)->getX() == rack.grid().strips.front().x);
    CHECK(rig.columnOf(13)->getWidth() == rack.grid().strips.front().w); // el mismo ancho que con seis

    // Baterí" "a: los cuatro canales, un hueco y la tira del grupo en la sexta posición.
    rig.tapBank("grp:" + std::to_string(kGroup) + ":1");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{3, 4, 5, 9, kGroup});
    CHECK(rig.columnOf(kGroup)->getX() == rack.grid().strips[5].x);
    CHECK(rig.columnOf(3)->getX() == rack.grid().strips[0].x);
    CHECK(rig.columnOf(9)->getX() == rack.grid().strips[3].x);
    REQUIRE(rack.bankHoles().size() == 1); // la posición libre entre «Aéreos» y la tira del grupo
    CHECK(rack.bankHoles().front().getX() == rack.grid().strips[4].x);
    CHECK(rack.bankHoles().front().getWidth() == rack.grid().strips[4].w);

    // «Buses»: el bus de efecto.
    rig.tapBank("buses:1");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{kFx});
    CHECK(rack.bankHoles().empty());

    // «Todos»: la vista general de medidores (WS-225 b), ninguna tira de seis a la vista.
    rig.tapBank("all");
    CHECK(rack.selectedBankId() == "all");
    CHECK_FALSE(rack.bankMode());
    CHECK(rack.overviewMode());
    CHECK(rack.bankBarShown()); // la barra sigue para volver a un banco
    CHECK(rig.visibleChannels().empty());
    CHECK(rack.overview().isVisible());

    // Y de vuelta a un banco.
    rig.tapBank("num:1");
    CHECK(rack.bankMode());
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{1, 2, 3, 4, 5, 6});
}

TEST_CASE("ws225a widget: the chosen bank is remembered between sessions and falls back to the first",
          "[ws225a][widget]")
{
    JuceFixture juce;
    TempDir dir("remember");
    {
        Rig rig(Density::Normal, 1366, 768, 13, true, dir.path);
        CHECK(rig.rack->selectedBankId() == "num:1"); // sin archivo: el primero
        rig.tapBank("grp:" + std::to_string(kGroup) + ":1");
        CHECK(rig.rack->selectedBankId() == "grp:14:1");
    }
    {
        // Otra sesión de la app: el mismo banco, sin tocar nada.
        Rig rig(Density::Normal, 1366, 768, 13, true, dir.path);
        CHECK(rig.rack->selectedBankId() == "grp:14:1");
        CHECK(rig.rack->bankBar().button("grp:14:1")->isSelected());
        CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{3, 4, 5, 9, kGroup});
    }
    {
        // Se quitó el grupo: el banco guardado ya no existe y se cae al primero (sin borrar la preferencia).
        Rig rig(Density::Normal, 1366, 768, 13, false, dir.path);
        REQUIRE(rig.rack->bankBarShown());
        CHECK(rig.rack->selectedBankId() == "num:1");
        CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{1, 2, 3, 4, 5, 6});
    }
    {
        // Un `ui-prefs.json` antiguo, sin la clave: el primero.
        std::ofstream(dir.path / UiPrefs::kFileName, std::ios::binary | std::ios::trunc)
            << "{\"version\":1,\"theme\":\"dark\"}";
        Rig rig(Density::Normal, 1366, 768, 13, true, dir.path);
        CHECK(rig.rack->selectedBankId() == "num:1");
    }
}

TEST_CASE("ws225a widget: changing bank works with SHOW and does not touch the engine", "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    const int commandsBefore = rig.engine->commandCount();
    rig.tapBank("num:2");
    CHECK(rig.rack->selectedBankId() == "num:2");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{7, 8, 9, 10, 11, 12});
    rig.tapBank("grp:14:1");
    CHECK(rig.rack->selectedBankId() == "grp:14:1");
    CHECK(rig.engine->commandCount() == commandsBefore); // un banco es sólo vista: ninguna orden al motor
    CHECK(rig.engine->state().showMode);
}

TEST_CASE("ws225a widget: the activity dot shows silence, signal and red with the levels the Rack already gets",
          "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    auto* first = rack.bankBar().button("num:1");
    auto* second = rack.bankBar().button("num:2");
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    // Sin ningun nivel todavia: todo hueco.
    rack.updateBankActivity();
    CHECK(first->activity() == BankActivity::Silent);
    // El canal 13 (banco 3) en mute: su banco queda en silencio; los otros, con senal (verde o rojo si saturan).
    REQUIRE(rig.engine->setMute(ChannelId{13}, true) == CommandResult::Ok);
    rig.engine->update(1.2);
    rack.updateBankActivity();
    CHECK(first->activity() != BankActivity::Silent);
    CHECK(second->activity() != BankActivity::Silent);
    CHECK(rack.bankBar().button("num:3")->activity() == BankActivity::Silent);
    // Todo el banco 2 en mute.
    for (std::uint32_t ch = 7; ch <= 12; ++ch)
        REQUIRE(rig.engine->setMute(ChannelId{ch}, true) == CommandResult::Ok);
    rig.engine->update(1.3);
    rack.updateBankActivity();
    // La marca de mute aparece en el botón del banco que no se ve: «M».
    CHECK(second->glyph() == "M");
    CHECK(first->glyph().empty());
    // Un solo en otro banco: «S» en el botón del banco 3, que no se ve (manda sobre el mute del banco 2: éste sigue en
    // «M»).
    REQUIRE(rig.engine->setSolo(ChannelId{13}, true) == CommandResult::Ok);
    rack.updateBankActivity();
    CHECK(rack.bankBar().button("num:3")->glyph() == "S");
    CHECK(rack.bankBar().button("num:2")->glyph() == "M");
    // El banco a la vista no lleva marca: sus tiras ya la enseñan.
    rig.tapBank("num:3");
    rack.updateBankActivity();
    CHECK(rack.bankBar().button("num:3")->glyph().empty());
    CHECK(rack.bankBar().button("num:2")->glyph() == "M");
    rig.tapBank("num:1");
    REQUIRE(rig.engine->setSolo(ChannelId{13}, false) == CommandResult::Ok);
    REQUIRE(rig.engine->setMute(ChannelId{13}, false) == CommandResult::Ok);
    for (std::uint32_t ch = 7; ch <= 12; ++ch)
        REQUIRE(rig.engine->setMute(ChannelId{ch}, false) == CommandResult::Ok);

    // Rojo: ganancia máxima en el banco 1 y niveles hasta que algún pico toque 0 dBFS.
    for (std::uint32_t ch = 1; ch <= 6; ++ch)
        REQUIRE(rig.engine->setTrimDb(ChannelId{ch}, 12.0f) == CommandResult::Ok);
    bool clipped = false;
    for (double t = 1.5; t < 12.0 && !clipped; t += 0.25)
    {
        rig.engine->update(t);
        rack.updateBankActivity();
        clipped = first->activity() == BankActivity::Clip;
    }
    CHECK(clipped);
    // Una saturación breve no desaparece en el siguiente nivel: se retiene (2 s).
    rig.engine->update(12.3);
    rack.updateBankActivity();
    CHECK(first->activity() == BankActivity::Clip);
}

TEST_CASE("ws225a widget: accessible names tell the bank, its activity and whether it is selected", "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    rig.engine->update(1.2);
    rack.updateBankActivity();
    auto* first = rack.bankBar().button("num:1");
    REQUIRE(first != nullptr);
    CHECK(first->getTitle().startsWith("Banco 1 a 6, con se"));
    CHECK(first->getTitle().endsWith("seleccionado"));
    CHECK(rack.bankBar().button("num:2")->getTitle().startsWith("Banco 7 a 12, "));
    CHECK_FALSE(rack.bankBar().button("num:2")->getTitle().endsWith("seleccionado"));
    CHECK(rack.bankBar()
              .button("grp:14:1")
              ->getTitle()
              .startsWith(juce::String::fromUTF8("Banco Bater\xC3\xAD"
                                                 "a, ")));
    CHECK(rack.bankBar().button("all")->getTitle().startsWith("Todos los canales"));
    CHECK(rack.bankBar().getTitle() == "Bancos de canales");
    // Los botones se pueden tocar con el foco de teclado (Enter/Espacio) y miden lo que un objetivo táctil.
    const auto m = layoutFor(Density::Normal, currentTextScale());
    for (int i = 0; i < rack.bankBar().buttonCount(); ++i)
    {
        CHECK(rack.bankBar().button(i)->getHeight() >= m.ctl);
        CHECK(rack.bankBar().button(i)->getWantsKeyboardFocus());
    }
}

TEST_CASE("ws225a widget: changing a 'Va a' updates the group bank without losing the chosen bank", "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    rig.tapBank("grp:14:1");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{3, 4, 5, 9, kGroup});
    // El canal 1 pasa a salir por el grupo: aparece en su banco y el banco elegido sigue siendo ese.
    REQUIRE(rig.engine->setChannelOutBus(ChannelId{1}, ChannelId{kGroup}) == CommandResult::Ok);
    CHECK(rack.selectedBankId() == "grp:14:1");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{1, 3, 4, 5, 9, kGroup});
    CHECK(rack.bankHoles().empty());
    // Y al sacar el 3 y el 4 del grupo, se va de él sin cambiar de banco.
    REQUIRE(rig.engine->setChannelOutBus(ChannelId{3}, ChannelId{}) == CommandResult::Ok);
    REQUIRE(rig.engine->setChannelOutBus(ChannelId{4}, ChannelId{}) == CommandResult::Ok);
    CHECK(rack.selectedBankId() == "grp:14:1");
    CHECK(rig.visibleChannels() == std::vector<std::uint32_t>{1, 5, 9, kGroup});
    CHECK(rack.bankHoles().size() == 2);
}

TEST_CASE("ws225a widget: a group with more than five channels splits and the group strip ends each part",
          "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    for (std::uint32_t ch : {1u, 2u, 6u})
        REQUIRE(rig.engine->setChannelOutBus(ChannelId{ch}, ChannelId{kGroup}) == CommandResult::Ok);
    // 7 miembros: 5 + 2.
    const auto labels = bankLabels(rack);
    CHECK(std::find(labels.begin(), labels.end(),
                    "Bater\xC3\xAD"
                    "a 1") != labels.end());
    CHECK(std::find(labels.begin(), labels.end(),
                    "Bater\xC3\xAD"
                    "a 2") != labels.end());
    rig.tapBank("grp:14:2");
    CHECK(rig.visibleChannels().size() == 3); // dos miembros y la tira del grupo
    CHECK(rig.columnOf(kGroup)->getX() == rack.grid().strips[5].x);
    rig.tapBank("grp:14:1");
    CHECK(rig.visibleChannels().size() == 6);
    CHECK(rig.columnOf(kGroup)->getX() == rack.grid().strips[5].x);
}

TEST_CASE("ws225a widget: a strip works the same inside a bank and a channel in two banks is the same strip",
          "[ws225a][widget]")
{
    JuceFixture juce;
    Rig rig;
    auto& rack = *rig.rack;
    // El canal 3 está en el banco 1 y en «Baterí" "a»: la misma columna lógica.
    auto* inFirst = rig.columnOf(3);
    REQUIRE(inFirst != nullptr);
    CHECK(rack.columnCount() == 15); // una columna por canal, no por banco
    rig.tapBank("grp:14:1");
    auto* inGroup = rig.columnOf(3);
    CHECK(inGroup == inFirst);
    CHECK(inGroup->isVisible());

    // Mute desde la tira dentro del banco de grupo: llega al motor y se refleja en el otro banco.
    inGroup->muteToggle().toggle();
    CHECK(rig.engine->state().channels[2].mute);
    CHECK(inGroup->muteToggle().isActive());
    rig.tapBank("num:1");
    CHECK(rig.columnOf(3)->muteToggle().isActive());
    CHECK(rig.columnOf(3)->isVisible());

    // El fader de un canal del segundo banco llega al motor.
    rig.tapBank("num:2");
    auto* eight = rig.columnOf(8);
    REQUIRE(eight != nullptr);
    CHECK(eight->isVisible());
    eight->fader().setValueDb(-6.0f, true);
    CHECK(rig.engine->state().channels[7].gainDb == -6.0f);
    // Un canal que no está a la vista no se ve ni cuenta para el reparto de la fila.
    CHECK_FALSE(rig.columnOf(1)->isVisible());
}

TEST_CASE("ws225a widget: the Rack is rebuilt coherently when channels are added or removed", "[ws225a][widget]")
{
    JuceFixture juce;
    // Con 5 canales no hay barra; al añadir hasta 7 aparece; al volver a 5, desaparece y todas las tiras vuelven.
    Rig rig(Density::Normal, 1366, 768, 5, false);
    auto& rack = *rig.rack;
    CHECK_FALSE(rack.bankBarShown());
    REQUIRE(rig.engine->addChannel("Canal 6") == CommandResult::Ok);
    REQUIRE(rig.engine->addChannel("Canal 7") == CommandResult::Ok);
    CHECK(rack.columnCount() == 7);
    CHECK(rack.bankBarShown());
    CHECK(rig.visibleChannels().size() == 6);
    CHECK(rack.bankBar().isVisible());
    const auto added = rig.engine->state().channels.back().id;
    REQUIRE(rig.engine->removeChannel(added) == CommandResult::Ok);
    REQUIRE(rig.engine->removeChannel(rig.engine->state().channels.back().id) == CommandResult::Ok);
    CHECK(rack.columnCount() == 5);
    CHECK_FALSE(rack.bankBarShown());
    CHECK_FALSE(rack.bankBar().isVisible());
    CHECK(rig.visibleChannels().size() == 5);
}
