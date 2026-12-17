// WS-334 (fases 2a1, 2a2 y 2a3, R1): el ÚNICO test de idioma de la tarea. Recorre TODAS las formas de la tabla de
// EngineTexts (los avisos de 1a, las causas y los errores de órdenes de 2a1 y 2a2) sin provocar fallos reales: para
// cada una comprueba que el catálogo `i18n/engine/es.json` tiene su plantilla carácter a carácter y que
// `i18n::trJson(clave, args)` en español reconstruye exactamente el `message` que el motor publica. No comprueba nada
// en inglés (regla del proyecto, 2026-12-10): de `en.json` y `context.json` sólo mira que la clave exista. Nombres de
// TEST_CASE en ASCII (ctest/Windows).

#include "TestTmp.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineTexts.h"
#include "session/AtomicFile.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace backlinedsp;
namespace et = backlinedsp::engine_texts;
using json = nlohmann::json;

namespace
{
json readCatalog(const char* relative)
{
    std::ifstream file(std::filesystem::path(BACKLINEDSP_I18N_SRC) / relative, std::ios::binary);
    REQUIRE(file.good());
    return json::parse(file);
}

/// Nombres de los marcadores `{nombre}` de una plantilla (sin las llaves literales `{{` y `}}`).
std::vector<std::string> markersOf(std::string_view tpl)
{
    std::vector<std::string> names;
    for (std::size_t i = 0; i < tpl.size(); ++i)
    {
        if ((tpl[i] == '{' || tpl[i] == '}') && i + 1 < tpl.size() && tpl[i + 1] == tpl[i])
        {
            ++i;
            continue;
        }
        if (tpl[i] != '{')
            continue;
        const auto close = tpl.find('}', i);
        REQUIRE(close != std::string_view::npos);
        names.emplace_back(tpl.substr(i + 1, close - i - 1));
        i = close;
    }
    return names;
}

/// Argumentos de muestra: textos «X», enteros 2 (y `count` a gusto del caso) y una causa de muestra.
json sampleArgs(const et::TextForm& form, std::int64_t count)
{
    json args = json::object();
    auto markers = markersOf(form.es);
    for (const auto& name : markersOf(form.esOne))
        markers.push_back(name);
    for (const auto& name : markers)
    {
        if (name == "count")
            args[name] = count;
        else if (name == "cause" || name == "restoreCause")
            args[name] = et::causeUnprepared();
        else if (name == "latencyMs" || name == "deliveredPct") // objeto número (fase 4)
            args[name] = json{{"number", 12.5}, {"decimals", 1}};
        else if (name == "savedDb" || name == "loadedDb" || name == "maxDb" || name == "minDb" ||
                 name == "amountDb") // objeto número con signo (lector de sesión, fase 4)
            args[name] = json{{"number", -3.0}, {"decimals", 1}, {"sign", "always"}};
        else if (name == "rate" || (name == "expected" && form.code != "session.invalidType") || name == "max" ||
                 name == "output" || name == "port")
            args[name] = 2;
        else
            args[name] = "X";
    }
    return args;
}

bool hasMarker(const et::TextForm& form, std::string_view name)
{
    for (const auto& marker : markersOf(form.es))
        if (marker == name)
            return true;
    return false;
}
} // namespace

TEST_CASE("ws334 engine text forms: es catalog equals the engine templates", "[ws334][i18n]")
{
    i18n::resetForTests();
    const auto es = readCatalog("engine/es.json");
    const auto en = readCatalog("engine/en.json");
    const auto context = readCatalog("context.json");
    const auto forms = et::textForms();
    REQUIRE(forms.size() == static_cast<std::size_t>(et::FormId::Count));

    std::set<std::string> tableKeys;
    std::size_t composed = 0;
    for (std::size_t index = 0; index < forms.size(); ++index)
    {
        const auto& form = forms[index];
        const std::string key = et::catalogKey(form);
        INFO("form " << index << ": " << key);
        REQUIRE(static_cast<std::size_t>(form.id) == index);
        REQUIRE(tableKeys.insert(key).second); // sin filas repetidas

        // La clave (o `_one` y `_other`) del catálogo es la plantilla del motor, carácter a carácter.
        std::vector<std::string> catalogKeys;
        if (form.esOne.empty())
        {
            REQUIRE(es.contains(key));
            CHECK(es.at(key).get<std::string>() == form.es);
            catalogKeys = {key};
        }
        else
        {
            REQUIRE(es.contains(key + "_one"));
            REQUIRE(es.contains(key + "_other"));
            CHECK(es.at(key + "_one").get<std::string>() == form.esOne);
            CHECK(es.at(key + "_other").get<std::string>() == form.es);
            catalogKeys = {key + "_one", key + "_other"};
        }
        for (const auto& catalogKey : catalogKeys)
        {
            INFO("catalog key " << catalogKey);
            CHECK(en.contains(catalogKey));      // sólo la existencia: no se comprueba el inglés
            CHECK(context.contains(catalogKey)); // una nota para el traductor por clave, también las `_other`
        }

        // Con argumentos de muestra, trJson en español reconstruye exactamente `message`.
        std::vector<std::int64_t> counts = {2};
        if (hasMarker(form, "count"))
            counts = {1, 2};
        for (const auto count : counts)
        {
            INFO("count " << count);
            const auto text = et::render(form.id, sampleArgs(form, count));
            REQUIRE(json::parse(text.args).is_object());
            const std::string baseKey = "engine." + std::string(form.channel) + "." + std::string(form.code);
            const auto rebuilt = i18n::trJson(baseKey, text.args);
            REQUIRE(rebuilt.has_value());
            CHECK(*rebuilt == text.message);
            CHECK(text.message.find('{') == std::string::npos); // ningún marcador sin resolver
            ++composed;
        }
    }
    CHECK(composed >= forms.size());

    // Lo que el catálogo del motor tiene y la tabla no: nada (desde la 3a `audio.deviceFailed` también es una fila).
    const std::set<std::string> outsideTable;
    for (const auto& item : es.items())
    {
        std::string key = item.key();
        for (const char* suffix : {"_one", "_other"})
            if (key.size() > std::string_view(suffix).size() &&
                key.compare(key.size() - std::string_view(suffix).size(), std::string::npos, suffix) == 0)
                key.erase(key.size() - std::string_view(suffix).size());
        INFO("catalog key without a form in the table: " << key);
        CHECK((tableKeys.count(key) == 1 || outsideTable.count(key) == 1));
    }
}

TEST_CASE("ws334 engine text functions: the Spanish texts stay as they always were", "[ws334]")
{
    SECTION("without a name there is the legacy text and no args")
    {
        const auto exception = et::pluginException("", et::Consequence::RawText);
        CHECK(exception.message ==
              "Un plugin dio un error interno al mostrar un valor. Se muestra el valor sin formato.");
        CHECK(exception.args.empty());
        const auto load = et::pluginLoadFailed("", et::causeUnprepared());
        CHECK(load.message == "No se pudo cargar un plugin: no se pudo preparar. Suena en seco.");
        CHECK(load.args.empty());
        CHECK(et::pluginNonFinite("").message == "Un plugin entrega muestras NaN o infinitas: el motor las silencia.");
        const auto channel = et::audioChannelRejected("", "Canal 3");
        CHECK(channel.message == "Canal 3 no suena: no se pudo montar en el motor.");
        CHECK_FALSE(channel.args.empty());                        // WS-348: «Canal N» viaja como dato
        CHECK(et::audioChannelRejected("", "Sala").args.empty()); // un texto que no es «Canal N» sigue sin `args`
        CHECK(et::pluginLoadFailedError(false, "", et::causeNoInstance()).message ==
              "No se pudo cargar un plugin: el formato no devolvió ninguna instancia");
    }
    SECTION("the open defects of the owner (E8) are kept: no final period and «1 muestras»")
    {
        CHECK(et::sessionPluginMissing("Pro-Q", "VST3").message ==
              "Falta Pro-Q (VST3); se conservan su estado y sus parámetros");
        CHECK(et::pluginLatencyDiffers("Faulty", 1, 500).message ==
              "Faulty: la latencia real es de 1 muestras y el catálogo anunciaba 500.");
    }
    SECTION("a cause is composed first, plural by count, and a plugin name is not read again as a template")
    {
        const auto one = et::pluginLoadFailed("Faulty", et::causeRejected(1, 48000, ""));
        CHECK(one.message == "No se pudo cargar Faulty: no acepta 1 canal a 48000 Hz. Suena en seco.");
        const auto threw = et::pluginLoadFailed("Faulty", et::causeRejected(2, 96000, "boom"));
        CHECK(threw.message ==
              "No se pudo cargar Faulty: no acepta 2 canales a 96000 Hz (excepción del plugin: boom). Suena en seco.");
        CHECK(et::pluginNoState("{count}").message == "{count} no entregó su estado: se conserva el último conocido.");
        CHECK(et::pluginLoadFailed("Faulty", et::causeText("texto del cargador")).message ==
              "No se pudo cargar Faulty: texto del cargador. Suena en seco.");
    }
    SECTION("args carry the form and the data, with a stable text")
    {
        CHECK(json::parse(et::pluginException("Faulty", et::Consequence::KeepsValue).args) ==
              json{{"plugin", "Faulty"}, {"form", "setValue.keepsValue"}});
        CHECK(json::parse(et::pluginLoadFailed("Faulty", nullptr).args) ==
              json{{"plugin", "Faulty"}, {"form", "noCause"}});
        CHECK(et::engineInternalError().args == "{}");
        CHECK(json::parse(et::limitRemoteClients(1).args) == json{{"max", 1}});
        CHECK(et::limitRemoteClients(1).message == "Has alcanzado el límite de 1 clientes remotos de esta edición.");
    }
    SECTION("2a2: ids and system texts travel as data, a channel without a name has no args")
    {
        CHECK(et::notFoundChannel("ch99").message == "No existe el canal ch99");
        CHECK(json::parse(et::notFoundChannel("ch99").args) == json{{"channel", "ch99"}});
        CHECK(et::notFoundConnection("in", "pl2", "ch1").message == "No existe la conexión in -> pl2 en ch1");
        CHECK(json::parse(et::controlOscPortBusy(9000).args) == json{{"port", 9000}});
        CHECK(json::parse(et::sessionIoSaveFailed("{reason}").args) ==
              json{{"reason", "{reason}"}, {"form", "saveFailed"}});
        CHECK(et::sessionIoSaveFailed("{reason}").message == "No se pudo guardar la sesión: {reason}");
        const auto unnamed = et::channelInputNotAudible("", "Canal 3");
        CHECK(unnamed.message.rfind("La entrada de Canal 3 no llega a su salida", 0) == 0);
        CHECK(json::parse(unnamed.args).at("channel").at("args") == json{{"number", 3}}); // WS-348
        CHECK(json::parse(et::channelInputNotAudible("Voz", "Canal 3").args) == json{{"channel", "Voz"}});
        CHECK(json::parse(et::badMessageListenNoOut().args) == json{{"form", "listenNoOut"}});
    }
}

TEST_CASE("ws334 engine text causes: the seven cause functions use a code of the table", "[ws334]")
{
    i18n::resetForTests();
    const std::vector<et::Cause> causes = {et::causeRejected(2, 48000, ""),
                                           et::causeRejected(1, 48000, "boom"),
                                           et::causeDuplicate(),
                                           et::causeFormatUnavailable("VST3"),
                                           et::causeCreateThrew("boom"),
                                           et::causeNoInstance(),
                                           et::causeUnprepared()};
    std::set<std::string> codes;
    for (const auto& cause : causes)
    {
        const std::string code = cause.at("code").get<std::string>();
        codes.insert(code);
        INFO(code);
        const auto message = et::causeMessage(cause);
        CHECK_FALSE(message.empty());
        CHECK(message != code); // una causa sin fila devolvería su código
        const auto rebuilt = i18n::trJson("engine.cause." + code, cause.at("args").dump());
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == message);
    }
    CHECK(codes.size() == 7);
}

// --- Fase 2a3: los motivos del motor tienen forma, con el español de siempre ---------------------------------------
// Corren en español: son tests de comportamiento (el texto de `message` no cambia y los `args` llevan la causa).

TEST_CASE("ws334 engine text 2a3: the engine's own reasons keep their Spanish and carry a cause", "[ws334]")
{
    i18n::resetForTests();
    SECTION("disk write causes: the same text as the atomic write always gave")
    {
        CHECK(et::causeMessage(et::causeIo("io.createFolder", "Acceso denegado", "")) ==
              "no se pudo crear la carpeta: Acceso denegado");
        CHECK(et::causeMessage(et::causeIo("io.openTemp", "", "")) == "no se pudo abrir el temporal para escribir");
        CHECK(et::causeMessage(et::causeIo("io.writeTemp", "", "")) == "error al escribir el temporal (\xC2\xBF"
                                                                       "disco lleno?)");
        CHECK(et::causeMessage(et::causeIo("io.flushTemp", "", "")) ==
              "no se pudo volcar el temporal a disco (FlushFileBuffers/fsync)");
        CHECK(et::causeMessage(et::causeIo("io.interrupted", "", "")) == "escritura interrumpida antes de renombrar");
        CHECK(et::causeMessage(et::causeIo("io.backupFailed", "x", "")) == "no se pudo crear la copia .bak: x");
        CHECK(et::causeMessage(et::causeIo("io.renameFailed", "x", "")) == "no se pudo renombrar el temporal: x");
        // Sin código conocido, el texto heredado (no hay forma que componer).
        const auto legacy = et::causeIo("", "", "texto del sistema");
        CHECK(legacy.is_string());
        CHECK(et::causeMessage(legacy) == "texto del sistema");
        CHECK(et::causeIo("io.noExiste", "", "texto").is_string());
        // El detalle del sistema no se interpreta: sus llaves y comillas entran como texto.
        CHECK(et::causeMessage(et::causeIo("io.renameFailed", "{port} \"x\"", "")) ==
              "no se pudo renombrar el temporal: {port} \"x\"");
    }
    SECTION("the reason travels as a cause object inside the error args")
    {
        const auto save = et::sessionIoSaveFailed(et::causeIo("io.renameFailed", "Access is denied.", ""));
        CHECK(save.message ==
              "No se pudo guardar la sesi\xC3\xB3n: no se pudo renombrar el temporal: Access is denied.");
        CHECK(json::parse(save.args) ==
              json{{"reason", {{"code", "io.renameFailed"}, {"args", {{"detail", "Access is denied."}}}}},
                   {"form", "saveFailed"}});
        const auto rebuilt = i18n::trJson("engine.error.session.io", save.args);
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == save.message);
        // Un motivo que es texto (del sistema o del lector de archivos) sigue viajando como texto.
        CHECK(json::parse(et::sessionIoOpenFailed(et::causeText("El archivo no es JSON")).args) ==
              json{{"reason", "El archivo no es JSON"}, {"form", "openFailed"}});
        CHECK(et::causeMessage(et::causeSessionFile("open")) == "No se pudo abrir el archivo de sesi\xC3\xB3n.");
        CHECK(et::causeMessage(et::causeSessionFile("read")) == "Error al leer el archivo de sesi\xC3\xB3n.");
    }
    SECTION("the startup notice keeps the double period it always had")
    {
        const auto notice = et::sessionOpenFailedNotice("C:/a/x.backline", et::causeSessionFile("open"));
        CHECK(notice.message ==
              "No se pudo abrir la sesi\xC3\xB3n \xC2\xAB"
              "C:/a/x.backline\xC2\xBB: No se pudo abrir el archivo de sesi\xC3\xB3n.. BacklineDSP ha empezado con una "
              "sesi\xC3\xB3n vac\xC3\xAD"
              "a.");
        const auto rebuilt = i18n::trJson("engine.notice.session.openFailed", notice.args);
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == notice.message);
    }
    SECTION("the three OSC failures and the range errors")
    {
        CHECK(et::controlOscInPortBusy(9000).message == "No se pudo abrir el puerto OSC UDP 9000 (\xC2\xBF"
                                                        "est\xC3\xA1 en uso?)");
        CHECK(et::controlOscReceiveFailed(9000).message ==
              "No se pudo iniciar la recepci\xC3\xB3n OSC en el puerto 9000");
        CHECK(et::controlOscOutputFailed("192.168.1.20", 9001, 9000).message ==
              "No se pudo abrir la salida OSC hacia 192.168.1.20:9001 (entrada 9000 cerrada)");
        CHECK(json::parse(et::controlOscOutputFailed("h", 9001, 9000).args) ==
              json{{"host", "h"}, {"port", 9001}, {"inPort", 9000}, {"form", "outputFailed"}});
        CHECK(et::badMessageSlotRange(2).message == "slot fuera de rango (0 a 2)");
        CHECK(json::parse(et::badMessageSlotRange(2).args) == json{{"max", 2}, {"form", "slotRange"}});
        CHECK(et::badMessageIndexRange(4).message == "index fuera de rango (0 a 4)");
        CHECK(et::badMessageLoopbackOutputClosed(5, "1, 2").message ==
              "La salida 5 no est\xC3\xA1 abierta (abiertas: 1, 2)");
        CHECK(et::badMessageLoopbackInputClosed(3, "1, 2").message ==
              "La entrada 3 no est\xC3\xA1 abierta (abiertas: 1, 2)");
    }
}

TEST_CASE("ws334 atomic write 2a3: a failure carries its cause code and the same Spanish text", "[ws334]")
{
    namespace sd = backlinedsp::session_detail;
    namespace fs = std::filesystem;
    testing::ScratchDir scratch("ws334f");
    const auto root = scratch.path();

    const auto good = sd::writeFileAtomic(root / "bien.txt", "x", false);
    CHECK(good.ok);
    CHECK(good.causeCode.empty());

    // Un archivo donde debería haber carpeta.
    {
        std::ofstream(root / "archivo.txt") << "x";
    }
    const auto folder = sd::writeFileAtomic(root / "archivo.txt" / "dentro.txt", "x", false);
    CHECK_FALSE(folder.ok);
    CHECK(folder.causeCode == "io.createFolder");
    CHECK_FALSE(folder.causeDetail.empty());
    CHECK(folder.error == "no se pudo crear la carpeta: " + folder.causeDetail);

    // El temporal es una carpeta: no se puede abrir.
    fs::create_directories(root / "tmp.txt.tmp");
    const auto temp = sd::writeFileAtomic(root / "tmp.txt", "x", false);
    CHECK(temp.causeCode == "io.openTemp");
    CHECK(temp.error == "no se pudo abrir el temporal para escribir");

    // Un corte simulado antes del rename.
    sd::AtomicWriteFaults faults;
    faults.beforeRename = [](const fs::path&) { return false; };
    const auto cut = sd::writeFileAtomic(root / "corte.txt", "x", false, &faults);
    CHECK(cut.causeCode == "io.interrupted");
    CHECK(cut.error == "escritura interrumpida antes de renombrar");

    // El destino es una carpeta no vacía: el rename falla con el texto del sistema.
    fs::create_directories(root / "destino.txt");
    {
        std::ofstream(root / "destino.txt" / "x.txt") << "x";
    }
    const auto rename = sd::writeFileAtomic(root / "destino.txt", "x", false);
    CHECK(rename.causeCode == "io.renameFailed");
    CHECK(rename.error == "no se pudo renombrar el temporal: " + rename.causeDetail);
    // La causa con forma y el texto de siempre dicen lo mismo.
    CHECK(et::causeMessage(et::causeIo(rename.causeCode, rename.causeDetail, rename.error)) == rename.error);

    // `session.fileUnreadable`: la forma viaja en el aviso de la carga.
    const auto loaded = loadSessionFile(root / "no-existe.backline");
    REQUIRE(loaded.issues.size() == 1);
    CHECK(loaded.issues[0].code == "session.fileUnreadable");
    CHECK(loaded.issues[0].causeForm == "open");
    CHECK(loaded.issues[0].message == "No se pudo abrir el archivo de sesi\xC3\xB3n.");
}

TEST_CASE("ws334 engine text 3a: the state texts keep their Spanish and publish a cause", "[ws334]")
{
    i18n::resetForTests();
    SECTION("device reasons: the same text the engine always gave")
    {
        CHECK(et::causeMessage(et::causeDeviceNoOutput("Salida X", "Simulated")) ==
              "no existe la salida 'Salida X' en Simulated");
        CHECK(et::causeMessage(et::causeDeviceNoChannel(true, 99, 8)) ==
              "el dispositivo no tiene el canal de entrada 99 (tiene 8)");
        CHECK(et::causeMessage(et::causeDeviceNoChannel(false, 3, 2)) ==
              "el dispositivo no tiene el canal de salida 3 (tiene 2)");
        CHECK(et::causeMessage(et::causeDeviceRateUnsupported(22050)) == "el dispositivo no admite 22050 Hz");
        CHECK(et::causeMessage(et::causeDeviceDriverError("fallo del driver")) == "error del driver: fallo del driver");
        CHECK(et::causeMessage(et::causeAsioInitFailed("")) == "el driver no se inicializa (\xC2\xBF"
                                                               "interfaz desconectada?)");
        CHECK(et::causeMessage(et::causeAsioInitFailed("sin respuesta")) ==
              "el driver no se inicializa: sin respuesta (\xC2\xBF"
              "interfaz desconectada?)");
        CHECK(et::causeMessage(et::causeControlMidiNotFound("Pedal")) ==
              "No se encontr\xC3\xB3 el dispositivo MIDI \"Pedal\"");
        CHECK(et::causeMessage(et::causeControlInternal("channel.set", "midi", "boom")) ==
              "Error interno al aplicar \xC2\xAB"
              "channel.set\xC2\xBB (midi): el motor sigue (boom)");
    }
    SECTION("a cause travels as text inside the state and comes back whole")
    {
        const auto cause = et::causeDeviceNoInput("Entrada X", "Simulated");
        const auto text = et::causeToText(cause);
        CHECK(json::parse(text) ==
              json{{"code", "device.noInput"}, {"args", {{"device", "Entrada X"}, {"backend", "Simulated"}}}});
        CHECK(et::causeFromText(text) == cause);
        CHECK(et::statusMessage(text) == "no existe la entrada 'Entrada X' en Simulated");
        // Un texto o nada no tiene causa: el estado no publica `args` y el cliente enseña el texto.
        CHECK(et::causeToText(et::causeText("texto del driver")).empty());
        CHECK(et::causeToText(et::Cause()).empty());
        CHECK(et::causeFromText("").is_null());
        CHECK(et::causeFromText("no es json").is_null());
        CHECK(et::statusMessage("").empty());
    }
    SECTION("the four state fields wrap the cause under their own code")
    {
        const auto text = et::causeToText(et::causeLoopbackCancelled());
        const auto published = et::statusPublish(et::StatusField::AudioLoopbackError, text);
        CHECK(published.code == "audio.loopbackError");
        CHECK(json::parse(published.args) ==
              json{{"cause", {{"code", "loopback.cancelled"}, {"args", json::object()}}}});
        CHECK(et::statusPublish(et::StatusField::AudioLastError, text).code == "audio.lastError");
        CHECK(et::statusPublish(et::StatusField::AudioDeviceError, text).code == "audio.deviceError");
        CHECK(et::statusPublish(et::StatusField::ControlLastError, text).code == "control.lastError");
        CHECK(et::statusPublish(et::StatusField::AudioLastError, "").code.empty());
        json object = {{"lastError", "medida cancelada"}};
        et::addStatusCause(object, "lastErrorCode", "lastErrorArgs", et::StatusField::AudioLastError, "");
        CHECK(object == json{{"lastError", "medida cancelada"}}); // sin forma, el documento no cambia
        et::addStatusCause(object, "lastErrorCode", "lastErrorArgs", et::StatusField::AudioLastError, text);
        CHECK(object.at("lastErrorCode") == "audio.lastError");
        CHECK(object.at("lastError") == "medida cancelada");
    }
    SECTION("the notices and errors of the device keep their wording")
    {
        CHECK(et::audioDeviceLost(et::causeDeviceStreamStopped()).message ==
              "Se perdi\xC3\xB3 el dispositivo de audio: el driver detuvo el stream. El motor lo reintenta.");
        CHECK(et::audioDeviceLost(et::Cause()).message ==
              "Se perdi\xC3\xB3 el dispositivo de audio. El motor lo reintenta.");
        CHECK(json::parse(et::audioDeviceLost(et::Cause()).args) == json{{"form", "noReason"}});
        CHECK(et::audioDeviceRestored().message == "El dispositivo de audio volvi\xC3\xB3");
        CHECK(et::audioDeviceFailed(et::causeText("fallo del driver")).message ==
              "No se pudo abrir el dispositivo de audio: fallo del driver");
        CHECK(et::audioDeviceFailedKeepsPrevious(et::causeText("x"), "Dev (Backend)").message ==
              "No se pudo abrir el dispositivo de audio: x. Sigue sonando el anterior, Dev (Backend)");
        // El error de una orden con texto del driver no lleva forma; con una causa del motor, sí.
        const auto plain = et::errorAudioDeviceFailed(et::causeText("fallo del driver"));
        CHECK(plain.message == "fallo del driver");
        CHECK(plain.args.empty());
        const auto structured = et::errorAudioDeviceFailed(et::causeDeviceNoOpen());
        CHECK(structured.message == "este motor no abre dispositivos de audio");
        CHECK_FALSE(structured.args.empty());
        const auto timedOut = et::errorAudioDeviceFailedTimedOut(et::causeDeviceTimedOut(2000));
        CHECK(timedOut.message ==
              "El dispositivo no respondi\xC3\xB3 a tiempo: el dispositivo no respondi\xC3\xB3 en 2000 ms");
        const auto rebuilt = i18n::trJson("engine.error.audio.deviceFailed", timedOut.args);
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == timedOut.message);
    }
}

TEST_CASE("ws334 engine text 4ab: decimal() rounds like snprintf and refuses what the client cannot show", "[ws334]")
{
    const auto latency = et::decimal(3.7654, 2);
    REQUIRE(latency.has_value());
    CHECK((*latency)["number"].get<double>() == 3.77);
    CHECK((*latency)["decimals"] == 2);
    CHECK_FALSE(latency->contains("sign"));

    const auto signedDb = et::decimal(-3.0, 1, true);
    REQUIRE(signedDb.has_value());
    CHECK((*signedDb)["sign"] == "always");
    CHECK((*signedDb)["number"].get<double>() == -3.0);

    // Un negativo que redondea a cero queda -0 (paridad con `signedDbText`: «-0,04» sale «−0,0»); el cero sin signo,
    // no.
    const auto minusZero = et::decimal(-0.04, 1, true);
    REQUIRE(minusZero.has_value());
    CHECK(std::signbit((*minusZero)["number"].get<double>()));
    const auto zero = et::decimal(0.0, 1, true);
    REQUIRE(zero.has_value());
    CHECK_FALSE(std::signbit((*zero)["number"].get<double>()));

    CHECK_FALSE(et::decimal(std::nan(""), 1).has_value());
    CHECK_FALSE(et::decimal(1.0e6, 1).has_value());
    CHECK_FALSE(et::decimal(-1.0e6, 1).has_value());
    CHECK(et::decimal(999999.9, 1).has_value());
    CHECK_FALSE(et::decimal(1.0, 4).has_value());
    CHECK_FALSE(et::decimal(1.0, -1).has_value());

    // B1 de la revisión 4ab: el número es el double más cercano al decimal (sin `from_chars` de coma flotante).
    CHECK((*et::decimal(87.54, 1))["number"].get<double>() == 87.5);
    CHECK((*et::decimal(0.1 + 0.2, 3))["number"].get<double>() == 0.3);
    CHECK((*et::decimal(999999.999, 3))["number"].get<double>() == 999999.999);
    CHECK((*et::decimal(-12.0, 0))["number"].get<double>() == -12.0);
    CHECK((*et::decimal(1.005, 2))["number"].get<double>() == 1.0); // el binario de 1,005 es 1,00499...: como snprintf
}
