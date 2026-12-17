// WS-317: las líneas de un snapshot que ahora compone `snapshotLines` (interfaz) son, carácter a carácter, las que
// antes componía la proyección dentro de `RackState` (copia literal del algoritmo anterior como referencia), en español
// y en inglés, también con un canal o un plugin que ya no existen. Sin JUCE ni motor. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// REFERENCIA: el algoritmo de `makeSnapshotView` antes de WS-317 (RackLogic.cpp, líneas 108-125 de `develop`), tal
/// cual.
SnapshotLines referenceLines(const SessionModel& session, const Snapshot& sn)
{
    SnapshotLines v;
    for (const auto& c : sn.channels)
    {
        const auto* ch = findChannel(session, c.channel);
        if (ch == nullptr)
            continue;
        const auto position = static_cast<int>(ch - session.channels.data()) + 1;
        const auto gain = formatDbUnitText(static_cast<double>(c.gainDb));
        v.channels.push_back(
            c.mute ? i18n::tr("app.rack.cue.channelMute", {{"position", position}, {"name", ch->name}, {"gain", gain}})
                   : i18n::tr("app.rack.cue.channel", {{"position", position}, {"name", ch->name}, {"gain", gain}}));
    }
    for (const auto& p : sn.plugins)
    {
        const auto it = std::find_if(session.plugins.begin(), session.plugins.end(),
                                     [&p](const PluginModel& pm) { return pm.id == p.plugin; });
        if (it == session.plugins.end())
            continue;
        const auto& name = it->label.empty() ? it->ref.name : it->label;
        v.plugins.push_back(p.bypass ? i18n::tr("app.rack.cue.pluginBypass", {{"name", name}})
                                     : i18n::tr("app.rack.cue.pluginActive", {{"name", name}}));
    }
    return v;
}

void checkAllSnapshots(const SessionModel& session)
{
    const auto rack = buildRackState(session, kReferenceLimits, {}, false);
    REQUIRE(rack.snapshots.size() == session.snapshots.size());
    REQUIRE_FALSE(session.snapshots.empty());
    for (std::size_t i = 0; i < session.snapshots.size(); ++i)
    {
        const auto expected = referenceLines(session, session.snapshots[i]);
        const auto actual = snapshotLines(rack, rack.snapshots[i]);
        INFO("snapshot " << i);
        CHECK(actual.channels == expected.channels);
        CHECK(actual.plugins == expected.plugins);
        CHECK_FALSE(expected.channels.empty());
    }
}
} // namespace

TEST_CASE("ws317 snapshot lines are identical to the ones the projection composed before, in es and en",
          "[ws317][logic][snapshots]")
{
    const auto engine = loadEngine();
    for (const char* language : {"es", "en"})
    {
        INFO("idioma " << language);
        REQUIRE(i18n::setLanguage(language));
        checkAllSnapshots(engine->session());
    }
    REQUIRE(i18n::setLanguage("es"));
}

TEST_CASE("ws317 snapshot lines skip a channel or a plugin that no longer exists, like before",
          "[ws317][logic][snapshots]")
{
    const auto engine = loadEngine();
    auto session = engine->session();
    // Un canal y un plugin que el snapshot guarda pero la sesión ya no tiene, y nombres con tilde y eñe.
    session.channels.front().name = "Se\xC3\xB1or \xC3\x9C";
    // Quitar un canal quita sus plugins (así lo hace el motor): un plugin fuera de toda cadena no existe en una sesión
    // válida y, a diferencia de antes, `snapshotLines` no lo lista (sólo ve los slots del Rack).
    const auto removed = session.channels[2].chain;
    session.channels.erase(session.channels.begin() + 2);
    session.plugins.erase(std::remove_if(session.plugins.begin(), session.plugins.end(), [&](const PluginModel& p)
                                         { return std::find(removed.begin(), removed.end(), p.id) != removed.end(); }),
                          session.plugins.end());
    session.plugins.erase(session.plugins.begin());
    for (auto& channel : session.channels)
        channel.chain.erase(
            std::remove_if(channel.chain.begin(), channel.chain.end(), [&](PluginId id) { return id == PluginId{1}; }),
            channel.chain.end());
    for (const char* language : {"es", "en"})
    {
        INFO("idioma " << language);
        REQUIRE(i18n::setLanguage(language));
        checkAllSnapshots(session);
    }
    REQUIRE(i18n::setLanguage("es"));
}
