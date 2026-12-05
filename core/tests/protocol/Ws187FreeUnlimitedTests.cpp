// Tests de WS-187: la edición Free ya no limita canales ni instancias de plugin (decisión del proyecto, 2026-11-13) y
// sigue limitando a un cliente remoto. Sin motor ni red: SessionEditor aplica los comandos al modelo con
// kFreeEditionLimits. ASCII en los nombres (ctest/Windows).

#include "Ws025Support.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/SessionEditor.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp;
using backlinedsp::testing::routingSession;

namespace
{
PluginRef pluginRef(int n)
{
    PluginRef ref;
    ref.format = PluginFormatId::Vst3;
    const std::string digits = std::to_string(10000 + n).substr(1); // 4 dígitos
    ref.uid = "0F1E2D3C4B5A69788796A5B4C3D2" + digits;
    ref.name = "Plugin " + std::to_string(n);
    return ref;
}

/// Sesión con `channels` canales y `plugins` plugins repartidos por los canales, creada con los comandos del motor.
SessionModel buildFreeSession(int channels, int plugins)
{
    SessionModel session = routingSession();
    SessionEditor editor(session, kFreeEditionLimits);
    while (static_cast<int>(session.channels.size()) < channels)
        REQUIRE(editor.apply(ChannelAdd{"", {}, {}}).ok());
    int n = 0;
    while (static_cast<int>(session.plugins.size()) < plugins)
    {
        const auto target = session.channels[static_cast<std::size_t>(n) % session.channels.size()].id;
        REQUIRE(editor.apply(PluginLoad{target, std::nullopt, pluginRef(n)}).ok());
        ++n;
    }
    return session;
}
} // namespace

TEST_CASE("ws187 Free creates more than 4 channels and more than 5 plugins", "[ws187][edition]")
{
    SessionModel session = routingSession();
    SessionEditor editor(session, kFreeEditionLimits);
    for (int i = 0; i < 12; ++i)
        CHECK(editor.apply(ChannelAdd{"", {}, {}}).ok());
    CHECK(session.channels.size() >= 16);

    const auto basePlugins = static_cast<int>(session.plugins.size());
    for (int i = 0; i < 20; ++i)
        CHECK(editor.apply(PluginLoad{ChannelId{1}, std::nullopt, pluginRef(i)}).ok());
    CHECK(static_cast<int>(session.plugins.size()) == basePlugins + 20);

    const auto active = resolveActiveSet(session, kFreeEditionLimits);
    CHECK(active.inactiveChannels.empty());
    CHECK(active.activeChannels.size() == session.channels.size());
    CHECK(active.activePlugins.size() == session.plugins.size());

    const auto usage = computeUsage(active, kFreeEditionLimits, 1);
    CHECK(isUnlimited(usage.channels.max));
    CHECK(isUnlimited(usage.pluginInstances.max));
    CHECK(usage.remoteClients.max == 1);
}

TEST_CASE("ws187 session with 8 channels and 12 plugins saves and reopens under Free", "[ws187][edition]")
{
    const SessionModel original = buildFreeSession(8, 12);
    REQUIRE(original.channels.size() == 8);
    REQUIRE(original.plugins.size() == 12);

    const auto first = serializeSession(original);
    const auto parsed = parseSession(first);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->channels.size() == 8);
    CHECK(parsed.session->plugins.size() == 12);

    const auto active = resolveActiveSet(*parsed.session, kFreeEditionLimits);
    CHECK(active.inactiveChannels.empty());
    CHECK(active.activePlugins.size() == 12);
    CHECK(serializeSession(*parsed.session) == first);
}

TEST_CASE("ws187 Free still rejects a second remote client", "[ws187][edition]")
{
    CHECK_FALSE(checkCanAddRemoteClient(0, kFreeEditionLimits).has_value());
    const auto error = checkCanAddRemoteClient(1, kFreeEditionLimits);
    REQUIRE(error.has_value());
    CHECK(error->code == ErrorCode::LimitRemoteClients);
    CHECK_FALSE(checkCanAddChannel(buildFreeSession(8, 12), kFreeEditionLimits).has_value());
    CHECK_FALSE(checkCanAddPlugin(buildFreeSession(8, 12), kFreeEditionLimits).has_value());
}

TEST_CASE("ws187 reference limits still exercise the limit mechanism", "[ws187][edition]")
{
    const SessionModel session = buildFreeSession(8, 12);
    const auto active = resolveActiveSet(session, kReferenceLimits);
    CHECK(active.inactiveChannels.size() == 4);
    CHECK(checkCanAddChannel(session, kReferenceLimits).has_value());
    CHECK(checkCanAddPlugin(session, kReferenceLimits).has_value());
}
