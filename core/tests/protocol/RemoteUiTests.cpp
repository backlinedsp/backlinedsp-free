// Tests del remoto web en el motor (WS-037): estaticos por HTTP en el mismo puerto, network.set / state.network, el
// limite de clientes remotos y las pruebas con la LAN abierta. Los tests que enlazan 0.0.0.0 (pueden hacer saltar el
// aviso del cortafuegos de Windows) solo corren con WS_LAN_TESTS=1.

#include "Ws025Support.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace std::chrono_literals;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
/// Carpeta temporal con un build de mentira del remoto y un archivo "secreto" fuera de ella.
struct UiFixture
{
    UiFixture()
    {
        std::random_device device;
        base = fs::temp_directory_path() / ("backlinedsp-ws037-" + std::to_string(device()));
        root = base / "dist";
        fs::create_directories(root / "assets");
        write(root / "index.html", "<!doctype html><html><body>BacklineDSP remoto</body></html>");
        write(root / "assets" / "app-1a2b3c.js", "console.log('remoto');");
        write(root / "assets" / "app-1a2b3c.css", "body{background:#101216}");
        write(root / "assets" / "logo.svg", "<svg xmlns='http://www.w3.org/2000/svg'/>");
        write(base / "secret.txt", "no deberia salir de dist");
    }

    ~UiFixture()
    {
        std::error_code ec;
        fs::remove_all(base, ec);
    }

    static void write(const fs::path& file, const std::string& text)
    {
        std::ofstream out(file, std::ios::binary);
        out << text;
    }

    fs::path base;
    fs::path root;
};

std::string headerOf(const HttpReply& reply, const std::string& name)
{
    const auto it = reply.headers.find(name);
    return it == reply.headers.end() ? std::string() : it->second;
}

bool lanTestsEnabled()
{
    return getEnv("WS_LAN_TESTS") == "1";
}

/// Primera direccion IPv4 no loopback publicada en `state.network.addresses`, o "".
std::string lanAddress(const json& state)
{
    const auto& addresses = state.at("network").at("addresses");
    return addresses.empty() ? std::string() : addresses.front().get<std::string>();
}
} // namespace

TEST_CASE("ws037 static: GET / and /assets serve the build with the right MIME type", "[remoteui][static]")
{
    UiFixture ui;
    TestEngine e(routingSession(), [&](EngineOptions& options) { options.remoteUiDirectory = ui.root; });
    const auto port = e.started.port;

    const auto index = httpGet("127.0.0.1", port, "/");
    CHECK(index.status == 200);
    CHECK(index.body == "<!doctype html><html><body>BacklineDSP remoto</body></html>");
    CHECK(headerOf(index, "content-type") == "text/html; charset=utf-8");
    CHECK(headerOf(index, "cache-control") == "no-cache");
    CHECK(headerOf(index, "x-content-type-options") == "nosniff");
    CHECK_FALSE(headerOf(index, "content-security-policy").empty());

    CHECK(httpGet("127.0.0.1", port, "/index.html").body == index.body);

    const auto js = httpGet("127.0.0.1", port, "/assets/app-1a2b3c.js");
    CHECK(js.status == 200);
    CHECK(js.body == "console.log('remoto');");
    CHECK(headerOf(js, "content-type") == "text/javascript; charset=utf-8");
    CHECK(headerOf(js, "cache-control") == "public, max-age=60");

    const auto css = httpGet("127.0.0.1", port, "/assets/app-1a2b3c.css?v=2"); // la query no cuenta
    CHECK(css.status == 200);
    CHECK(headerOf(css, "content-type") == "text/css; charset=utf-8");

    CHECK(headerOf(httpGet("127.0.0.1", port, "/assets/logo.svg"), "content-type") == "image/svg+xml");
}

TEST_CASE("ws037 static: traversal, directories and unknown files are refused", "[remoteui][static]")
{
    UiFixture ui;
    TestEngine e(routingSession(), [&](EngineOptions& options) { options.remoteUiDirectory = ui.root; });
    const auto port = e.started.port;

    for (const char* path :
         {"/../secret.txt", "/assets/../../secret.txt", "/%2e%2e/secret.txt", "/assets/%2E%2E/%2E%2E/secret.txt",
          "/..%5csecret.txt", "/assets/..%2fsecret.txt", "/.hidden", "/C:/Windows/win.ini", "/assets/%00.js", "/%zz"})
    {
        INFO(path);
        const auto reply = httpGet("127.0.0.1", port, path);
        CHECK(reply.status == 400);
        CHECK(reply.body.find("no deberia salir") == std::string::npos);
    }

    CHECK(httpGet("127.0.0.1", port, "/assets").status == 404); // directorio: no se lista
    CHECK(httpGet("127.0.0.1", port, "/assets/").status == 404);
    CHECK(httpGet("127.0.0.1", port, "/nope.js").status == 404);
    CHECK(httpGet("127.0.0.1", port, "/api/nope").status == 404);

    // La API sigue donde estaba, en el mismo puerto.
    const auto health = httpGet("127.0.0.1", port, "/api/health");
    CHECK(health.status == 200);
    CHECK(json::parse(health.body).at("ok") == true);
}

TEST_CASE("ws037 static: an empty or missing directory serves nothing", "[remoteui][static]")
{
    {
        TestEngine e(routingSession(), [](EngineOptions& options) { options.remoteUiDirectory = fs::path(); });
        CHECK(httpGet("127.0.0.1", e.started.port, "/").status == 404);
    }
    {
        TestEngine e(routingSession(), [](EngineOptions& options)
                     { options.remoteUiDirectory = fs::temp_directory_path() / "backlinedsp-ws037-no-existe"; });
        CHECK(httpGet("127.0.0.1", e.started.port, "/").status == 404);
        CHECK(httpGet("127.0.0.1", e.started.port, "/api/health").status == 200);
    }
}

TEST_CASE("ws037 network: state.network reports the port and the LAN is closed by default", "[remoteui][network]")
{
    TestEngine e(routingSession());
    const auto state = e.state();
    const auto& network = state.at("network");
    CHECK(network.at("lan") == false);
    CHECK(network.at("port").get<int>() == e.started.port);
    REQUIRE(network.at("addresses").is_array());

    // Con lan=false el servidor no escucha en 0.0.0.0: por la IP de la maquina no se conecta nadie.
    const auto address = lanAddress(state);
    if (address.empty())
        SKIP("la maquina no tiene una direccion IPv4 de red");
    const auto viaLan = httpGet(address, e.started.port, "/api/health", {}, {}, 2s);
    CHECK(viaLan.status == 0);
    CHECK(httpGet("127.0.0.1", e.started.port, "/api/health").status == 200);
}

TEST_CASE("ws037 network: network.set false on a closed LAN keeps the connection", "[remoteui][network]")
{
    TestEngine e(routingSession());
    const auto result = e.call(NetworkSet{false});
    CHECK(result.ok);
    std::this_thread::sleep_for(100ms);
    CHECK(e.client.isOpen());
    CHECK(e.state().at("network").at("lan") == false);
}

TEST_CASE("ws037 network: remote clients count against the limit even from loopback", "[remoteui][limits]")
{
    TestEngine e(routingSession(), [](EngineOptions& options) { options.limits = kReferenceLimits; });

    EngineClient::Options remote;
    remote.port = e.started.port;
    remote.token = e.discovery->token;
    remote.kind = ClientKind::Remote;
    remote.name = "Tablet";

    EngineClient first;
    REQUIRE(first.connect(remote));
    CHECK(e.state().at("limits").at("remoteClients").at("used") == 1);

    EngineClient second;
    CHECK_FALSE(second.connect(remote));
    REQUIRE(second.lastError().has_value());
    CHECK(second.lastError()->code == ErrorCode::LimitRemoteClients);

    // La UI de escritorio y la CLI (token local, loopback) no cuentan.
    EngineClient::Options desktop = remote;
    desktop.kind = ClientKind::DesktopUi;
    desktop.name = "Escritorio";
    EngineClient local;
    CHECK(local.connect(desktop));

    // El token del remoto debe ser valido: uno falso se rechaza.
    EngineClient::Options wrong = remote;
    wrong.token = "token-falso";
    EngineClient intruder;
    CHECK_FALSE(intruder.connect(wrong));
    REQUIRE(intruder.lastError().has_value());
    CHECK(intruder.lastError()->code == ErrorCode::AuthInvalidToken);

    // Al irse el remoto, el sitio queda libre.
    first.close();
    first.waitClosed();
    std::this_thread::sleep_for(200ms);
    EngineClient again;
    CHECK(again.connect(remote));
}

TEST_CASE("ws187 Free real limits travel as null for channels and plugins and 1 for remotes",
          "[remoteui][limits][ws187]")
{
    TestEngine e(routingSession(), [](EngineOptions& options) { options.limits = kFreeEditionLimits; });

    // welcome y state.full publican los límites de la Free real: sin tope (null) para canales y plugins, 1 para
    // remotos.
    REQUIRE(e.client.welcome().has_value());
    CHECK(e.client.welcome()->limits == kFreeEditionLimits);
    CHECK(isUnlimited(e.client.welcome()->limits.channels));
    CHECK(isUnlimited(e.client.welcome()->limits.pluginInstances));
    CHECK(e.client.welcome()->limits.remoteClients == 1);
    const auto limits = e.state().at("limits");
    CHECK(limits.at("channels").at("max").is_null());
    CHECK(limits.at("pluginInstances").at("max").is_null());
    CHECK(limits.at("remoteClients").at("max") == 1);

    // El segundo remoto sigue rechazado con los límites reales de la Free.
    EngineClient::Options remote;
    remote.port = e.started.port;
    remote.token = e.discovery->token;
    remote.kind = ClientKind::Remote;
    remote.name = "Tablet";
    EngineClient first;
    REQUIRE(first.connect(remote));
    EngineClient second;
    CHECK_FALSE(second.connect(remote));
    REQUIRE(second.lastError().has_value());
    CHECK(second.lastError()->code == ErrorCode::LimitRemoteClients);
}

TEST_CASE("ws037 network: a foreign Origin is refused while the engine's own is not", "[remoteui][limits]")
{
    TestEngine e(routingSession());
    EngineClient::Options options;
    options.port = e.started.port;
    options.token = e.discovery->token;
    options.kind = ClientKind::Remote;

    options.origin = "http://evil.example";
    EngineClient evil;
    CHECK_FALSE(evil.connect(options));
    REQUIRE(evil.lastError().has_value());
    CHECK(evil.lastError()->code == ErrorCode::AuthOriginRejected);

    options.origin = "http://127.0.0.1:" + std::to_string(e.started.port);
    EngineClient own;
    CHECK(own.connect(options));
}

TEST_CASE("ws037 lan: network.set true reopens the port on 0.0.0.0 and persists the choice", "[remoteui][lan]")
{
    if (!lanTestsEnabled())
        SKIP("WS_LAN_TESTS=1 enlaza 0.0.0.0 (puede avisar el cortafuegos)");
    TestEngine e(routingSession(), [](EngineOptions& options) { options.limits = kReferenceLimits; });
    const auto port = e.started.port;
    const auto address = lanAddress(e.state());
    if (address.empty())
        SKIP("la maquina no tiene una direccion IPv4 de red");

    CHECK(httpGet(address, port, "/api/health", {}, {}, 2s).status == 0);

    REQUIRE(e.call(NetworkSet{true}).ok);
    // El motor corta a todos al reatar el puerto.
    CHECK(e.client.waitClosed(5s));

    EngineClient::Options options;
    options.port = port;
    options.token = e.discovery->token;
    EngineClient again;
    bool back = false;
    for (int attempt = 0; attempt < 20 && !back; ++attempt)
    {
        back = again.connect(options);
        if (!back)
            std::this_thread::sleep_for(100ms);
    }
    REQUIRE(back);
    json state;
    {
        REQUIRE(again.lastStateFull().has_value());
        state = json::parse(again.lastStateFull()->state);
    }
    CHECK(state.at("network").at("lan") == true);
    CHECK(state.at("network").at("port").get<int>() == port);

    // Ahora responde por la IP de la maquina y el remoto (Origin = su propio host:puerto) entra y cuenta como remoto.
    CHECK(httpGet(address, port, "/api/health", {}, {}, 3s).status == 200);
    EngineClient::Options viaLan;
    viaLan.host = address;
    viaLan.port = port;
    viaLan.token = e.discovery->token;
    viaLan.kind = ClientKind::Remote;
    viaLan.origin = "http://" + address + ":" + std::to_string(port);
    EngineClient tablet;
    REQUIRE(tablet.connect(viaLan));
    CHECK(json::parse(tablet.lastStateFull()->state).at("limits").at("remoteClients").at("used") == 1);

    viaLan.origin = "http://evil.example";
    EngineClient evil;
    CHECK_FALSE(evil.connect(viaLan));
    CHECK(evil.lastError()->code == ErrorCode::AuthOriginRejected);

    // Preferencia guardada fuera de la sesion.
    std::ifstream prefs(e.dataDir.path / "prefs.json");
    REQUIRE(prefs.good());
    CHECK(json::parse(prefs).at("network").at("lan") == true);

    // Y se vuelve a cerrar.
    EngineClient::Options local = options;
    EngineClient closer;
    REQUIRE(closer.connect(local));
    const auto id = closer.sendCommand(NetworkSet{false});
    REQUIRE(closer.waitForResult(id).has_value());
    CHECK(closer.waitClosed(5s));
    std::this_thread::sleep_for(200ms);
    CHECK(httpGet(address, port, "/api/health", {}, {}, 2s).status == 0);
}
