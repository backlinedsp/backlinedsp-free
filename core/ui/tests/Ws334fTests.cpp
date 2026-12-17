// WS-334 (3b): la interfaz de escritorio compone los cuatro textos libres del ESTADO del motor (`lastError` del audio,
// `error` de un dispositivo, `error` del loopback y `control.lastError`) con su causa (`…Code`/`…Args`,
// `engine.status.*`). Lógica pura, sin ventanas ni red. Los casos de función (proyección, respaldos, identidad, español
// idéntico) corren en español y NO son tests de idioma; el único de idioma es el último, con una muestra en inglés
// (regla del proyecto, 2026-12-10). Nombres de TEST_CASE sólo ASCII.

#include "Ws060aFixtures.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/EngineText.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

namespace
{
struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests();
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

// Lo que el motor 3a publica para `audio.setDevice` con 22050 Hz: el texto de siempre y la causa con forma.
const std::string kRateEs = "el dispositivo no admite 22050 Hz";
const std::string kRateCause = R"({"code":"device.rateUnsupported","args":{"rate":22050}})";
const json kRateArgs = json::parse(R"({"cause":{"code":"device.rateUnsupported","args":{"rate":22050}}})");

RackState projectDocument(const json& doc)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{10, doc.dump()}));
    return projectRackState(mirror.project(kReferenceLimits), {});
}

json documentWithStatusFields(const char* code, const json& args)
{
    auto doc = ws060a::fixture();
    auto& audio = doc["engine"]["audio"];
    audio["state"] = "running";
    audio["lastError"] = kRateEs;
    audio["lastErrorCode"] = code;
    audio["lastErrorArgs"] = args;
    doc["engine"]["audio"]["loopback"] = {{"phase", "idle"},
                                          {"id", 2},
                                          {"error", "medida cancelada"},
                                          {"errorCode", "audio.loopbackError"},
                                          {"errorArgs", {{"cause", {{"code", "loopback.cancelled"}}}}}};
    doc["control"]["lastError"] = "No existe el canal 9";
    doc["control"]["lastErrorCode"] = "control.lastError";
    doc["control"]["lastErrorArgs"] = {{"cause", {{"code", "control.noChannel"}, {"args", {{"channel", "9"}}}}}};
    return doc;
}
} // namespace

TEST_CASE("ws334f status text: Spanish composes to the engine message and every fallback keeps it",
          "[ws334f][engine-text]")
{
    LanguageGuard guard;
    // Con causa, en español, sale lo mismo que mandó el motor.
    CHECK(composeStatusText("audio.lastError", kRateCause, kRateEs) == kRateEs);
    CHECK(composeStatusText("control.lastError", R"({"code":"control.noChannel","args":{"channel":"9"}})",
                            "No existe el canal 9") == "No existe el canal 9");
    // La causa de la medida cancelada compone de verdad (si se renombra la clave, esto lo dice).
    CHECK(composeStatusText("audio.loopbackError", R"({"code":"loopback.cancelled"})", "x") == "medida cancelada");
    // La frase de la interfaz «no respondió a tiempo» es la del catálogo (si divergen, esto lo dice).
    CHECK(composeStatusText("audio.deviceError", R"({"code":"device.noAnswer"})", "x") ==
          "el dispositivo no respondi\xC3\xB3 a tiempo");
    // Sin causa (un motor anterior o un texto del driver), con una ilegible o que no es un objeto: el texto.
    CHECK(composeStatusText("audio.lastError", {}, "texto del motor") == "texto del motor");
    CHECK(
        composeStatusText("audio.lastError", kRateCause, "").empty()); // sin texto no hay fallo, aunque quede una causa
    CHECK(composeStatusText("audio.lastError", "{no es json", "texto del motor") == "texto del motor");
    CHECK(composeStatusText("audio.lastError", "[1,2]", "texto del motor") == "texto del motor");
    // Código del campo desconocido o vacío, causa desconocida, o un marcador sin valor: el texto.
    CHECK(composeStatusText("audio.otro", kRateCause, "texto del motor") == "texto del motor");
    CHECK(composeStatusText("", kRateCause, "texto del motor") == "texto del motor");
    CHECK(composeStatusText("audio.lastError", R"({"code":"causa.nueva","args":{}})", "texto del motor") ==
          "texto del motor");
    CHECK(composeStatusText("audio.lastError", R"({"code":"device.rateUnsupported","args":{}})", "texto del motor") ==
          "texto del motor");
    // Lo que da el driver entra como dato y no se interpreta.
    const std::string driverCause = R"({"code":"device.noOutput","args":{"device":"{rate} \"A\"","backend":"ASIO"}})";
    const std::string driverText = "no existe la salida '{rate} \"A\"' en ASIO";
    CHECK(composeStatusText("audio.lastError", driverCause, "x") == driverText);
}

TEST_CASE("ws334f projection: the cause is copied as text only when the code is the field's", "[ws334f][projection]")
{
    LanguageGuard guard;
    // Motor con causa: los cuatro campos la traen.
    auto s = projectDocument(documentWithStatusFields("audio.lastError", kRateArgs));
    CHECK(s.io.lastError == kRateEs);
    CHECK(json::parse(s.io.lastErrorCause) == json::parse(kRateCause));
    CHECK(s.io.loopback.error == "medida cancelada");
    CHECK(json::parse(s.io.loopback.errorCause) == json{{"code", "loopback.cancelled"}});
    CHECK(s.control.lastError == "No existe el canal 9");
    CHECK(json::parse(s.control.lastErrorCause) == json{{"code", "control.noChannel"}, {"args", {{"channel", "9"}}}});

    // Un código que no es el del campo (un motor más nuevo), unos `args` que no son un objeto o sin `cause`: sin causa.
    CHECK(projectDocument(documentWithStatusFields("audio.otro", kRateArgs)).io.lastErrorCause.empty());
    CHECK(projectDocument(documentWithStatusFields("audio.lastError", "texto")).io.lastErrorCause.empty());
    CHECK(projectDocument(documentWithStatusFields("audio.lastError", json::array())).io.lastErrorCause.empty());
    CHECK(projectDocument(documentWithStatusFields("audio.lastError", json::object())).io.lastErrorCause.empty());
    CHECK(projectDocument(documentWithStatusFields("audio.lastError", json{{"cause", "texto"}}))
              .io.lastErrorCause.empty());
    // El texto sigue llegando igual en todos los casos.
    CHECK(projectDocument(documentWithStatusFields("audio.otro", kRateArgs)).io.lastError == kRateEs);

    // Un motor anterior no manda ni código ni args.
    auto old = documentWithStatusFields("audio.lastError", kRateArgs);
    for (const char* key : {"lastErrorCode", "lastErrorArgs"})
    {
        old["engine"]["audio"].erase(key);
        old["control"].erase(key);
    }
    old["engine"]["audio"]["loopback"].erase("errorCode");
    old["engine"]["audio"]["loopback"].erase("errorArgs");
    s = projectDocument(old);
    CHECK(s.io.lastError == kRateEs);
    CHECK(s.io.lastErrorCause.empty());
    CHECK(s.io.loopback.errorCause.empty());
    CHECK(s.control.lastErrorCause.empty());

    // Dispositivos de la lista (`audio.listDevices`).
    const auto devices = parseAudioDevices(
        R"({"backends": [{"name": "ASIO", "devices": [
            {"name": "Volt", "error": "no existe el driver ASIO 'Volt' en el registro", "errorCode": "audio.deviceError",
             "errorArgs": {"cause": {"code": "asio.noDriver", "args": {"name": "Volt"}}}},
            {"name": "Otro", "error": "texto del driver"}]}]})");
    REQUIRE(devices.size() == 2);
    CHECK(json::parse(devices[0].errorCause) == json::parse(R"({"code":"asio.noDriver","args":{"name":"Volt"}})"));
    CHECK(devices[1].errorCause.empty());
    CHECK(devices[1].error == "texto del driver");
}

TEST_CASE("ws334f ui texts: Spanish is identical with and without the cause and the identity keeps the raw text",
          "[ws334f][ui-texts]")
{
    LanguageGuard guard;
    // Motivo de «se restauró el anterior» (audio.lastError).
    IoState io;
    io.engine = EngineState::Running;
    io.deviceName = "Altavoces";
    io.lastError = kRateEs;
    const auto without = restoredDeviceNotice(io);
    io.lastErrorCause = kRateCause;
    CHECK(restoredDeviceNotice(io) == without);
    io.deviceName.clear();
    const auto withoutKeep = restoredDeviceNotice(io);
    io.lastErrorCause.clear();
    CHECK(restoredDeviceNotice(io) == withoutKeep);

    // Medida cancelada: compuesta y con la inicial en mayúscula, igual con y sin causa.
    LoopbackResult cancelled;
    cancelled.error = "medida cancelada";
    CHECK(loopbackText(cancelled, 48000.0) == "Medida cancelada");
    cancelled.errorCause = R"({"code":"loopback.cancelled"})";
    CHECK(loopbackText(cancelled, 48000.0) == "Medida cancelada");

    // Cabecera de Mapping y sección MIDI de Ajustes (control.lastError).
    RackState state;
    state.control.known = true;
    state.control.lastError = "No existe el canal 9";
    const auto headerWithout = describeMappingHeader(state, {}, true, false).error;
    const auto midiWithout = describeMidi(state, {}, true, std::nullopt).error;
    state.control.lastErrorCause = R"({"code":"control.noChannel","args":{"channel":"9"}})";
    CHECK(describeMappingHeader(state, {}, true, false).error == headerWithout);
    CHECK(describeMidi(state, {}, true, std::nullopt).error == midiWithout);
    CHECK(headerWithout == "No existe el canal 9");

    // La identidad: lo que decide por el texto del motor lo recibe crudo (nunca el compuesto).
    CHECK(deviceErrorIsDisconnected("No device is connected to the PC."));
    CHECK(deviceErrorIsDisconnected("la interfaz est\xC3\xA1 desconectada"));
    CHECK_FALSE(deviceErrorIsDisconnected(kRateEs));
}

namespace
{
/// Un enumerador cuya descripción falla con la causa del motor (como el real, que la copia de `DeviceProber`).
class FailingLister final : public IDeviceLister
{
public:
    FailingLister(std::string error, std::string cause) : error_(std::move(error)), cause_(std::move(cause))
    {
    }
    std::vector<std::string> listBackends() override
    {
        return {};
    }
    AudioBackendDevices listDeviceNames(std::string_view) override
    {
        return {};
    }
    AudioDeviceDescription describe(const AudioDeviceSetup& setup) override
    {
        AudioDeviceDescription d;
        d.backend = setup.backend;
        d.error = error_;
        d.errorCause = cause_;
        return d;
    }

private:
    std::string error_;
    std::string cause_;
};

DescribeState describeWith(const std::string& error, const std::string& cause)
{
    DeviceScanner scanner([error, cause]() -> std::unique_ptr<IDeviceLister>
                          { return std::make_unique<FailingLister>(error, cause); });
    AudioDeviceSetup setup;
    setup.backend = "ASIO";
    setup.outputDevice = "Volt";
    (void)scanner.describe(setup);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    DescribeState state;
    while (std::chrono::steady_clock::now() < end)
    {
        state = scanner.describeState();
        if (state.status == DescribeStatus::Failed || state.status == DescribeStatus::TimedOut)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return state;
}
} // namespace

TEST_CASE("ws334f describe: a failed description shows the composed cause and keeps the raw text", "[ws334f][describe]")
{
    LanguageGuard guard;
    const std::string raw = "no existe el driver ASIO 'Volt' en el registro";
    const auto cause = R"({"code":"asio.noDriver","args":{"name":"Volt"}})";
    const auto with = describeWith(raw, cause);
    const auto without = describeWith(raw, "");
    REQUIRE(with.status == DescribeStatus::Failed);
    REQUIRE(without.status == DescribeStatus::Failed);
    CHECK(with.message == without.message); // español idéntico
    CHECK(with.description.error == raw);   // la identidad (clasificación, avisos) sigue siendo el texto crudo
    // Un driver sin interfaz sigue clasificándose por su texto en inglés.
    const auto unplugged = describeWith("No device is connected to the PC.", "");
    CHECK(unplugged.status == DescribeStatus::Failed);
    CHECK_FALSE(unplugged.message.empty());
}

TEST_CASE("ws334 status text composes from code and cause", "[ws334f][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(composeStatusText("audio.lastError", kRateCause, kRateEs) == "the device doesn't support 22050 Hz");
    // Sin causa (un motor anterior) se enseña el texto del motor tal cual, en español, aunque la interfaz esté en
    // inglés.
    CHECK(composeStatusText("audio.lastError", {}, kRateEs) == kRateEs);
}
