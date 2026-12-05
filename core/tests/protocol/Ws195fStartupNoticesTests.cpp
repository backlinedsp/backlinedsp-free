// Tests de WS-195 (f, tras QA): los avisos de carga de la sesion de ARRANQUE (`--session`, la asociacion de `.wstage`,
// la sesion reciente) llegan a los clientes que se conectan despues, una vez por conexion; los clientes ya conectados
// los reciben como siempre; cargar otra sesion o crear una nueva sustituye la lista. Motor real en proceso con audio
// simulado y carpeta de datos propia (nunca el puerto 9470, ningun dispositivo, ningun escaner). Nombres de TEST_CASE
// en ASCII.

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
namespace fs = std::filesystem;

namespace
{
constexpr const char* kCode = "session.foreignDataKept";

std::string fixtureText(const char* name)
{
    std::ifstream in(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / name, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Un motor que ARRANCA con la sesion `file` (copiada a su carpeta de datos), como `--session`.
struct StartupEngine
{
    explicit StartupEngine(const char* fixture)
        : engine(
              routingSession(),
              [this](EngineOptions& options)
              {
                  options.autosave = false;
                  options.sessionFile = file;
              },
              [this, fixture](const fs::path& dir)
              {
                  file = dir / "arranque.wstage";
                  std::ofstream out(file, std::ios::binary);
                  out << fixtureText(fixture);
              })
    {
    }
    fs::path file;
    TestEngine engine;
};

/// Avisos `kCode` que un cliente recibe en `window` (lo que llega tras el `state.full` de su conexion).
std::vector<Notice> noticesOf(EngineClient& client, std::chrono::milliseconds window = std::chrono::milliseconds(1200))
{
    std::vector<Notice> found;
    const auto deadline = std::chrono::steady_clock::now() + window;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const auto message = client.receive(std::chrono::milliseconds(100));
        if (message)
            if (const auto* notice = std::get_if<Notice>(&*message); notice && notice->code == kCode)
                found.push_back(*notice);
    }
    return found;
}

bool connectTo(EngineClient& client, const TestEngine& e)
{
    EngineClient::Options options;
    options.port = e.started.port;
    options.token = e.discovery->token;
    return client.connect(options);
}

const std::string kExpected =
    "Esta sesi\xC3\xB3n trae cosas de otra versi\xC3\xB3n de BacklineDSP (m\xC3\xA1s nueva, o la Pro) que esta no usa: "
    "2 "
    "asignaciones de control, 6 piezas de ruteo y otros ajustes. No se aplican, pero se guardan tal cual. Si cambias "
    "el ruteo "
    "de un canal que las tiene, las de ese canal se pierden.";
} // namespace

TEST_CASE("ws195f startup: the client that connects after a startup session gets the load notice once",
          "[ws195f][engine][startup]")
{
    StartupEngine s("ws195-future-full.backline");
    const auto notices = noticesOf(s.engine.client);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].level == NoticeLevel::Warning);
    CHECK(notices[0].message == kExpected);
    CHECK(notices[0].loadId == 1); // la sesion de arranque es la primera carga del motor
}

TEST_CASE("ws195f startup: a second client also gets it and a reconnecting client gets it again from the engine",
          "[ws195f][engine][startup]")
{
    StartupEngine s("ws195-future-full.backline");
    const auto first = noticesOf(s.engine.client);
    REQUIRE(first.size() == 1);

    EngineClient second;
    REQUIRE(connectTo(second, s.engine));
    const auto seconds = noticesOf(second);
    REQUIRE(seconds.size() == 1);
    CHECK(seconds[0].message == kExpected);
    CHECK(seconds[0].loadId == first[0].loadId); // la misma carga: el mismo identificador
    second.close();

    // El primero se reconecta: el motor se lo manda otra vez (la fuente de la interfaz es la que no lo repite en
    // pantalla).
    s.engine.client.close();
    EngineClient again;
    REQUIRE(connectTo(again, s.engine));
    const auto reconnected = noticesOf(again);
    REQUIRE(reconnected.size() == 1);
    CHECK(reconnected[0].loadId ==
          first[0].loadId); // es el mismo aviso: la fuente de la interfaz lo reconoce y no lo repite
}

TEST_CASE("ws195f startup: a session without anything unknown sends no load notice to a late client",
          "[ws195f][engine][startup]")
{
    StartupEngine s("ws195-golden-known.backline");
    CHECK(noticesOf(s.engine.client).empty());
    EngineClient late;
    REQUIRE(connectTo(late, s.engine));
    CHECK(noticesOf(late).empty());
}

TEST_CASE("ws195f startup: loading another session replaces the notices a new client receives",
          "[ws195f][engine][startup]")
{
    StartupEngine s("ws195-future-full.backline");
    const auto startup = noticesOf(s.engine.client);
    REQUIRE(startup.size() == 1);

    // Cargar una sesion SIN avisos: un cliente nuevo ya no recibe los antiguos.
    const auto known = s.engine.dataDir.path / "conocida.wstage";
    {
        std::ofstream out(known, std::ios::binary);
        out << fixtureText("ws195-golden-known.backline");
    }
    REQUIRE(s.engine.call(SessionLoad{known.generic_string()}).ok);
    EngineClient late;
    REQUIRE(connectTo(late, s.engine));
    CHECK(noticesOf(late).empty());

    // Cargar otra CON aviso: un cliente nuevo recibe el de esa carga (uno solo).
    const auto future = s.engine.dataDir.path / "futura.wstage";
    {
        std::ofstream out(future, std::ios::binary);
        out << fixtureText("ws195-e-future.backline");
    }
    REQUIRE(s.engine.call(SessionLoad{future.generic_string()}).ok);
    EngineClient later;
    REQUIRE(connectTo(later, s.engine));
    const auto notices = noticesOf(later);
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].loadId > startup[0].loadId); // otra carga: otro identificador, mayor
    CHECK(notices[0].message.find("1 pieza de ruteo") ==
          std::string::npos); // la de e trae 6 piezas y ningun otro ajuste
    CHECK(notices[0].message.find("6 piezas de ruteo") != std::string::npos);

    // Una sesion nueva vacia la lista.
    REQUIRE(s.engine.call(SessionNew{}).ok);
    EngineClient afterNew;
    REQUIRE(connectTo(afterNew, s.engine));
    CHECK(noticesOf(afterNew).empty());
}
