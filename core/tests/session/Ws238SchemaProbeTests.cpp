// Tests de WS-238: antes de guardar, el motor comprueba el esquema del archivo de destino leyendo como mucho sus
// primeros 64 KiB, y sólo cuenta como «sesión de versión más nueva» un archivo con `format` == "backlinedsp.session" y
// `schemaVersion` entero mayor que el nuestro. Motor real en un hilo, cliente por WebSocket (estilo de WS-233/WS-236).
// Nombres de TEST_CASE en ASCII.

#include "../protocol/ProtocolTestSupport.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineClient.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp;
namespace fs = std::filesystem;

namespace
{
std::string readBytes(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void writeBytes(const fs::path& file, const std::string& bytes)
{
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
}

struct TempDir238
{
    TempDir238()
    {
        path = fs::temp_directory_path() / ("ws238-" + std::to_string(std::rand()) + "-" + std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir238()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path path;
    static inline int counter = 0;
};

std::string golden()
{
    return readBytes(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
}

/// Motor real arrancado sobre una sesion limpia, con carpeta de datos propia.
struct Engine238
{
    explicit Engine238(const fs::path& file)
    {
        inbox = std::make_shared<MidiInbox>(256);
        EngineOptions options;
        options.product = "BacklineDSP Test";
        options.appVersion = "0.0.1";
        options.sessionFile = file;
        options.firstPort = testing::testPort();
        options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
        options.midiInbox = inbox;
        options.limits = EditionLimits{};
        engine = createEngine(options);
        started = engine->start();
        REQUIRE(started.ok);
        pumper = std::make_unique<testing::PumpThread>([this] { engine->pump(); });
        const auto discovery = readDiscoveryFile();
        REQUIRE(discovery.has_value());
        EngineClient::Options clientOptions;
        clientOptions.port = started.port;
        clientOptions.token = discovery->token;
        REQUIRE(client.connect(clientOptions));
    }

    ~Engine238()
    {
        client.close();
        pumper.reset();
        engine->stop();
    }

    Result saveTo(const fs::path& target)
    {
        SessionSave save;
        save.path = target.generic_string();
        const auto id = client.sendCommand(save);
        const auto result = client.waitForResult(id);
        REQUIRE(result.has_value());
        return *result;
    }

    testing::DataDirGuard dataDir;
    std::shared_ptr<MidiInbox> inbox;
    std::unique_ptr<backlinedsp::Engine> engine;
    EngineStartResult started;
    std::unique_ptr<testing::PumpThread> pumper;
    EngineClient client;
};

/// Sesion valida de esquema `schema` (la dorada con el esquema cambiado) y, opcional, relleno antes de las claves.
std::string sessionBytes(int schema)
{
    auto doc = nlohmann::json::parse(golden());
    doc["schemaVersion"] = schema;
    return doc.dump(2) + "\n";
}

/// Cabecera de un objeto JSON con `padding` bytes de relleno en una clave anterior a las demas.
std::string paddedPrefix(std::size_t padding)
{
    return "{\"padding\":\"" + std::string(padding, 'x') + "\",";
}

void expectRefused(Engine238& e, const fs::path& target, const std::string& original)
{
    INFO(target.string());
    const auto result = e.saveTo(target);
    CHECK_FALSE(result.ok);
    REQUIRE(result.error.has_value());
    CHECK(result.error->code == ErrorCode::SessionReadOnly);
    CHECK(readBytes(target) == original);
}

void expectOverwritten(Engine238& e, const fs::path& target)
{
    INFO(target.string());
    const auto result = e.saveTo(target);
    CHECK(result.ok);
    CHECK(readBytes(target).find("backlinedsp.session") != std::string::npos);
}
} // namespace

TEST_CASE("ws238 a foreign JSON is overwritten whatever schemaVersion it declares", "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);

    const auto noFormat = dir.path / "ajeno-sin-format.json";
    writeBytes(noFormat, R"({"schemaVersion": 999, "otra": "cosa"})");
    expectOverwritten(e, noFormat);

    const auto otherFormat = dir.path / "ajeno-otro-format.json";
    writeBytes(otherFormat, R"({"format": "otra.aplicacion", "schemaVersion": 999})");
    expectOverwritten(e, otherFormat);

    const auto formatLater = dir.path / "ajeno-format-despues.json";
    writeBytes(formatLater, R"({"schemaVersion": 999, "format": "otra.aplicacion"})");
    expectOverwritten(e, formatLater);

    const auto formatNumber = dir.path / "ajeno-format-numero.json";
    writeBytes(formatNumber, R"({"format": 7, "schemaVersion": 999})");
    expectOverwritten(e, formatNumber);
}

TEST_CASE("ws238 a session of a newer schema is refused with session.readOnly and left byte for byte",
          "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);

    for (const int schema : {2, 999})
    {
        const auto newer = dir.path / ("nueva-" + std::to_string(schema) + ".wstage");
        const auto bytes = sessionBytes(schema);
        writeBytes(newer, bytes);
        expectRefused(e, newer, bytes);
    }
    // Compacta, con las claves en otro orden y con el esquema como numero grande
    const auto compact = dir.path / "compacta.wstage";
    const std::string compactBytes = R"({"schemaVersion":4000000000,"name":"x","format":"backlinedsp.session"})";
    writeBytes(compact, compactBytes);
    expectRefused(e, compact, compactBytes);
    // Una sesion del esquema actual se sobrescribe como siempre
    const auto current = dir.path / "actual.wstage";
    writeBytes(current, golden());
    expectOverwritten(e, current);
}

TEST_CASE("ws238 only the keys of the root count, not nested objects nor strings", "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);

    const auto nested = dir.path / "anidado.json";
    writeBytes(nested, R"({"inner": {"format": "backlinedsp.session", "schemaVersion": 999}, "x": 1})");
    expectOverwritten(e, nested);

    const auto inArray = dir.path / "en-array.json";
    writeBytes(inArray, R"([{"format": "backlinedsp.session", "schemaVersion": 999}])");
    expectOverwritten(e, inArray);

    const auto inString = dir.path / "en-cadena.json";
    writeBytes(inString, R"({"nota": "\"format\": \"backlinedsp.session\", \"schemaVersion\": 999"})");
    expectOverwritten(e, inString);

    // `format` valido en la raiz y `schemaVersion` solo anidado: no hay esquema en la raiz
    const auto onlyNested = dir.path / "solo-anidado.json";
    writeBytes(onlyNested, R"({"format": "backlinedsp.session", "inner": {"schemaVersion": 999}})");
    expectOverwritten(e, onlyNested);

    // Una clave anidada con el nombre no engana a la de la raiz: la raiz manda
    const auto both = dir.path / "raiz-y-anidado.json";
    const std::string bothBytes =
        R"({"inner": {"schemaVersion": 1}, "format": "backlinedsp.session", "schemaVersion": 999})";
    writeBytes(both, bothBytes);
    expectRefused(e, both, bothBytes);
}

TEST_CASE("ws238 keys of the root beyond the first 64 KiB give the same answer as a full read", "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);

    // Sesion de esquema mayor con las claves DESPUES de 100 KiB de relleno: se rechaza igual
    const auto late = dir.path / "tarde.wstage";
    const std::string lateBytes = paddedPrefix(100 * 1024) + R"("format":"backlinedsp.session","schemaVersion":999})";
    writeBytes(late, lateBytes);
    expectRefused(e, late, lateBytes);

    // Una sola de las dos claves antes de los 64 KiB y la otra despues
    const auto split = dir.path / "partida.wstage";
    const std::string splitBytes =
        R"({"format":"backlinedsp.session","padding":")" + std::string(100 * 1024, 'x') + R"(","schemaVersion":999})";
    writeBytes(split, splitBytes);
    expectRefused(e, split, splitBytes);

    // Lo mismo, pero ajeno (sin format) y grande: se sobrescribe
    const auto foreign = dir.path / "ajeno-grande.json";
    writeBytes(foreign, paddedPrefix(100 * 1024) + R"("schemaVersion":999})");
    expectOverwritten(e, foreign);

    // Grande con las claves al principio (el caso normal): se decide sin leer el resto
    const auto early = dir.path / "pronto.wstage";
    const std::string earlyBytes =
        R"({"format":"backlinedsp.session","schemaVersion":999,"padding":")" + std::string(300 * 1024, 'x') + R"("})";
    writeBytes(early, earlyBytes);
    expectRefused(e, early, earlyBytes);

    // Grande, con un `format` ajeno al principio: se sobrescribe sin mirar el esquema
    const auto otherFormat = dir.path / "grande-otro-format.json";
    writeBytes(otherFormat,
               R"({"format":"otra","schemaVersion":999,"padding":")" + std::string(300 * 1024, 'x') + R"("})");
    expectOverwritten(e, otherFormat);
}

TEST_CASE("ws238 a truncated, empty, binary or non JSON target is not a newer session and never throws",
          "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);

    const auto names = std::vector<std::pair<std::string, std::string>>{
        {"vacio.bin", ""},
        {"truncado.json", R"({"format": "backlinedsp.session", "schemaVersion": 999, "name": "cort)"},
        {"truncado-antes.json", R"({"format": "backlinedsp.sess)"},
        {"texto.txt", "hola, esto no es una sesion"},
        {"binario.bin", std::string("\x00\x01\xFF\xFE\x80\x81 schemaVersion\x00", 18)},
        {"solo-numero.json", "999"},
        {"solo-cadena.json", R"("backlinedsp.session")"},
        {"nulo.json", "null"},
        {"llaves.json", "{{{{{{"},
    };
    for (const auto& [name, bytes] : names)
    {
        const auto target = dir.path / name;
        writeBytes(target, bytes);
        expectOverwritten(e, target);
    }
    // Un archivo grande y truncado a mitad de cadena tras las claves, y otro grande de bytes basura
    const auto bigGarbage = dir.path / "basura-grande.bin";
    writeBytes(bigGarbage, std::string(200 * 1024, '\xFF'));
    expectOverwritten(e, bigGarbage);
    const auto bigText = dir.path / "texto-grande.txt";
    writeBytes(bigText, std::string(200 * 1024, 'a'));
    expectOverwritten(e, bigText);
    // Un destino que no existe
    expectOverwritten(e, dir.path / "no-existe.wstage");
}

TEST_CASE("ws238 a symbolic link to a session of a newer schema is refused", "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    const auto real = dir.path / "real-nueva.wstage";
    const auto bytes = sessionBytes(2);
    writeBytes(real, bytes);
    const auto link = dir.path / "enlace.wstage";
    std::error_code ec;
    fs::create_symlink(real, link, ec);
    if (ec)
        SKIP("no se pueden crear enlaces simbolicos en este equipo (sin privilegio): " + ec.message());

    Engine238 e(file);
    expectRefused(e, link, bytes);
    CHECK(fs::is_symlink(link));
    CHECK(readBytes(real) == bytes);
}

TEST_CASE("ws238 repeated keys in a large file give the same answer as the full read (the last one wins)",
          "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);
    const std::string pad = R"("padding":")" + std::string(100 * 1024, 'x') + R"(",)";
    const auto check = [&](const std::string& name, const std::string& bytes, bool newer)
    {
        INFO(name);
        const auto target = dir.path / name;
        writeBytes(target, bytes);
        if (newer)
            expectRefused(e, target, bytes);
        else
            expectOverwritten(e, target);
    };
    // `format` ajeno y luego el correcto: gana el ultimo (es una sesion de esquema 999)
    check("dup-format-ajeno-primero.json",
          R"({"format":"otra",)" + pad + R"("format":"backlinedsp.session","schemaVersion":999})", true);
    check("dup-format-ajeno-primero-cerca.json",
          R"({"format":"otra","format":"backlinedsp.session","schemaVersion":999,)" + pad + R"("z":0})", true);
    // el correcto y luego uno ajeno: gana el ajeno, no es sesion. Si el duplicado cae mas alla del tramo sondeado el
    // sondeo ya decidio (sesion de esquema 999) y no lo ve: se rechaza de mas (lado conservador, aceptado).
    check("dup-format-correcto-primero-lejos.json",
          R"({"format":"backlinedsp.session","schemaVersion":999,)" + pad + R"("format":"otra"})", true);
    check("dup-format-correcto-primero-cerca.json",
          R"({"format":"backlinedsp.session","format":"otra","schemaVersion":999,)" + pad + R"("z":0})", false);
    // `schemaVersion` repetido, menor y luego mayor, y al reves
    // (con el segundo mas alla del tramo sondeado el sondeo decide 1 y no lo ve: limite conocido, documentado, sin
    // test)
    check("dup-schema-menor-mayor-cerca.json",
          R"({"format":"backlinedsp.session","schemaVersion":1,"schemaVersion":999,)" + pad + R"("z":0})", true);
    check("dup-schema-mayor-menor-lejos.json",
          R"({"format":"backlinedsp.session","schemaVersion":999,)" + pad + R"("schemaVersion":1})", true); // de mas
    check("dup-schema-mayor-menor-cerca.json",
          R"({"format":"backlinedsp.session","schemaVersion":999,"schemaVersion":1,)" + pad + R"("z":0})", false);
}

TEST_CASE("ws238 unsigned integers beyond int64 give the same answer in small and large files", "[ws238][session]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);
    for (const char* number : {"9223372036854775807", "9223372036854775808", "18446744073709551615"})
    {
        INFO(number);
        const std::string head = R"({"format":"backlinedsp.session","schemaVersion":)" + std::string(number);
        const auto small = dir.path / (std::string("u-peq-") + number + ".json");
        const std::string smallBytes = head + "}";
        writeBytes(small, smallBytes);
        expectRefused(e, small, smallBytes);
        const auto big = dir.path / (std::string("u-grande-") + number + ".json");
        const std::string bigBytes = head + R"(,"padding":")" + std::string(100 * 1024, 'x') + R"("})";
        writeBytes(big, bigBytes);
        expectRefused(e, big, bigBytes);
        // ... y con las claves tras el tramo sondeado (lectura entera)
        const auto late = dir.path / (std::string("u-tarde-") + number + ".json");
        const std::string lateBytes =
            paddedPrefix(100 * 1024) + R"("format":"backlinedsp.session","schemaVersion":)" + number + "}";
        writeBytes(late, lateBytes);
        expectRefused(e, late, lateBytes);
    }
}

TEST_CASE("ws238 a large file with a newer session header is refused even if truncated or followed by garbage",
          "[ws238][session]")
{
    // Decisión del proyecto (QA H1): con 64 KiB no se ve la truncadura ni la basura final; lo seguro es rechazar.
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    Engine238 e(file);
    const std::string head = R"({"format":"backlinedsp.session","schemaVersion":999,"padding":")";
    const auto truncated = dir.path / "grande-truncado.wstage";
    const std::string truncatedBytes = head + std::string(300 * 1024, 'x'); // sin cerrar la cadena ni el objeto
    writeBytes(truncated, truncatedBytes);
    expectRefused(e, truncated, truncatedBytes);
    const auto garbage = dir.path / "grande-basura.wstage";
    const std::string garbageBytes = head + std::string(100 * 1024, 'x') + "\"}" + std::string(100 * 1024, '');
    writeBytes(garbage, garbageBytes);
    expectRefused(e, garbage, garbageBytes);
}

// --- Medicion (CA2): oculto; se ejecuta a mano con "[.ws238-measure]" y TMP apuntando a una carpeta temporal ---

namespace
{
/// La comprobacion de WS-236 tal como era antes de WS-238 (copia literal), para el «antes» de la medicion.
int schemaOfFileBefore(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream bytes;
    bytes << in.rdbuf();
    const auto doc = nlohmann::json::parse(bytes.str(), nullptr, false);
    return doc.is_object() && doc.contains("schemaVersion") && doc["schemaVersion"].is_number_integer()
               ? doc["schemaVersion"].get<int>()
               : 0;
}

double medianMs(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}
} // namespace

TEST_CASE("ws238 measurement of the schema check on a 100 MB session", "[.ws238-measure]")
{
    TempDir238 dir;
    const auto file = dir.path / "limpia.wstage";
    writeBytes(file, golden());
    const auto big = dir.path / "grande.wstage";
    {
        std::ofstream out(big, std::ios::binary | std::ios::trunc);
        out << R"({"format":"backlinedsp.session","schemaVersion":999,"blob":[)";
        const std::string chunk = R"({"id":1,"name":"canal de prueba","gain":-3.5,"ok":true},)";
        std::size_t written = 0;
        while (written < 100u * 1024 * 1024)
        {
            out << chunk;
            written += chunk.size();
        }
        out << "0]}";
    }
    std::printf("tamano del archivo: %.1f MB\n", static_cast<double>(fs::file_size(big)) / (1024.0 * 1024.0));

    std::vector<double> before;
    std::vector<double> after;
    {
        Engine238 e(file);
        for (int i = 0; i < 5; ++i)
        {
            auto t0 = std::chrono::steady_clock::now();
            const int schema = schemaOfFileBefore(big);
            before.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            REQUIRE(schema == 999);

            // Despues: el guardado sobre el archivo grande (rechazado justo tras la comprobacion): ida y vuelta
            // completa
            t0 = std::chrono::steady_clock::now();
            const auto result = e.saveTo(big);
            after.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            REQUIRE_FALSE(result.ok);
        }
    }
    for (std::size_t i = 0; i < before.size(); ++i)
        std::printf("repeticion %zu: antes %.2f ms | despues %.2f ms\n", i + 1, before[i], after[i]);
    std::printf("mediana: antes %.2f ms | despues %.2f ms\n", medianMs(before), medianMs(after));
    CHECK(medianMs(after) < 20.0);
}
