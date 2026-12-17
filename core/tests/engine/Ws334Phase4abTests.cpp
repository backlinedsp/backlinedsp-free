// WS-334 (fase 4ab, checkpoint C2): los textos que el motor escribía en español sin forma ganan código + args. Estos
// tests son de comportamiento y van en español: (1) cada texto conserva EXACTAMENTE su frase de siempre (literales
// copiados del código de HEAD; las dos líneas con decimal, D1, pasan a coma); (2) los args reconstruyen el mensaje con
// el catálogo `es` (también con dos niveles de causas y objetos número); (3) el cargador de plugins, los avisos de
// dispositivo y los dos motivos juntos. Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "audio/DeviceCatalog.h"
#include "audio/DeviceFault.h"
#include "backlinedsp/i18n/I18n.h"
#include "engine/AudioCommands.h" // audioDeviceDescriptionJson
#include "protocol/EngineTexts.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <string>

namespace et = backlinedsp::engine_texts;
namespace ad = backlinedsp::audio_detail;
namespace i18n = backlinedsp::i18n;
using json = nlohmann::json;

namespace
{
/// El texto del motor y, si lleva `args`, el mismo texto recompuesto con el catálogo `es`.
void checkText(const et::EngineText& text, std::string_view channel, std::string_view code, const std::string& expected)
{
    INFO(expected);
    CHECK(text.message == expected);
    if (text.args.empty())
        return;
    const auto rebuilt = i18n::trJson("engine." + std::string(channel) + "." + std::string(code), text.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == expected);
}
} // namespace

TEST_CASE("ws334 4ab notices: the Spanish of every notice stays as it always was", "[ws334]")
{
    i18n::resetForTests();
    checkText(et::channelListenExpired("Voz", "Canal 3"), "notice", "channel.listenExpired",
              "«Escuchar entrada» de Voz se soltó: el cliente dejó de confirmar la pulsación");
    // WS-348: sin nombre propio, «Canal 3» sale igual y el número viaja como dato.
    checkText(et::channelListenExpired("", "Canal 3"), "notice", "channel.listenExpired",
              "«Escuchar entrada» de Canal 3 se soltó: el cliente dejó de confirmar la pulsación");
    CHECK_FALSE(et::channelListenExpired("", "Canal 3").args.empty());
    checkText(et::pluginListenExpired("Comp", false, {}, {}), "notice", "plugin.listenExpired",
              "«Escuchar sin plugin» de Comp se soltó: el cliente dejó de confirmar la pulsación");
    checkText(et::pluginListenExpired("Comp", true, "Voz", "Voz"), "notice", "plugin.listenExpired",
              "«Escuchar sin plugin» de Comp (Voz) se soltó: el cliente dejó de confirmar la pulsación");
    // canal sin nombre propio (WS-348: el número viaja como dato)
    checkText(et::pluginListenExpired("Comp", true, "", "Canal 3"), "notice", "plugin.listenExpired",
              "«Escuchar sin plugin» de Comp (Canal 3) se soltó: el cliente dejó de confirmar la pulsación");
    CHECK_FALSE(et::pluginListenExpired("Comp", true, "", "Canal 3").args.empty());
    CHECK(et::pluginListenExpired("", false, {}, {}).message ==
          "«Escuchar sin plugin» de Un plugin se soltó: el cliente dejó de confirmar la pulsación");
    CHECK(et::pluginListenExpired("", false, {}, {}).args.empty());
    checkText(et::licenseOverLimit(5, 12, "BacklineDSP Free", 4, 10), "notice", "license.overLimit",
              "La sesión tiene 5 canales y 12 plugins; BacklineDSP Free procesa 4 y 10. El resto se conserva pero no "
              "suena.");
    checkText(et::listenUnavailableMissingChannels("3, 4"), "notice", "listen.unavailable",
              "La escucha no está disponible: el dispositivo no tiene la salida 3, 4. Los solos suenan en la PA hasta "
              "que elijas otras salidas.");
    checkText(et::listenUnavailableOverlap(), "notice", "listen.unavailable",
              "La escucha no está disponible: una de sus salidas es también la de un canal. Los solos suenan en la PA "
              "hasta que cambies una de las dos.");
    checkText(et::panicOn(), "notice", "panic.on",
              "PÁNICO activo: todos los plugins en bypass y los envíos a bus en silencio");
    checkText(et::panicOff(), "notice", "panic.off",
              "Pánico desactivado: cada plugin vuelve a su bypass y cada envío a su nivel");
    checkText(et::networkLanFailed(9470, "0.0.0.0", "Address already in use", false), "notice", "network.lanFailed",
              "No se pudo reatar el puerto 9470 en 0.0.0.0: Address already in use");
    checkText(et::networkLanFailed(9470, "127.0.0.1", "Address already in use", true), "notice", "network.lanFailed",
              "No se pudo reatar el puerto 9470 en 127.0.0.1: Address already in use (tampoco se pudo restaurar la "
              "escucha anterior)");
    checkText(et::networkLanNotStarted(), "notice", "network.lanFailed", "El servidor no está arrancado");
    checkText(et::sessionRecoveryKept(), "notice", "session.recoveryKept",
              "No se pudo apartar un autoguardado: se conserva en su carpeta y se ofrecerá otra vez al abrir "
              "BacklineDSP.");
    checkText(et::sessionOriginalCopyFailed("show.backline"), "notice", "session.originalCopyFailed",
              "No se pudo guardar una copia del archivo original de «show.backline»; la sesión se guardó igualmente.");
    checkText(et::channelChainOutGainRetired("Voz", "Canal 3"), "notice", "channel.chainOutGainRetired",
              "Voz: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. Ajusta el fader si hace "
              "falta.");
    checkText(et::channelChainOutGainRetired("", "Canal 3"), "notice", "channel.chainOutGainRetired",
              "Canal 3: la ganancia de salida de la cadena ya no existe; chainOutGainDb se ignora. Ajusta el fader si "
              "hace falta.");
    checkText(et::soloCleared("listenOutputsChanged"), "notice", "solo.cleared",
              "Se han quitado los solos: la salida de escucha cambió o se quitó.");
    checkText(et::soloCleared("deviceChanged"), "notice", "solo.cleared",
              "Se han quitado los solos: el dispositivo de audio cambió o dejó de estar disponible.");
    checkText(et::soloCleared("listenChanged"), "notice", "solo.cleared",
              "Se han quitado los solos: ha cambiado por dónde suenan (la salida de escucha o el dispositivo).");
    checkText(et::moduleUnavailable("pro.rack"), "notice", "engine.moduleUnavailable",
              "El módulo «pro.rack» no se pudo arrancar; BacklineDSP sigue sin él.");
    checkText(et::moduleUnavailable(""), "notice", "engine.moduleUnavailable",
              "El módulo «sin id» no se pudo arrancar; BacklineDSP sigue sin él.");
    checkText(et::pluginSlowState("Comp", 812), "notice", "plugin.slowState",
              "Comp tardó 812 ms en entregar su estado.");
    checkText(
        et::thumbnailUnavailable("Comp"), "notice", "thumbnail.unavailable",
        "No se pudo capturar el editor de Comp (imagen sin contenido): se conserva la miniatura anterior o la del "
        "catálogo");
    CHECK(et::thumbnailUnavailable("").message ==
          "No se pudo capturar el editor de un plugin (imagen sin contenido): se conserva la miniatura anterior o la "
          "del catálogo");
    CHECK(et::thumbnailUnavailable("").args.empty());
    checkText(et::dataMigrated(), "notice", "data.migrated",
              "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya no los "
              "encontrará.");
    checkText(
        et::dataMigrationPartial("a.json, b.json", 0), "notice", "data.migrationPartial",
        "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: a.json, b.json. Siguen "
        "en Workstage; se reintentará al abrir BacklineDSP.");
    checkText(
        et::dataMigrationPartial("a.json, b.json, c.json", 4), "notice", "data.migrationPartial",
        "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: a.json, b.json, c.json "
        "y 4 más. Siguen en Workstage; se reintentará al abrir BacklineDSP.");
    checkText(et::dataMigrationPostponed(), "notice", "data.migrationPostponed",
              "Workstage sigue abierto: ciérralo y vuelve a abrir BacklineDSP para traer tus ajustes.");
    checkText(et::sessionNewerSchema(7, 5), "notice", "session.newerSchema",
              "Esta sesión se guardó con una versión más nueva de BacklineDSP. Se abre en sólo lectura: usa «Guardar "
              "como» para conservarla (esquema 7; esta versión entiende hasta 5).");
    checkText(et::internalCommandError("channel.set"), "error", "internal",
              "Error interno al aplicar «channel.set»: el motor sigue");
}

TEST_CASE("ws334 4ab decimals: the latency and the delivered percentage travel as number objects (D1)", "[ws334]")
{
    i18n::resetForTests();
    const auto measured = et::audioLoopbackMeasured(1, 2, 3.7654, 181, 64, 64, 53);
    // D1 (dueño): el decimal pasa a coma en español («3,77 ms»; antes «3.77 ms»).
    CHECK(measured.message ==
          "Latencia real (salida 1 -> entrada 2): 3,77 ms (181 muestras); el driver informa 64 + 64 y "
          "quedan 53 sin declarar");
    const auto args = json::parse(measured.args);
    CHECK(args.at("latencyMs").at("decimals") == 2);
    CHECK(args.at("latencyMs").at("number").get<double>() == 3.77);
    checkText(measured, "notice", "audio.loopback", measured.message);
    // Un valor que no cabe en un objeto número sale sin `args`, en español y con coma (QA C3 de la ronda 4ab).
    const auto huge = et::audioLoopbackMeasured(1, 2, 2.0e9, 1, 1, 1, 1);
    CHECK(huge.args.empty());
    CHECK(huge.message.find("2000000000,00 ms") != std::string::npos);

    // La reserva de la cadencia (un porcentaje fuera de rango) también escribe con coma y es texto, no causa.
    const auto hugeCadence = et::causeDeviceCadenceFailed(128, 2.0e9);
    REQUIRE(hugeCadence.is_string());
    CHECK(hugeCadence.get<std::string>().find("2000000000,0 %") != std::string::npos);

    const auto cadence = et::causeDeviceCadenceFailed(128, 87.54);
    CHECK(et::causeMessage(cadence) ==
          "el driver no cumple el buffer de 128 muestras: entregó el 87,5 % del audio en tiempo real");
    const auto fault = ad::DeviceFault::of(cadence);
    CHECK_FALSE(fault.cause.empty());
    const auto published = et::statusPublish(et::StatusField::AudioLastError, fault.cause);
    const auto rebuilt = i18n::trJson("engine.status." + published.code, published.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == fault.text);
}

TEST_CASE("ws334 4ab device: two reasons in one travel as two levels of causes", "[ws334]")
{
    i18n::resetForTests();
    const auto error = ad::DeviceFault::of(et::causeDeviceNoOpen());
    const auto restore = ad::DeviceFault::of(et::causeDeviceNoAnswer());
    const auto both = ad::DeviceFault::combined(error, restore);
    CHECK(both.text == error.text + "; tampoco se pudo volver al anterior: " + restore.text);
    CHECK_FALSE(both.cause.empty());
    // La tercera frase del arquitecto: `engine.status.audio.lastError` con `restoreFailed` de dos niveles.
    const auto published = et::statusPublish(et::StatusField::AudioLastError, both.cause);
    CHECK(published.code == "audio.lastError");
    const auto rebuilt = i18n::trJson("engine.status." + published.code, published.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == both.text);
    // Si una parte es texto de un driver, vale como texto dentro de la causa.
    const auto driver = ad::DeviceFault::plain("El dispositivo está en uso");
    const auto mixed = ad::DeviceFault::combined(driver, restore);
    CHECK(mixed.text == "El dispositivo está en uso; tampoco se pudo volver al anterior: " + restore.text);
    const auto mixedPublished = et::statusPublish(et::StatusField::AudioLastError, mixed.cause);
    const auto mixedRebuilt = i18n::trJson("engine.status." + mixedPublished.code, mixedPublished.args);
    REQUIRE(mixedRebuilt.has_value());
    CHECK(*mixedRebuilt == mixed.text);
    // Sin segundo motivo, el fallo es el primero tal cual; si una parte es español del motor sin forma, el todo
    // también.
    CHECK(ad::DeviceFault::combined(error, {}).text == error.text);
    const auto unformed = ad::DeviceFault::combined(ad::DeviceFault::unformedText("texto del test"), restore);
    CHECK(unformed.unformed);
    CHECK(unformed.cause.empty());
}

TEST_CASE("ws334 4ab loader: every loader text round trips through loaderCause", "[ws334]")
{
    i18n::resetForTests();
    const std::vector<std::string> texts = {
        et::loaderFormatCreateFailed(),
        et::loaderInvalidVst3Uid(),
        et::loaderInvalidAuUid(),
        et::loaderEmptyClapUid(),
        et::loaderNoPath(),
        et::loaderClapBinary("Acceso denegado (5)"),
        et::loaderClapBinary("el módulo (x) no existe"), // un detalle con paréntesis
        et::loaderClapBundle(),
        et::loaderClapNoEntry(),
        et::loaderClapVersion("1.2"),
        et::loaderClapEntryInit(),
        et::loaderClapNoFactory(),
        et::loaderClapUnknownId("com.acme.synth"),
        et::loaderClapPluginInit("com.acme.synth"),
    };
    for (const auto& text : texts)
    {
        INFO(text);
        const auto cause = et::loaderCause(text);
        REQUIRE(cause.is_object());
        CHECK(et::causeMessage(cause) == text); // el español de siempre
        const auto code = cause.at("code").get<std::string>();
        const auto rebuilt = i18n::trJson("engine.cause." + code, cause.at("args").dump());
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == text);
    }
    CHECK(et::loaderClapBinary("el módulo (x) no existe") == "no se pudo cargar el binario (el módulo (x) no existe)");
    // Un texto ajeno (JUCE, el sistema o el plugin) sigue siendo texto.
    const auto foreign = et::loaderCause("The plug-in crashed during creation");
    CHECK(foreign.is_string());
    CHECK(et::causeMessage(foreign) == "The plug-in crashed during creation");
}

TEST_CASE("ws334 4ab device warnings: each warning has its cause and the lists keep the same size", "[ws334]")
{
    i18n::resetForTests();
    backlinedsp::AudioDeviceSetup wanted;
    wanted.backend = "ASIO";
    wanted.inputDevice = "In X";
    wanted.outputDevice = "Out X";
    backlinedsp::AudioBackendDevices system;
    system.backend = "Windows Audio";
    system.defaultInput = "Mic";
    system.defaultOutput = "Altavoces";
    // Backend que no existe: el del sistema.
    auto resolved = ad::resolveDevices(wanted, nullptr, system);
    REQUIRE(resolved.warnings.size() == 1);
    REQUIRE(resolved.warningCauses.size() == 1);
    CHECK(resolved.warnings[0] ==
          "no existe el tipo de dispositivo 'ASIO' en esta máquina: se usa 'Windows Audio' con los dispositivos del "
          "sistema (entrada 'Mic', salida 'Altavoces')");
    CHECK(et::causeMessage(et::causeFromText(resolved.warningCauses[0])) == resolved.warnings[0]);
    // Dispositivo que no existe en un backend con dispositivo del sistema: sólo ese lado cambia.
    backlinedsp::AudioBackendDevices wasapi;
    wasapi.backend = "Windows Audio";
    wasapi.inputs = {"Mic"};
    wasapi.outputs = {"Altavoces"};
    wasapi.defaultInput = "Mic";
    wasapi.defaultOutput = "Altavoces";
    wanted.backend = "Windows Audio";
    resolved = ad::resolveDevices(wanted, &wasapi, system);
    REQUIRE(resolved.warnings.size() == 2);
    CHECK(resolved.warnings[0] ==
          "no existe la salida 'Out X' en Windows Audio en esta máquina: se usa la del sistema ('Altavoces')");
    CHECK(resolved.warnings[1] ==
          "no existe la entrada 'In X' en Windows Audio en esta máquina: se usa la del sistema ('Mic')");
    REQUIRE(resolved.warningCauses.size() == resolved.warnings.size());
    for (std::size_t i = 0; i < resolved.warnings.size(); ++i)
    {
        const auto cause = et::causeFromText(resolved.warningCauses[i]);
        CHECK(et::causeMessage(cause) == resolved.warnings[i]);
        const auto text = et::audioDeviceMissing(cause);
        CHECK(text.message == resolved.warnings[i]);
        const auto rebuilt = i18n::trJson("engine.notice.audio.deviceMissing", text.args);
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == resolved.warnings[i]);
    }
    // La descripción publica `warningCauses` sólo si alguno tiene forma.
    backlinedsp::AudioDeviceDescription description;
    description.warnings = resolved.warnings;
    CHECK_FALSE(backlinedsp::audioDeviceDescriptionJson(description).contains("warningCauses"));
    description.warningCauses = resolved.warningCauses;
    const auto published = backlinedsp::audioDeviceDescriptionJson(description);
    REQUIRE(published.contains("warningCauses"));
    CHECK(published.at("warningCauses").size() == published.at("warnings").size());
    CHECK(published.at("warningCauses")[0].at("code") == "device.outputSubstituted");
    // El backend simulado.
    CHECK(et::causeMessage(et::causeDeviceSimulated("backend", "ASIO", {}, "simulated")) ==
          "no existe el backend 'ASIO' en esta máquina: se usa 'simulated'");
    CHECK(et::causeMessage(et::causeDeviceSimulated("output", "Out X", "simulated", "Sim A")) ==
          "no existe la salida 'Out X' en simulated en esta máquina: se usa 'Sim A'");
}

TEST_CASE("ws334 4ab numbers: engine and client write the same objects", "[ws334]")
{
    i18n::resetForTests();
    // Un objeto número dentro de una causa dentro de una causa compone igual que el motor.
    const auto cause = et::causeDeviceRestoreFailed(et::causeDeviceCadenceFailed(256, 50.0), et::causeDeviceNoAnswer());
    const auto text = et::causeMessage(cause);
    CHECK(text ==
          "el driver no cumple el buffer de 256 muestras: entregó el 50,0 % del audio en tiempo real; tampoco se "
          "pudo volver al anterior: " +
              et::causeMessage(et::causeDeviceNoAnswer()));
    const auto published = et::statusPublish(et::StatusField::AudioDeviceError, et::causeToText(cause));
    const auto rebuilt = i18n::trJson("engine.status." + published.code, published.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == text);
}

TEST_CASE("ws334 4ab depth: argsDepth counts the levels of causes from the text", "[ws334]")
{
    CHECK(et::argsDepth(json::object()) == 0);
    CHECK(et::argsDepth(json{{"plugin", "Gate"}, {"ms", 5}}) == 0);
    // Un objeto número no es un nivel.
    CHECK(et::argsDepth(json{{"latencyMs", *et::decimal(3.77, 2)}}) == 0);
    // Texto -> causa = 1; texto -> causa -> causa = 2 (`device.restoreFailed` con dos causas del motor).
    const auto one = json{{"cause", et::causeDeviceNoOpen()}};
    CHECK(et::argsDepth(one) == 1);
    const auto both = ad::DeviceFault::combined(ad::DeviceFault::of(et::causeDeviceNoOpen()),
                                                ad::DeviceFault::of(et::causeDeviceNoAnswer()));
    const auto two = json{{"cause", json::parse(both.cause)}};
    CHECK(et::argsDepth(two) == 2);
    // Una causa con un número dentro sigue en 1.
    CHECK(et::argsDepth(json{{"cause", et::causeDeviceCadenceFailed(128, 87.5)}}) == 1);
    // Un tercer nivel cuenta 3 (el cliente no lo compone).
    const json three{
        {"cause", {{"code", "a"}, {"args", {{"cause", {{"code", "b"}, {"args", {{"cause", one["cause"]}}}}}}}}}};
    CHECK(et::argsDepth(three) == 3);
    // Un texto que parece una causa pero es un dato (sin `code`) no cuenta.
    CHECK(et::argsDepth(json{{"detail", json{{"x", 1}}}}) == 0);
}
