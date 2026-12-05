// WS-257 (a): el `notice` lleva, opcionalmente, el plugin (`nodeId`) o el canal (`channelId`) del que habla. Codec
// tolerante (un valor que no es un id de su tipo se ignora sin perder el resto del aviso) y el informe de diagnóstico
// con el sujeto. Pruebas puras, sin motor. Nombres de TEST_CASE en ASCII.

#include "backlinedsp/protocol/Codec.h"
#include "engine/DiagnosticsReport.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <string>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
std::optional<Notice> parseNotice(const std::string& text)
{
    ErrorInfo error;
    const auto parsed = parseServerMessage(text, error);
    if (!parsed)
        return std::nullopt;
    if (const auto* notice = std::get_if<Notice>(&*parsed))
        return *notice;
    return std::nullopt;
}

std::string noticeJson(const std::string& extra)
{
    return R"({"type":"notice","data":{"level":"error","code":"plugin.loadFailed","message":"texto","loadId":4,)"
           R"("reason":"motivo")" +
           extra + "}}";
}
} // namespace

TEST_CASE("ws257a codec: notice subject round trip and tolerant decode", "[ws257a][codec]")
{
    // Escribe sólo lo válido y vuelve igual.
    Notice plugin{NoticeLevel::Error, "plugin.loadFailed", "No se pudo cargar EQ voz"};
    plugin.loadId = 4;
    plugin.reason = "motivo";
    plugin.nodeId = PluginId{3};
    const auto pluginText = serialize(ServerMessage{plugin});
    CHECK(json::parse(pluginText).at("data").at("nodeId") == "pl3");
    CHECK_FALSE(json::parse(pluginText).at("data").contains("channelId"));
    const auto backPlugin = parseNotice(pluginText);
    REQUIRE(backPlugin.has_value());
    CHECK(backPlugin->nodeId == PluginId{3});
    CHECK_FALSE(backPlugin->channelId.isValid());
    CHECK(backPlugin->loadId == 4);
    CHECK(backPlugin->reason == "motivo");
    CHECK(backPlugin->message == "No se pudo cargar EQ voz");

    Notice channel{NoticeLevel::Error, "audio.channelRejected", "Voz no suena"};
    channel.channelId = ChannelId{2};
    const auto channelText = serialize(ServerMessage{channel});
    CHECK(json::parse(channelText).at("data").at("channelId") == "ch2");
    CHECK_FALSE(json::parse(channelText).at("data").contains("nodeId"));
    const auto backChannel = parseNotice(channelText);
    REQUIRE(backChannel.has_value());
    CHECK(backChannel->channelId == ChannelId{2});
    CHECK_FALSE(backChannel->nodeId.isValid());

    // Sin sujeto, el JSON es el de siempre (byte a byte).
    const Notice plain{NoticeLevel::Warning, "session.pluginMissing", "Falta TDR Nova"};
    const auto plainText = serialize(ServerMessage{plain});
    // Cadena de referencia literal: sin sujeto, el JSON es el de siempre.
    CHECK(plainText == R"({"data":{"code":"session.pluginMissing","level":"warning","message":"Falta TDR Nova"},)"
                       R"("type":"notice"})");
    CHECK(plainText.find("nodeId") == std::string::npos);
    CHECK(plainText.find("channelId") == std::string::npos);
    CHECK(json::parse(plainText).at("data").size() == 3); // code, level, message
    Notice withBoth = plain;
    withBoth.loadId = 2;
    withBoth.reason = "x";
    const auto bothData = json::parse(serialize(ServerMessage{withBoth})).at("data");
    CHECK(bothData.size() == 5); // code, level, message, loadId, reason: ningún campo nuevo
    const auto legacy = parseNotice(serialize(ServerMessage{plain}));
    REQUIRE(legacy.has_value());
    CHECK_FALSE(legacy->nodeId.isValid());
    CHECK_FALSE(legacy->channelId.isValid());

    // Decodificación tolerante: lo que no es un id de su tipo se ignora y el resto del aviso queda intacto.
    for (const char* extra : {R"(,"nodeId":3)", R"(,"nodeId":"ch2")", R"(,"nodeId":"x")", R"(,"nodeId":null)",
                              R"(,"nodeId":"pl0")", R"(,"channelId":"x")", R"(,"channelId":"pl1")", R"(,"channelId":7)",
                              R"(,"channelId":["ch1"])", R"(,"nodeId":"","channelId":"")"})
    {
        INFO(extra);
        const auto notice = parseNotice(noticeJson(extra));
        REQUIRE(notice.has_value());
        CHECK_FALSE(notice->nodeId.isValid());
        CHECK_FALSE(notice->channelId.isValid());
        CHECK(notice->code == "plugin.loadFailed");
        CHECK(notice->message == "texto");
        CHECK(notice->loadId == 4);
        CHECK(notice->reason == "motivo");
    }
    // Un id válido junto a un campo desconocido y a uno inválido: se lee el válido.
    const auto mixed = parseNotice(noticeJson(R"(,"nodeId":"pl12","channelId":"x","futuro":{"a":1})"));
    REQUIRE(mixed.has_value());
    CHECK(mixed->nodeId == PluginId{12});
    CHECK_FALSE(mixed->channelId.isValid());
}

TEST_CASE("ws257a report: notices keep their subject", "[ws257a][report]")
{
    DiagnosticsHost host;
    host.product = "BacklineDSP";
    host.appVersion = "1.2.3";
    DiagnosticsNotice withPlugin{1000, "notice", "error", "plugin.loadFailed", "No se pudo cargar EQ voz", {}};
    withPlugin.nodeId = PluginId{3};
    DiagnosticsNotice withChannel{2000, "engine", "error", "audio.channelRejectedDetail", "ch2 no suena", {}};
    withChannel.channelId = ChannelId{2};
    host.notices.push_back(withPlugin);
    host.notices.push_back(withChannel);
    host.notices.push_back({3000, "notice", "warning", "plugin.latencyDiffers", "Sin sujeto"});

    const auto report = buildDiagnosticsReport(json::object(), host, true);
    const auto& notices = report.at("notices");
    REQUIRE(notices.size() == 3);
    CHECK(notices[0].at("nodeId") == "pl3");
    CHECK_FALSE(notices[0].contains("channelId"));
    CHECK(notices[1].at("channelId") == "ch2");
    CHECK_FALSE(notices[1].contains("nodeId"));
    CHECK_FALSE(notices[2].contains("nodeId")); // sin sujeto, igual que hoy
    CHECK_FALSE(notices[2].contains("channelId"));

    const auto text = renderDiagnosticsMarkdown(report);
    CHECK(text.find("No se pudo cargar EQ voz (pl3)") != std::string::npos);
    CHECK(text.find("ch2 no suena (ch2)") != std::string::npos);
    CHECK(text.find("Sin sujeto (") == std::string::npos);
}
