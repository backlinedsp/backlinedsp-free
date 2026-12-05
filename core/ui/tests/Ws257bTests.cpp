// WS-257 (b): lógica pura del sujeto de los avisos (`nodeId` / `channelId`): la clave de las filas por instancia
// (CA-b2), lo que el estado dice del plugin o del canal de cada código rojo (CA-b3, tabla de §2.4.3 del refinamiento),
// el seguimiento «visto → quitado, sustituido o recuperado» y los textos de `solo.cleared` por causa (CA-b7). Sin JUCE,
// sin ventanas. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SlotView slot(unsigned id, SlotInstance instance = SlotInstance::Ready, const std::string& uid = "uid-a",
              const std::string& format = "VST3", bool missing = false)
{
    SlotView s;
    s.id = PluginId{id};
    s.label = "EQ voz";
    s.format = format;
    s.uid = uid;
    s.instance = instance;
    s.missing = missing;
    return s;
}

ChannelView channel(unsigned id, std::vector<SlotView> slots)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = "Voz";
    c.slots = std::move(slots);
    return c;
}

RackState stateOf(std::vector<ChannelView> channels)
{
    RackState s;
    s.channels = std::move(channels);
    return s;
}

const std::string kText = "EQ voz rechazó su estado guardado: arranca con sus valores por defecto.";
} // namespace

// ---- CA-b2: la clave
// --------------------------------------------------------------------------------------------------

TEST_CASE("ws257b keys: the subject makes the key, the text does not", "[ws257b][alerts]")
{
    // El mismo plugin que falla dos veces con textos distintos = una fila.
    CHECK(engineAlertKey("plugin.loadFailed", "No se pudo cargar EQ voz: uno. Suena en seco.", "pl3") ==
          engineAlertKey("plugin.loadFailed", "No se pudo cargar EQ voz: otro. Suena en seco.", "pl3"));
    CHECK(engineAlertKey("plugin.loadFailed", "x", "pl3") == "engine.notice.plugin.loadFailed|pl3");
    // Dos plugins con el mismo texto (el mismo nombre) = dos filas.
    CHECK(engineAlertKey("plugin.stateRejected", kText, "pl3") != engineAlertKey("plugin.stateRejected", kText, "pl4"));
    // Un canal.
    CHECK(engineAlertKey("audio.channelRejected", "t", "ch2") == "engine.notice.audio.channelRejected|ch2");
    CHECK(engineAlertKey("audio.channelRejected", "t", "ch2") != engineAlertKey("audio.channelRejected", "t", "ch3"));
}

TEST_CASE("ws257b keys: plugin.exception keeps one row per plugin and operation (N5)", "[ws257b][alerts]")
{
    const auto a = engineAlertKey("plugin.exception", "t1", "pl3", "setValue");
    const auto b = engineAlertKey("plugin.exception", "t2", "pl3", "getText");
    const auto other = engineAlertKey("plugin.exception", "t1", "pl4", "setValue");
    CHECK(a == "engine.notice.plugin.exception|pl3|setValue");
    CHECK(a != b);     // el mismo plugin, otra operación: dos filas
    CHECK(a != other); // otro plugin, la misma operación
    // La misma operación del mismo plugin con otro texto: la misma fila.
    CHECK(a == engineAlertKey("plugin.exception", "otro texto", "pl3", "setValue"));
    std::set<std::string> keys{a, b, other, engineAlertKey("plugin.exception", "x", "pl3", "setValue")};
    CHECK(keys.size() == 3);
}

TEST_CASE("ws257b keys: without a subject it is the key of today, and the fixed codes ignore it", "[ws257b][alerts]")
{
    CHECK(engineAlertKey("plugin.loadFailed", "No se pudo cargar pl3: x") ==
          "engine.notice.plugin.loadFailed|No se pudo cargar pl3: x");
    CHECK(engineAlertKey("plugin.exception", "t") == "engine.notice.plugin.exception|t");
    CHECK(engineAlertKey("plugin.loadFailed", "") == "engine.notice.plugin.loadFailed");
    // Los `Fixed` ignoran el sujeto y el motivo.
    CHECK(engineAlertKey("audio.deviceLost", "t", "pl3", "x") == "engine.notice.audio.deviceLost");
    CHECK(engineAlertKey("engine.internalError", "t", "pl3") == "engine.notice.engine.internalError");
    CHECK(engineAlertKey("plugin.latencyDiffers", "t", "pl3") == "engine.notice.plugin.latencyDiffers");
    CHECK(planEngineAlert("plugin.loadFailed", "error", "t", "pl3").key == "engine.notice.plugin.loadFailed|pl3");
}

TEST_CASE("ws257b keys: only the red instance codes are tracked", "[ws257b][alerts]")
{
    for (const char* code : {"plugin.loadFailed", "plugin.notInCatalog", "session.pluginMissing",
                             "plugin.stateRejected", "plugin.nonFinite", "audio.channelRejected"})
    {
        INFO(code);
        CHECK(isSubjectTrackedCode(code));
        CHECK(planEngineAlert(code, "error", "t", "pl3").trackedSubject == "pl3");
        CHECK(planEngineAlert(code, "error", "t").trackedSubject.empty()); // sin sujeto, sin seguimiento
    }
    for (const char* code :
         {"plugin.exception", "plugin.noState", "plugin.latencyDiffers", "channel.listenExpired",
          "plugin.listenExpired", "channel.chainOutGainRetired", "audio.deviceLost", "license.overLimit"})
    {
        INFO(code);
        CHECK_FALSE(isSubjectTrackedCode(code));
        CHECK(planEngineAlert(code, "warning", "t", "pl3").trackedSubject.empty());
    }
}

// ---- CA-b3: lo que el estado dice del sujeto (tabla de §2.4.3)
// -------------------------------------------------------

TEST_CASE("ws257b subject status: plugin.loadFailed sees LoadFailed, LayoutUnsupported and FormatUnavailable",
          "[ws257b][alerts]")
{
    for (const auto failed :
         {SlotInstance::LoadFailed, SlotInstance::LayoutUnsupported, SlotInstance::FormatUnavailable})
    {
        const auto st = subjectStatus("plugin.loadFailed", stateOf({channel(1, {slot(3, failed)})}), "pl3");
        CHECK(st.present);
        CHECK(st.failing);
        CHECK_FALSE(st.recovered);
        CHECK(st.identity == "VST3|uid-a");
    }
    const auto ready = subjectStatus("plugin.loadFailed", stateOf({channel(1, {slot(3)})}), "pl3");
    CHECK(ready.present);
    CHECK_FALSE(ready.failing);
    CHECK(ready.recovered);
    for (const auto other : {SlotInstance::Loading, SlotInstance::NotInCatalog, SlotInstance::None})
    {
        const auto st = subjectStatus("plugin.loadFailed", stateOf({channel(1, {slot(3, other)})}), "pl3");
        CHECK(st.present);
        CHECK_FALSE(st.failing);
        CHECK_FALSE(st.recovered); // `Loading` o `NotInCatalog` no son recuperación (H1 de WS-271)
    }
    const auto gone = subjectStatus("plugin.loadFailed", stateOf({channel(1, {slot(4)})}), "pl3");
    CHECK_FALSE(gone.present);
    CHECK_FALSE(gone.failing);
    CHECK_FALSE(gone.recovered);
}

TEST_CASE("ws257b subject status: notInCatalog and pluginMissing see NotInCatalog or missing", "[ws257b][alerts]")
{
    for (const char* code : {"plugin.notInCatalog", "session.pluginMissing"})
    {
        INFO(code);
        const auto notIn = subjectStatus(code, stateOf({channel(1, {slot(3, SlotInstance::NotInCatalog)})}), "pl3");
        CHECK(notIn.failing);
        CHECK_FALSE(notIn.recovered);
        const auto missing =
            subjectStatus(code, stateOf({channel(1, {slot(3, SlotInstance::Ready, "uid-a", "VST3", true)})}), "pl3");
        CHECK(missing.failing); // `missing` aunque su instancia esté `Ready`
        CHECK_FALSE(missing.recovered);
        const auto ready = subjectStatus(code, stateOf({channel(1, {slot(3)})}), "pl3");
        CHECK_FALSE(ready.failing);
        CHECK(ready.recovered);
        // `LoadFailed` no es lo que cuenta este código.
        const auto loadFailed = subjectStatus(code, stateOf({channel(1, {slot(3, SlotInstance::LoadFailed)})}), "pl3");
        CHECK_FALSE(loadFailed.failing);
        CHECK_FALSE(loadFailed.recovered);
    }
}

TEST_CASE("ws257b subject status: stateRejected, nonFinite and channelRejected only go with the subject",
          "[ws257b][alerts]")
{
    for (const char* code : {"plugin.stateRejected", "plugin.nonFinite"})
    {
        INFO(code);
        const auto st = subjectStatus(code, stateOf({channel(1, {slot(3)})}), "pl3");
        CHECK(st.present);
        CHECK(st.failing);
        CHECK_FALSE(st.recovered); // `Ready` no los apaga
        CHECK_FALSE(subjectStatus(code, stateOf({channel(1, {})}), "pl3").present);
    }
    const auto st = subjectStatus("audio.channelRejected", stateOf({channel(2, {})}), "ch2");
    CHECK(st.present);
    CHECK(st.failing);
    CHECK_FALSE(st.recovered);
    CHECK_FALSE(subjectStatus("audio.channelRejected", stateOf({channel(3, {})}), "ch2").present);
    // El plugin de otro canal no cuenta como el canal.
    CHECK_FALSE(subjectStatus("audio.channelRejected", stateOf({channel(1, {slot(2)})}), "ch2").present);
}

TEST_CASE("ws257b subject status: the plugin is found in any channel", "[ws257b][alerts]")
{
    const auto st =
        subjectStatus("plugin.stateRejected", stateOf({channel(1, {slot(1)}), channel(2, {slot(3)})}), "pl3");
    CHECK(st.present);
}

// ---- El seguimiento: visto -> quitado, sustituido o recuperado
// -------------------------------------------------------

TEST_CASE("ws257b watch: nothing goes off before the failure was seen", "[ws257b][alerts]")
{
    SubjectWatch w;
    // El aviso llega antes que el estado que lo cuenta: el plugin sigue `Ready` y nunca se ha visto fallido.
    const auto ready = stateOf({channel(1, {slot(3)})});
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.loadFailed", ready, "pl3"));
    CHECK_FALSE(w.seen);
    // Quitado sin haberlo visto fallido: tampoco (carrera conocida: se queda hasta otra sesión).
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.loadFailed", stateOf({channel(1, {})}), "pl3"));
    // Visto fallido y después recuperado: sí.
    CHECK_FALSE(
        advanceSubjectWatch(w, "plugin.loadFailed", stateOf({channel(1, {slot(3, SlotInstance::LoadFailed)})}), "pl3"));
    CHECK(w.seen);
    CHECK(advanceSubjectWatch(w, "plugin.loadFailed", ready, "pl3"));
    CHECK_FALSE(w.seen); // reiniciado: otra vez tiene que verlo fallido
}

TEST_CASE("ws257b watch: a plugin seen failed that goes to Loading or NotInCatalog stays current", "[ws257b][alerts]")
{
    SubjectWatch w;
    const auto failed = stateOf({channel(1, {slot(3, SlotInstance::LayoutUnsupported)})});
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.loadFailed", failed, "pl3"));
    REQUIRE(w.seen);
    for (const auto other : {SlotInstance::Loading, SlotInstance::NotInCatalog})
    {
        CHECK_FALSE(advanceSubjectWatch(w, "plugin.loadFailed", stateOf({channel(1, {slot(3, other)})}), "pl3"));
        CHECK(w.seen); // sigue vigente y sigue «visto»
    }
    // Y luego sí se recupera.
    CHECK(advanceSubjectWatch(w, "plugin.loadFailed", stateOf({channel(1, {slot(3)})}), "pl3"));
}

TEST_CASE("ws257b watch: a replaced plugin (same id, other uid or format) resolves", "[ws257b][alerts]")
{
    for (const char* code : {"plugin.stateRejected", "plugin.nonFinite"})
    {
        INFO(code);
        SubjectWatch w;
        CHECK_FALSE(advanceSubjectWatch(w, code, stateOf({channel(1, {slot(3)})}), "pl3"));
        REQUIRE(w.seen);
        CHECK_FALSE(advanceSubjectWatch(w, code, stateOf({channel(1, {slot(3)})}), "pl3")); // el mismo: sigue
        CHECK(advanceSubjectWatch(w, code, stateOf({channel(1, {slot(3, SlotInstance::Ready, "uid-b")})}), "pl3"));
    }
    SubjectWatch w;
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.stateRejected", stateOf({channel(1, {slot(3)})}), "pl3"));
    CHECK(advanceSubjectWatch(w, "plugin.stateRejected",
                              stateOf({channel(1, {slot(3, SlotInstance::Ready, "uid-a", "CLAP")})}), "pl3"));
}

TEST_CASE("ws257b watch: moving the plugin to another channel does not resolve", "[ws257b][alerts]")
{
    SubjectWatch w;
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.nonFinite", stateOf({channel(1, {slot(3)}), channel(2, {})}), "pl3"));
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.nonFinite", stateOf({channel(1, {}), channel(2, {slot(3)})}), "pl3"));
    CHECK(w.seen);
}

TEST_CASE("ws257b watch: a removed channel resolves channelRejected and Ready never does", "[ws257b][alerts]")
{
    SubjectWatch w;
    CHECK_FALSE(advanceSubjectWatch(w, "audio.channelRejected", stateOf({channel(2, {slot(3)})}), "ch2"));
    REQUIRE(w.seen);
    CHECK_FALSE(
        advanceSubjectWatch(w, "audio.channelRejected", stateOf({channel(2, {slot(3)}), channel(5, {})}), "ch2"));
    CHECK(advanceSubjectWatch(w, "audio.channelRejected", stateOf({channel(5, {})}), "ch2"));
}

TEST_CASE("ws257b watch: notInCatalog resolves when the plugin is Ready without missing", "[ws257b][alerts]")
{
    SubjectWatch w;
    CHECK_FALSE(advanceSubjectWatch(w, "plugin.notInCatalog",
                                    stateOf({channel(1, {slot(3, SlotInstance::NotInCatalog)})}), "pl3"));
    REQUIRE(w.seen);
    CHECK_FALSE(advanceSubjectWatch(
        w, "plugin.notInCatalog", stateOf({channel(1, {slot(3, SlotInstance::Ready, "uid-a", "VST3", true)})}), "pl3"));
    CHECK(advanceSubjectWatch(w, "plugin.notInCatalog", stateOf({channel(1, {slot(3)})}), "pl3"));
}

// ---- CA-b7: los textos de solo.cleared por causa
// ----------------------------------------------------------------------

TEST_CASE("ws257b solo cleared text: each cause says its own, the rest stay generic", "[ws257b][listen]")
{
    CHECK(listen::soloClearedText("listenOutputsChanged") ==
          "Se han quitado los solos: la salida de escucha cambi\xC3\xB3 o se quit\xC3\xB3.");
    CHECK(listen::soloClearedText("deviceChanged") ==
          "Se han quitado los solos: el dispositivo de audio cambi\xC3\xB3 o dej\xC3\xB3 de estar disponible.");
    const auto generic = listen::soloClearedText();
    CHECK(generic ==
          "Se han quitado los solos: ha cambiado por d\xC3\xB3nde suenan (la salida de escucha o el dispositivo).");
    for (const char* reason : {"", "listenChanged", "otra", "sessionChanged"})
    {
        INFO(reason);
        CHECK(listen::soloClearedText(reason) == generic);
    }
}
