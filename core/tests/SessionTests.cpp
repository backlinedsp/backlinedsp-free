// Tests de core/session (WS-015): JSON .wstage, rutas simbólicas, escritura atómica, ids y blobs.

#include "backlinedsp/session/SessionIo.h"
#include "session/AtomicFile.h"
#include "session/BlobCodec.h"
#include "session/PathRoots.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
namespace sd = backlinedsp::session_detail;
using namespace backlinedsp;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string fixtureText()
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
}

/// Carpeta temporal única que se borra al salir.
struct TempDir
{
    fs::path path;
    TempDir()
    {
        static int counter = 0;
        path = fs::temp_directory_path() /
               ("backlinedsp-ws015-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                "-" + std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::vector<std::byte> bytesOf(std::string_view text)
{
    std::vector<std::byte> out;
    for (char c : text)
        out.push_back(static_cast<std::byte>(c));
    return out;
}
} // namespace

TEST_CASE("el fixture del ADR-0004 carga completo", "[session][json]")
{
    const auto result = parseSession(fixtureText());
    REQUIRE(result.session.has_value());
    CHECK(result.issues.empty());
    CHECK_FALSE(result.readOnly);

    const auto& s = *result.session;
    CHECK(s.name == "Bar La Ruta - viernes");
    CHECK(s.audio.sampleRate == 48000.0);
    CHECK(s.audio.deviceName == "Universal Audio Volt");
    REQUIRE(s.channels.size() == 4);
    CHECK(s.channels[2].gainDb == -3.0f);
    CHECK(s.channels[3].mute);
    CHECK(s.channels[3].in == std::vector<int>{5, 6});
    REQUIRE(s.channels[0].chain.size() == 2);
    CHECK(s.channels[0].chain[1] == PluginId{2});
    REQUIRE(s.plugins.size() == 2);
    CHECK(s.plugins[0].ref.format == PluginFormatId::Clap);
    CHECK(s.plugins[1].ref.path == "$VST3/TDR Nova.vst3");
    REQUIRE(s.plugins[1].state.has_value());
    CHECK(s.plugins[1].state->codec == "juce.vst3");
    CHECK(s.plugins[1].params[0].id == ParamId{1001});
    REQUIRE(s.snapshots.size() == 1);
    REQUIRE(s.snapshots[0].trigger.has_value());
    CHECK(s.snapshots[0].trigger->program == 0);
    CHECK(s.snapshots[0].plugins[1].bypass);
    CHECK(s.activeSnapshot == SnapshotId{1});
    CHECK(s.nextId.ch == 5);
    CHECK(s.nextId.pl == 3);
    CHECK(s.nextId.sn == 2);
}

TEST_CASE("round-trip del fixture: guardar devuelve el mismo JSON", "[session][json]")
{
    const auto original = nlohmann::json::parse(fixtureText());
    const auto parsed = parseSession(fixtureText());
    REQUIRE(parsed.session.has_value());

    const auto saved = serializeSession(*parsed.session);
    // Mismo contenido que el fixture (los números 48000 y 48000.0 son iguales para JSON).
    CHECK(nlohmann::json::parse(saved) == original);

    // Y es un punto fijo: cargar y guardar de nuevo da exactamente los mismos bytes.
    const auto again = parseSession(saved);
    REQUIRE(again.session.has_value());
    CHECK(serializeSession(*again.session) == saved);
}

TEST_CASE("formato de salida: LF, sin BOM, sangria de 2, claves en orden estable", "[session][json]")
{
    const auto parsed = parseSession(fixtureText());
    REQUIRE(parsed.session.has_value());
    const auto text = serializeSession(*parsed.session);
    CHECK(text.substr(0, 3) != "\xEF\xBB\xBF");
    CHECK(text.find('\r') == std::string::npos);
    CHECK(text.starts_with("{\n  \"format\": \"backlinedsp.session\",\n  \"schemaVersion\": 1,\n  \"id\""));
    CHECK(text.back() == '\n');
    // Los floats salen con su representación corta, no con 17 dígitos.
    CHECK(text.find("\"value\": 0.4213,") != std::string::npos);
}

TEST_CASE("schemaVersion futuro: solo lectura y aviso claro", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc["schemaVersion"] = 7;
    doc["campoDelFuturo"] = {{"x", 1}};
    const auto result = parseSession(doc.dump());

    REQUIRE(result.session.has_value());
    CHECK(result.readOnly);
    REQUIRE(result.issues.size() == 1);
    CHECK(result.issues[0].code == "session.newerSchema");
    CHECK(result.issues[0].severity == IssueSeverity::Warning);
    CHECK(result.issues[0].message.find("sólo lectura") != std::string::npos);
    CHECK(result.issues[0].pointer == "/schemaVersion");
}

TEST_CASE("schemaVersion ausente, cero o no entero es un error", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc.erase("schemaVersion");
    auto missing = parseSession(doc.dump());
    CHECK_FALSE(missing.session.has_value());
    REQUIRE_FALSE(missing.issues.empty());
    CHECK(missing.issues[0].code == "session.invalidSchemaVersion");

    doc["schemaVersion"] = 0;
    CHECK_FALSE(parseSession(doc.dump()).session.has_value());
    doc["schemaVersion"] = "1";
    CHECK_FALSE(parseSession(doc.dump()).session.has_value());
}

TEST_CASE("JSON roto: error legible y sin sesion", "[session][json]")
{
    auto text = fixtureText();
    text.resize(text.size() / 2); // truncado a mitad, como un archivo cortado
    const auto result = parseSession(text);

    CHECK_FALSE(result.session.has_value());
    REQUIRE(result.issues.size() == 1);
    CHECK(result.issues[0].severity == IssueSeverity::Error);
    CHECK(result.issues[0].code == "session.invalidJson");
    CHECK(result.issues[0].message.find("JSON") != std::string::npos);

    CHECK_FALSE(parseSession("").session.has_value());
    CHECK_FALSE(parseSession("[1,2,3]").session.has_value());
    CHECK(parseSession(R"({"format":"otra.cosa","schemaVersion":1})").issues[0].code == "session.notASession");
}

TEST_CASE("datos mal formados indican la ruta JSON Pointer", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc["channels"][1]["gainDb"] = "alto";
    auto result = parseSession(doc.dump());
    CHECK_FALSE(result.session.has_value());
    REQUIRE(result.issues.size() == 1);
    CHECK(result.issues[0].pointer == "/channels/1/gainDb");
    CHECK(result.issues[0].code == "session.invalidType");

    doc = nlohmann::json::parse(fixtureText());
    doc["channels"][0]["id"] = "canal1";
    result = parseSession(doc.dump());
    CHECK_FALSE(result.session.has_value());
    CHECK(result.issues[0].code == "session.invalidId");

    doc = nlohmann::json::parse(fixtureText());
    doc["plugins"][1]["id"] = "pl1"; // repetido
    result = parseSession(doc.dump());
    CHECK_FALSE(result.session.has_value());
    CHECK(result.issues[0].code == "session.duplicateId");
}

TEST_CASE("claves desconocidas se conservan al guardar", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc["futuro"] = {{"a", 1}, {"b", {1, 2, 3}}};
    doc["channels"][0]["efectoNuevo"] = "x";
    doc["plugins"][0]["nota"] = "hola";
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());

    const auto saved = nlohmann::json::parse(serializeSession(*parsed.session));
    CHECK(saved["futuro"] == doc["futuro"]);
    CHECK(saved["channels"][0]["efectoNuevo"] == "x");
    CHECK(saved["plugins"][0]["nota"] == "hola");
}

TEST_CASE("sha256 erroneo: el plugin carga sin estado y se avisa", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc["plugins"][0]["state"]["sha256"] = std::string(64, '0');
    const auto result = parseSession(doc.dump());

    REQUIRE(result.session.has_value());
    CHECK_FALSE(result.session->plugins[0].state.has_value());
    CHECK(result.session->plugins[1].state.has_value());
    REQUIRE(result.issues.size() == 1);
    CHECK(result.issues[0].code == "session.pluginStateHash");
    CHECK(result.issues[0].pointer == "/plugins/0/state");
    // Los parámetros proyectados sobreviven al aviso.
    CHECK(result.session->plugins[0].params.size() == 2);
}

TEST_CASE("sha256 y base64 contra vectores conocidos", "[session][codec]")
{
    CHECK(sd::sha256Hex(bytesOf("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sd::sha256Hex(bytesOf("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // 56 bytes: el relleno no cabe en el bloque y obliga a un segundo bloque.
    CHECK(sd::sha256Hex(bytesOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    CHECK(sd::base64Encode(bytesOf("")) == "");
    CHECK(sd::base64Encode(bytesOf("f")) == "Zg==");
    CHECK(sd::base64Encode(bytesOf("fo")) == "Zm8=");
    CHECK(sd::base64Encode(bytesOf("foo")) == "Zm9v");
    CHECK(sd::base64Decode("Zm9vYg==") == bytesOf("foob"));
    CHECK_FALSE(sd::base64Decode("Zm9v!g==").has_value());
    CHECK_FALSE(sd::base64Decode("Zg=").has_value());
}

TEST_CASE("rutas simbolicas: resolucion y rechazo de escapes", "[session][paths]")
{
    sd::PathRootMap roots;
    roots["VST3"] = fs::path("/plugins/vst3");
    roots["CLAP_USER"] = fs::path("/home/u/clap");
    roots["SESSION"] = fs::path("/sesiones/bar");

    CHECK(sd::resolveSymbolicPath("$VST3/TDR Nova.vst3", roots) == fs::path("/plugins/vst3") / "TDR Nova.vst3");
    CHECK(sd::resolveSymbolicPath("$CLAP_USER/Sub/X.clap", roots) == fs::path("/home/u/clap") / "Sub" / "X.clap");
    CHECK(sd::resolveSymbolicPath("$SESSION/ir.wav", roots) == fs::path("/sesiones/bar") / "ir.wav");
    CHECK(sd::resolveSymbolicPath("$VST3", roots) == fs::path("/plugins/vst3"));

    CHECK_FALSE(sd::resolveSymbolicPath("$AU/Foo", roots).has_value());           // raíz desconocida
    CHECK_FALSE(sd::resolveSymbolicPath("C:/Windows/x.vst3", roots).has_value()); // sin raíz
    CHECK_FALSE(sd::resolveSymbolicPath("$VST3/../secreto.txt", roots).has_value());
    CHECK_FALSE(sd::resolveSymbolicPath("$VST3/a\\b.vst3", roots).has_value());
    CHECK_FALSE(sd::resolveSymbolicPath("$VST3/C:/x", roots).has_value());

    // Ida y vuelta: la raíz más específica gana y el separador es siempre "/".
    roots["VST3_USER"] = fs::path("/plugins/vst3/usuario");
    CHECK(sd::toSymbolicPath(fs::path("/plugins/vst3/usuario/Foo.vst3"), roots) == "$VST3_USER/Foo.vst3");
    CHECK(sd::toSymbolicPath(fs::path("/plugins/vst3/Foo.vst3"), roots) == "$VST3/Foo.vst3");
    CHECK_FALSE(sd::toSymbolicPath(fs::path("/otro/lugar/Foo.vst3"), roots).has_value());

    CHECK_FALSE(sd::defaultPathRoots().empty());
}

TEST_CASE("escritura atomica: un corte simulado no corrompe el archivo", "[session][atomic]")
{
    TempDir dir;
    const auto file = dir.path / "sesion.wstage";

    const auto parsed = parseSession(fixtureText());
    REQUIRE(parsed.session.has_value());
    REQUIRE(saveSessionFile(file, *parsed.session, false).ok);
    const auto good = readAll(file);
    REQUIRE(loadSessionFile(file).session.has_value());

    // Segundo guardado interrumpido tras escribir el temporal y antes del rename.
    auto changed = *parsed.session;
    changed.name = "cambiada";
    sd::AtomicWriteFaults faults;
    faults.beforeRename = [](const fs::path&) { return false; };
    const auto result = sd::writeFileAtomic(file, serializeSession(changed), false, &faults);
    CHECK_FALSE(result.ok);

    CHECK(readAll(file) == good);             // el original intacto
    CHECK(fs::exists(sd::tempPathFor(file))); // el temporal quedó, como tras un crash
    const auto reloaded = loadSessionFile(file);
    REQUIRE(reloaded.session.has_value());
    CHECK(reloaded.session->name == "Bar La Ruta - viernes");

    // Un temporal a medias (truncado) tampoco afecta: el siguiente guardado lo sustituye y completa.
    {
        std::ofstream half(sd::tempPathFor(file), std::ios::binary | std::ios::trunc);
        half << "{\"format\": \"backlinedsp.sess";
    }
    REQUIRE(saveSessionFile(file, changed, false).ok);
    CHECK_FALSE(fs::exists(sd::tempPathFor(file)));
    CHECK(loadSessionFile(file).session->name == "cambiada");
}

TEST_CASE("guardado manual deja .bak del archivo anterior", "[session][atomic]")
{
    TempDir dir;
    const auto file = dir.path / "sub" / "sesion.wstage"; // crea la carpeta si falta

    const auto parsed = parseSession(fixtureText());
    REQUIRE(parsed.session.has_value());
    REQUIRE(saveSessionFile(file, *parsed.session, true).ok);
    CHECK_FALSE(fs::exists(sd::backupPathFor(file))); // no había anterior
    const auto first = readAll(file);

    auto changed = *parsed.session;
    changed.name = "v2";
    REQUIRE(saveSessionFile(file, changed, true).ok);
    CHECK(readAll(sd::backupPathFor(file)) == first);
    CHECK(loadSessionFile(file).session->name == "v2");
}

TEST_CASE("loadSessionFile: archivo inexistente da un error legible", "[session][json]")
{
    const auto result = loadSessionFile(fs::temp_directory_path() / "no-existe-ws015.wstage");
    CHECK_FALSE(result.session.has_value());
    REQUIRE(result.issues.size() == 1);
    CHECK(result.issues[0].code == "session.fileUnreadable");
}

TEST_CASE("ids: texto persistente y parseo estricto", "[session][ids]")
{
    CHECK(toString(ChannelId{3}) == "ch3");
    CHECK(toString(PluginId{12}) == "pl12");
    CHECK(toString(SnapshotId{1}) == "sn1");
    CHECK(toString(ParamId{0}) == "0");

    CHECK(parseChannelId("ch3") == ChannelId{3});
    CHECK(parsePluginId("pl12") == PluginId{12});
    CHECK(parseParamId("0") == ParamId{0});
    CHECK(parseParamId("4294967295") == ParamId{4294967295u});

    CHECK_FALSE(parseChannelId("ch0").has_value());
    CHECK_FALSE(parseChannelId("pl3").has_value());
    CHECK_FALSE(parseChannelId("ch").has_value());
    CHECK_FALSE(parseChannelId("ch-1").has_value());
    CHECK_FALSE(parseChannelId("ch3x").has_value());
    CHECK_FALSE(parseParamId("4294967296").has_value());
    CHECK_FALSE(parseParamId("").has_value());
    CHECK_FALSE(parseSnapshotId("sn99999999999").has_value());
}

TEST_CASE("nextId nunca queda por debajo de los ids usados", "[session][json]")
{
    auto doc = nlohmann::json::parse(fixtureText());
    doc["nextId"] = {{"ch", 1}, {"pl", 1}, {"sn", 1}};
    const auto result = parseSession(doc.dump());
    REQUIRE(result.session.has_value());
    CHECK(result.session->nextId.ch == 5);
    CHECK(result.session->nextId.pl == 3);
    CHECK(result.session->nextId.sn == 2);
}

TEST_CASE("durabilidad: el volcado a disco funciona y falla limpio si no existe el archivo", "[session][atomic]")
{
    TempDir dir;
    const auto file = dir.path / "volcado.bin";
    CHECK_FALSE(sd::flushFileToDisk(file));
    REQUIRE(sd::writeFileAtomic(file, "contenido", false).ok);
    CHECK(sd::flushFileToDisk(file));
    CHECK(readAll(file) == "contenido");
}
