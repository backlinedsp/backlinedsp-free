// Tests de los limites de edicion (WS-016): ActiveSet, LimitChecks y ModuleRegistry.

#include "backlinedsp/edition/EngineExtension.h"
#include "backlinedsp/edition/LimitChecks.h"
#include "backlinedsp/edition/ModuleRegistry.h"
#include "backlinedsp/session/ActiveSet.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;

namespace
{
// Sesion con `channels` canales, cada uno con `pluginsPerChannel` plugins. Ids correlativos.
SessionModel makeSession(int channels, int pluginsPerChannel)
{
    SessionModel model;
    model.id = "3253b3eb-8300-4ab1-8bbc-6f3c512f5e49";
    model.name = "limits";
    std::uint32_t nextPlugin = 1;
    for (int c = 1; c <= channels; ++c)
    {
        ChannelModel channel;
        channel.id = ChannelId{static_cast<std::uint32_t>(c)};
        channel.name = "Canal " + std::to_string(c);
        channel.color = "#E0A030";
        channel.in = {c};
        channel.out = {c};
        for (int p = 0; p < pluginsPerChannel; ++p)
        {
            PluginModel plugin;
            plugin.id = PluginId{nextPlugin++};
            plugin.label = "Plugin " + std::to_string(plugin.id.value);
            plugin.ref.uid = "uid-" + std::to_string(plugin.id.value);
            channel.chain.push_back(plugin.id);
            model.plugins.push_back(plugin);
        }
        model.channels.push_back(channel);
    }
    model.nextId.ch = static_cast<std::uint32_t>(channels) + 1;
    model.nextId.pl = nextPlugin;
    return model;
}

class FakeModule : public EngineModule
{
public:
    FakeModule(std::string id, bool startOk, std::string* log) : id_(std::move(id)), startOk_(startOk), log_(log)
    {
    }
    std::string_view id() const noexcept override
    {
        return id_;
    }
    bool start(EngineModuleHost&) override
    {
        *log_ += "start:" + id_ + ";";
        return startOk_;
    }
    void stop() override
    {
        *log_ += "stop:" + id_ + ";";
    }

private:
    std::string id_;
    bool startOk_;
    std::string* log_;
};

// WS-260 (e2): anfitrion falso; estos tests no lo usan (el registro sólo se lo pasa a start()).
class FakeHost final : public EngineModuleHost
{
public:
    std::string_view moduleId() const noexcept override
    {
        return "fake.host";
    }
    const SessionModel& session() const override
    {
        return session_;
    }
    bool publishState(JsonText) override
    {
        return false;
    }
    bool notice(ModuleNotice) override
    {
        return false;
    }
    bool showMode() const override
    {
        return false;
    }
    std::filesystem::path userDataDirectory() const override
    {
        return {};
    }
    std::uint64_t engineClockMs() const override
    {
        return 0;
    }
    void postToMain(std::function<void()>) override
    {
    }

private:
    SessionModel session_;
};

EngineModuleHost& fakeHostFor(std::string_view)
{
    static FakeHost host;
    return host;
}

struct Extension
{
    virtual ~Extension() = default;
};
class ExtendedModule : public FakeModule, public Extension
{
public:
    using FakeModule::FakeModule;
};
} // namespace

TEST_CASE("Edition: Free has no channel or plugin cap and keeps 1 remote client", "[edition]")
{
    CHECK(isUnlimited(kFreeEditionLimits.channels));
    CHECK(isUnlimited(kFreeEditionLimits.pluginInstances));
    CHECK(kFreeEditionLimits.remoteClients == 1);
    CHECK(isUnlimited(EditionLimits::unlimited().channels));
}

TEST_CASE("Edition: reference limits are 4 channels, 5 plugins, 1 remote client", "[edition]")
{
    CHECK(kReferenceLimits.channels == 4);
    CHECK(kReferenceLimits.pluginInstances == 5);
    CHECK(kReferenceLimits.remoteClients == 1);
}

TEST_CASE("Edition: channel 5 is out of edition under reference limits", "[edition]")
{
    const auto session = makeSession(5, 0);
    const auto active = resolveActiveSet(session, kReferenceLimits);
    REQUIRE(active.activeChannels.size() == 4);
    REQUIRE(active.inactiveChannels.size() == 1);
    CHECK(active.inactiveChannels[0] == ChannelId{5});

    const auto rack = toRackLayout(session, active);
    REQUIRE(rack.channels.size() == 5);
    CHECK(rack.channels[3].active);
    CHECK_FALSE(rack.channels[4].active);
}

TEST_CASE("Edition: plugins past the limit are inactive and cut from the rack chain", "[edition]")
{
    const auto session = makeSession(3, 2); // 6 plugins, limite 5
    const auto active = resolveActiveSet(session, kReferenceLimits);
    REQUIRE(active.activePlugins.size() == 5);
    REQUIRE(active.inactivePlugins.size() == 1);
    CHECK(active.inactivePlugins[0] == PluginId{6});

    const auto rack = toRackLayout(session, active);
    CHECK(rack.channels[2].chain.size() == 1);
    CHECK(rack.channels[2].chain[0] == PluginId{5});
}

TEST_CASE("Edition: plugins of inactive channels do not use quota", "[edition]")
{
    const auto session = makeSession(6, 1);
    const auto active = resolveActiveSet(session, kReferenceLimits);
    CHECK(active.activePlugins.size() == 4);
    CHECK(active.inactivePlugins.size() == 2);
    const auto rack = toRackLayout(session, active);
    CHECK(rack.channels[4].chain.empty());
    CHECK(rack.channels[5].chain.empty());
}

TEST_CASE("Edition: a missing plugin does not consume quota", "[edition]")
{
    auto session = makeSession(1, 6);
    session.plugins[0].missing = true;
    const auto active = resolveActiveSet(session, kReferenceLimits);
    CHECK(active.activePlugins.size() == 5);
    REQUIRE(active.inactivePlugins.size() == 1);
    CHECK(active.inactivePlugins[0] == PluginId{1});
}

TEST_CASE("Edition: adding channel 5 under reference limits returns a typed error", "[edition]")
{
    CHECK_FALSE(checkCanAddChannel(makeSession(3, 0), kReferenceLimits).has_value());
    const auto error = checkCanAddChannel(makeSession(4, 0), kReferenceLimits);
    REQUIRE(error.has_value());
    CHECK(error->code == ErrorCode::LimitChannels);
    CHECK(error->used == 4);
    CHECK(error->max == 4);
    CHECK_FALSE(error->message.empty());
}

TEST_CASE("Edition: adding plugin 6 under reference limits returns a typed error", "[edition]")
{
    CHECK_FALSE(checkCanAddPlugin(makeSession(1, 4), kReferenceLimits).has_value());
    const auto error = checkCanAddPlugin(makeSession(1, 5), kReferenceLimits);
    REQUIRE(error.has_value());
    CHECK(error->code == ErrorCode::LimitPluginInstances);
    CHECK(error->used == 5);
    CHECK(error->max == 5);
    CHECK(toString(error->code) == "limit.pluginInstances");
}

TEST_CASE("Edition: second remote client is rejected under reference limits", "[edition]")
{
    CHECK_FALSE(checkCanAddRemoteClient(0, kReferenceLimits).has_value());
    const auto error = checkCanAddRemoteClient(1, kReferenceLimits);
    REQUIRE(error.has_value());
    CHECK(error->code == ErrorCode::LimitRemoteClients);
}

TEST_CASE("Edition: unlimited limits never reject and nothing is inactive", "[edition]")
{
    const auto session = makeSession(8, 3);
    const auto limits = EditionLimits::unlimited();
    const auto active = resolveActiveSet(session, limits);
    CHECK(active.activeChannels.size() == 8);
    CHECK(active.inactiveChannels.empty());
    CHECK(active.activePlugins.size() == 24);
    CHECK(active.inactivePlugins.empty());
    CHECK_FALSE(checkCanAddChannel(session, limits).has_value());
    CHECK_FALSE(checkCanAddPlugin(session, limits).has_value());
    CHECK_FALSE(checkCanAddRemoteClient(100, limits).has_value());
}

TEST_CASE("Edition: usage reports used and max for the state document", "[edition]")
{
    const auto session = makeSession(6, 1);
    const auto active = resolveActiveSet(session, kReferenceLimits);
    const auto usage = computeUsage(active, kReferenceLimits, 1);
    CHECK(usage.channels.used == 4);
    CHECK(usage.channels.max == 4);
    CHECK(usage.pluginInstances.used == 4);
    CHECK(usage.pluginInstances.max == 5);
    CHECK(usage.remoteClients.used == 1);
    CHECK(usage.remoteClients.max == 1);
}

TEST_CASE("Edition: 8-channel session round-trips under reference limits without loss", "[edition]")
{
    const auto original = makeSession(8, 2);
    const auto limits = kReferenceLimits;
    const auto active = resolveActiveSet(original, limits);
    REQUIRE(active.inactiveChannels.size() == 4);

    // Cargar y volver a guardar: el modelo no se recorta, solo se marca.
    const auto first = serializeSession(original);
    const auto parsed = parseSession(first);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->channels.size() == 8);
    CHECK(parsed.session->plugins.size() == 16);
    const auto activeAfter = resolveActiveSet(*parsed.session, limits);
    CHECK(activeAfter.inactiveChannels == active.inactiveChannels);
    CHECK(serializeSession(*parsed.session) == first);
}

TEST_CASE("Edition: module registry adds, finds, rejects duplicates and starts in order", "[edition]")
{
    std::string log;
    ModuleRegistry registry;
    CHECK(registry.add(std::make_unique<FakeModule>("pro.uno", true, &log)));
    CHECK(registry.add(std::make_unique<FakeModule>("pro.dos", false, &log)));
    CHECK_FALSE(registry.add(std::make_unique<FakeModule>("pro.uno", true, &log)));
    CHECK(registry.find("pro.uno") != nullptr);
    CHECK(registry.find("pro.nope") == nullptr);

    const auto failed = registry.startAll(fakeHostFor);
    REQUIRE(failed.size() == 1);
    CHECK(failed[0] == "pro.dos");
    CHECK(registry.ids() == std::vector<std::string>{"pro.uno"});
    CHECK_FALSE(registry.add(std::make_unique<FakeModule>("pro.late", true, &log)));

    registry.stopAll();
    CHECK(log == "start:pro.uno;start:pro.dos;stop:pro.uno;");
}

// --- WS-260 (e2) ---
TEST_CASE("Edition: module registry extensions omit the modules that failed to start", "[edition][ws260e2]")
{
    std::string log;
    ModuleRegistry registry;
    registry.add(std::make_unique<ExtendedModule>("pro.good", true, &log));
    registry.add(std::make_unique<ExtendedModule>("pro.bad", false, &log));
    registry.add(std::make_unique<ExtendedModule>("pro.good2", true, &log));
    CHECK(registry.extensions<Extension>().size() == 3); // antes de arrancar no hay fallos conocidos
    const auto failed = registry.startAll(fakeHostFor);
    CHECK(failed == std::vector<std::string>{"pro.bad"});
    CHECK(registry.extensions<Extension>().size() == 2);
    CHECK(registry.failureReason("pro.bad") == "start() devolvi\xC3\xB3 false");
    CHECK(registry.failureReason("pro.good").empty());
    CHECK(registry.ids() == std::vector<std::string>{"pro.good", "pro.good2"});
}

TEST_CASE("Edition: module ids need two or more lowercase segments and no id is a prefix of another",
          "[edition][ws260e2]")
{
    CHECK(isValidModuleId("test.license"));
    CHECK(isValidModuleId("test.probe2"));
    CHECK(isValidModuleId("a.b.c"));
    CHECK_FALSE(isValidModuleId(""));
    CHECK_FALSE(isValidModuleId("pro"));
    CHECK_FALSE(isValidModuleId("Pro.x"));
    CHECK_FALSE(isValidModuleId("pro.X"));
    CHECK_FALSE(isValidModuleId("pro..x"));
    CHECK_FALSE(isValidModuleId(".pro.x"));
    CHECK_FALSE(isValidModuleId("pro.x."));
    CHECK_FALSE(isValidModuleId("pro.2x"));
    CHECK_FALSE(isValidModuleId("pro.x-y"));
    CHECK(isValidModuleId("a." + std::string(62, 'b'))); // 64 caracteres
    CHECK_FALSE(isValidModuleId("a." + std::string(63, 'b')));

    std::string log;
    ModuleRegistry registry;
    CHECK(registry.add(std::make_unique<FakeModule>("test.probe", true, &log)));
    CHECK_FALSE(registry.add(std::make_unique<FakeModule>("test.probe.sub", true, &log)));
    CHECK(registry.add(std::make_unique<FakeModule>("test.probex", true, &log)));
    CHECK_FALSE(registry.add(std::make_unique<FakeModule>("Pro.x", true, &log)));
    CHECK_FALSE(registry.add(nullptr));
    registry.add(std::make_unique<FakeModule>("test.a.b", true, &log));
    CHECK_FALSE(registry.add(std::make_unique<FakeModule>("test.a", true, &log))); // prefijo de uno existente
}

TEST_CASE("Edition: module registry survives a start or stop that throws and stops once", "[edition][ws260e2]")
{
    struct Throwing final : EngineModule
    {
        Throwing(std::string id, bool throwOnStart) : id_(std::move(id)), throwOnStart_(throwOnStart)
        {
        }
        std::string_view id() const noexcept override
        {
            return id_;
        }
        bool start(EngineModuleHost&) override
        {
            if (throwOnStart_)
                throw std::runtime_error("no arranca");
            return true;
        }
        void stop() override
        {
            ++stops;
            throw std::runtime_error("no para");
        }
        std::string id_;
        bool throwOnStart_;
        int stops = 0;
    };

    ModuleRegistry registry;
    auto thrower = std::make_unique<Throwing>("pro.thrower", true);
    auto stopper = std::make_unique<Throwing>("pro.stopper", false);
    auto* stopperPtr = stopper.get();
    registry.add(std::move(thrower));
    registry.add(std::move(stopper));
    const auto failed = registry.startAll(fakeHostFor);
    CHECK(failed == std::vector<std::string>{"pro.thrower"});
    CHECK(registry.failureReason("pro.thrower") == "no arranca");
    CHECK(registry.stopAll() == std::vector<std::string>{"pro.stopper"}); // el stop() que lanza se devuelve
    CHECK(registry.stopAll().empty());                                    // y no se vuelve a llamar
    CHECK(stopperPtr->stops == 1);
}
// --- fin WS-260 (e2) ---

TEST_CASE("Edition: module registry exposes extension interfaces", "[edition]")
{
    std::string log;
    ModuleRegistry registry;
    registry.add(std::make_unique<FakeModule>("pro.plain", true, &log));
    registry.add(std::make_unique<ExtendedModule>("pro.extended", true, &log));
    CHECK(registry.extensions<Extension>().size() == 1);
}
