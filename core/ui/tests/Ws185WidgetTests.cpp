// WS-185: un envio creado desde la Cadena nace cerrado (kNewSendClosedDb) y la senal no se duplica en la PA. Sin
// ventana, con MockEngine. Solo ASCII.

#include "ChainTestSupport.h"
#include "SliderTestSupport.h"
#include "backlinedsp/ui/ChainView.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace chain_test;

namespace
{
struct Ws185Fixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Ws185Screen
{
    explicit Ws185Screen(MockEngine& e, ChannelId channel) : engine(e), view(e)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            if (r == CommandResult::Ok)
                okText = text;
        };
        view.setChannel(channel);
    }
    ~Ws185Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    ChainView view;
    CommandResult last = CommandResult::Ok;
    juce::String okText;
};

std::vector<const SendModel*> allSends(const MockEngine& e)
{
    std::vector<const SendModel*> out;
    for (const auto& c : e.session().channels)
        for (const auto& s : c.sends)
            out.push_back(&s);
    return out;
}

/// Ningun envio esta abierto salvo los que el usuario subio a mano (`raised`): nada alimenta un bus sin que lo pida.
bool noUnrequestedOpenSend(const MockEngine& e, const std::set<std::uint64_t>& raised)
{
    for (const auto* s : allSends(e))
        if (s->gainDb > kNewSendClosedDb && raised.count(s->id.value) == 0)
            return false;
    return true;
}
} // namespace

// WS-163 (b): antes («+ Envio» de la barra) todo envio creado por la vista nacia cerrado y el tecnico lo subia a mano.
// Ahora la fila del bus en la columna esta a -inf y NO existe en el motor: el envio se crea al soltar su fader, con el
// nivel en el que se suelta (ADR-0013 decision 2). Nada crea un envio abierto sin que el tecnico suba esa fila.
TEST_CASE_METHOD(Ws185Fixture, "ws185 send created by the view reaches the engine with the released level",
                 "[ws185][ui][chain]")
{
    auto engine = makeEngine();
    Ws185Screen s(*engine, ch(1));
    auto* row = s.view.column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    CHECK_FALSE(row->data().exists());
    CHECK(row->data().gainDb == kMinDb);
    CHECK(allSends(*engine).empty()); // la fila a -inf no es un envio cerrado: no existe

    // Tocar sin subir (soltar en -inf), M y Post/Pre sobre una fila sin envio: no crean nada.
    dragSliderToX(row->fader, row->fader.xForDb(kMinDb));
    row->mute.onClick();
    row->pre.onClick();
    CHECK(allSends(*engine).empty());

    // Soltar en -12 dB: UN envio post-fader a -12 dB (ni cerrado ni a 0 dB).
    dragSliderToX(row->fader, row->fader.xForDb(-12.0f));
    REQUIRE(s.last == CommandResult::Ok);
    REQUIRE(engine->session().channels[0].sends.size() == 1);
    const auto& post = engine->session().channels[0].sends.front();
    CHECK(std::abs(post.gainDb + 12.0f) < 0.05f);
    CHECK(post.gainDb > kNewSendClosedDb);
    CHECK_FALSE(post.pre);
    CHECK_FALSE(post.mute);
    CHECK(s.view.state().sends.front().gainDb == post.gainDb);
}

TEST_CASE_METHOD(Ws185Fixture, "ws185 shared reverb walkthrough never leaves an open send feeding a bus",
                 "[ws185][ui][chain]")
{
    auto engine = makeEngine();
    Ws185Screen s(*engine, ch(1));
    std::set<std::uint64_t> raised;
    CHECK(noUnrequestedOpenSend(*engine, raised));

    // Paso 1: abrir la Cadena de dos canales y recorrer la columna no crea ningun envio.
    REQUIRE(s.view.column().rowCount() == 1);
    s.view.setChannel(ch(2));
    REQUIRE(s.view.column().rowCount() == 1);
    s.view.setChannel(ch(1));
    CHECK(allSends(*engine).empty());
    CHECK(noUnrequestedOpenSend(*engine, raised));

    // Paso 2: el tecnico sube la fila del canal 1 hacia el bus: ese envio es el unico abierto y lo pidio el.
    auto* row = s.view.column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    dragSliderToX(row->fader, row->fader.xForDb(-12.0f));
    REQUIRE(allSends(*engine).size() == 1);
    raised.insert(allSends(*engine).front()->id.value);
    CHECK(noUnrequestedOpenSend(*engine, raised));

    // Paso 3: un segundo canal envia al mismo bus desde su propia columna (su fila tambien nace a -inf).
    s.view.setChannel(ch(2));
    auto* row2 = s.view.column().rowFor(ch(3));
    REQUIRE(row2 != nullptr);
    CHECK_FALSE(row2->data().exists());
    CHECK(allSends(*engine).size() == 1);
    dragSliderToX(row2->fader, row2->fader.xForDb(-15.0f));
    REQUIRE(allSends(*engine).size() == 2);
    raised.insert(engine->session().channels[1].sends.front().id.value);
    CHECK(noUnrequestedOpenSend(*engine, raised));

    // Paso 4: bajar el envio del canal 1 a mano lo deja donde se suelta; el del canal 2 no se toca.
    s.view.setChannel(ch(1));
    row = s.view.column().rowFor(ch(3));
    REQUIRE(row != nullptr);
    dragSliderToX(row->fader, row->fader.xForDb(-6.0f));
    CHECK(std::abs(engine->session().channels[0].sends.front().gainDb + 6.0f) < 0.05f);
    CHECK(std::abs(engine->session().channels[1].sends.front().gainDb + 15.0f) < 0.05f);
    CHECK(noUnrequestedOpenSend(*engine, raised));
    CHECK(allSends(*engine).size() == 2);
}

TEST_CASE_METHOD(Ws185Fixture, "ws185 existing sessions with sends at 0 dB load unchanged", "[ws185][ui][chain]")
{
    auto session = makeSession();
    SendModel a;
    a.id = makeNodeId(NodeSpace::Host, 50);
    a.toBus = ch(3);
    a.gainDb = 0.0f;
    SendModel b = a;
    b.id = makeNodeId(NodeSpace::Host, 51);
    b.pre = true;
    b.gainDb = -6.0f;
    session.channels[0].sends = {a, b};
    session.nextId.nd = 52;
    MockEngine engine(session, EditionLimits::unlimited());
    const auto& loaded = engine.session().channels[0].sends;
    REQUIRE(loaded.size() == 2);
    CHECK(loaded[0].gainDb == 0.0f);
    CHECK_FALSE(loaded[0].pre);
    CHECK(loaded[1].gainDb == -6.0f);
    CHECK(loaded[1].pre);
    // La vista tampoco los toca al mostrarlos.
    Ws185Screen s(engine, ch(1));
    REQUIRE(s.view.state().sends.size() == 2);
    CHECK(s.view.state().sends[0].gainDb == 0.0f);
    CHECK(s.view.state().sends[1].gainDb == -6.0f);
}

// CA3 por la ruta real de carga: texto JSON -> fichero .wstage -> loadSessionFile (la que usa la UI) -> MockEngine.
TEST_CASE_METHOD(Ws185Fixture, "ws185 session file with sends at 0 dB loads through the real loader",
                 "[ws185][ui][chain]")
{
    const char* text = R"({
  "format": "backlinedsp.session", "schemaVersion": 1,
  "id": "3253b3eb-8300-4ab1-8bbc-6f3c512f5e49", "name": "Compat WS-185",
  "savedWith": { "app": "BacklineDSP Free", "version": "0.1.0", "os": "windows" },
  "audio": { "sampleRate": 48000, "bufferSize": 64 },
  "channels": [
    { "id": "ch1", "name": "Voz", "in": [1], "out": [1], "gainDb": 0.0, "mute": false, "chain": [],
      "sends": [ { "id": "nd1", "to": "ch2", "pre": false, "gainDb": 0.0, "mute": false },
                 { "id": "nd2", "to": "ch2", "pre": true, "gainDb": -6.0, "mute": false } ] },
    { "id": "ch2", "name": "Bus FX", "kind": "bus", "in": [], "out": [1], "gainDb": 0.0, "mute": false, "chain": [] }
  ],
  "plugins": []
})";
    const auto path = std::filesystem::temp_directory_path() / "ws185-compat.wstage";
    {
        std::ofstream f(path, std::ios::binary);
        f << text;
    }
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool loaded =
        MockEngine::loadFile(path, MockScenario::FixtureOnly, EditionLimits::unlimited(), engine, error);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    INFO(error);
    REQUIRE(loaded);
    const auto& sends = engine->session().channels[0].sends;
    REQUIRE(sends.size() == 2);
    CHECK(sends[0].gainDb == 0.0f);
    CHECK_FALSE(sends[0].pre);
    CHECK(sends[1].gainDb == -6.0f);
    CHECK(sends[1].pre);
    Ws185Screen s(*engine, ch(1));
    REQUIRE(s.view.state().sends.size() == 2);
    CHECK(s.view.state().sends[0].gainDb == 0.0f);
    CHECK(s.view.state().sends[1].gainDb == -6.0f);
}
