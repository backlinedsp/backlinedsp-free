// WS-204: la key (sidechain) se elige en el plugin que la recibe: «Key desde: 3 Bombo». Lógica pura y motor simulado
// (MockEngine), sin JUCE: las opciones de la lista (`keySourceEntries`), elegir con `applyKeySource` (un envío del
// canal a la key, pre-fader y a 0 dB), la geometría y el impacto de la celda «KEY» y el rótulo que no parte el número
// del canal. Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChainNodeHelp.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace chain_test;

namespace
{
/// Doce canales de directo más un bus: «Comp bajo» (pl3) está en el canal 2.
///   1 Voz · 2 Bajo [pl3 Comp bajo, pl4 EQ bajo] · 3 Bombo · 4 Caja · 5..11 · 12 Coros L · 13 Bus FX (bus, pl5)
SessionModel bigSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const char* names[] = {"Voz",     "Bajo",    "Bombo",    "Caja",   "Tom 1",   "Tom 2",
                           "Aereo L", "Aereo R", "Guitarra", "Teclas", "Coros R", "Coros L"};
    std::uint32_t id = 1;
    for (const char* name : names)
    {
        s.channels.push_back(makeChannel(id, name, static_cast<int>(id), static_cast<int>(id)));
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    ChannelModel bus = makeChannel(13, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    bus.chain = {PluginId{5}};
    s.channels.push_back(bus);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo"), makePlugin(5, "Reverb")};
    s.plugins[0].sidechainChannels = 2; // WS-204: la celda y «Key desde…» sólo salen si se SABE que hay bus de key
    s.plugins[1].sidechainChannels = 0; // «EQ bajo»: sin bus de key
    s.plugins[2].sidechainChannels = 2;
    s.nextId.ch = 14;
    s.nextId.pl = 6;
    return s;
}

/// La sesión de `ChainTestSupport.h` con el bus de key declarado en todos sus plugins.
std::unique_ptr<MockEngine> keyEngine()
{
    auto session = makeSession();
    for (auto& p : session.plugins)
        p.sidechainChannels = 2;
    return std::make_unique<MockEngine>(session, EditionLimits::unlimited());
}

std::unique_ptr<MockEngine> bigEngine()
{
    return std::make_unique<MockEngine>(bigSession(), EditionLimits::unlimited());
}

int keySends(MockEngine& e, PluginId target)
{
    int n = 0;
    for (const auto& c : e.session().channels)
        for (const auto& s : c.sends)
            if (s.toSidechain == target)
                ++n;
    return n;
}

const SendModel* keySendOf(MockEngine& e, std::uint32_t channel, PluginId target)
{
    for (const auto& c : e.session().channels)
        if (c.id.value == channel)
            for (const auto& s : c.sends)
                if (s.toSidechain == target)
                    return &s;
    return nullptr;
}

const KeySourceEntry* entryFor(const std::vector<KeySourceEntry>& entries, std::uint32_t channel)
{
    for (const auto& e : entries)
        if (e.channel.value == channel)
            return &e;
    return nullptr;
}

/// Medida de pruebas: 7 px por carácter (los caracteres UTF-8 multibyte cuentan como uno).
int fakeWidth(const std::string& s)
{
    int n = 0;
    for (const unsigned char c : s)
        if ((c & 0xC0) != 0x80)
            ++n;
    return n * 7;
}
} // namespace

// ---- CA1: la lista
// ----------------------------------------------------------------------------------------------------

TEST_CASE("ws204 list: sin key la lista empieza por el guion y sigue con todos los canales menos el del plugin",
          "[ws204][logic][key]")
{
    auto e = bigEngine();
    const auto entries = keySourceEntries(e->state(), pl(3), false);
    REQUIRE(entries.size() == 13); // «—» y los 12 canales que no son el 2 (11 de directo + el bus)
    CHECK(entries.front().none);
    CHECK(entries.front().text == "\xE2\x80\x94");
    CHECK(entries.front().current);
    CHECK_FALSE(entries.front().dimmed);
    CHECK(keySourceEntryId(entries.front()) == kKeyNoneId);
    CHECK(entryFor(entries, 2) == nullptr); // el propio canal no se ofrece
    // En el orden del Rack y rotulados «N Nombre».
    std::vector<std::string> texts;
    for (const auto& en : entries)
        if (!en.none)
        {
            texts.push_back(en.text);
            CHECK_FALSE(en.current);
            CHECK_FALSE(en.dimmed);
            CHECK(en.reason.empty());
        }
    REQUIRE(texts.size() == 12);
    CHECK(texts[0] == "1 Voz");
    CHECK(texts[1] == "3 Bombo");
    CHECK(texts[2] == "4 Caja");
    CHECK(texts[10] == "12 Coros L");
    CHECK(texts[11] == "13 Bus FX");
}

TEST_CASE("ws204 list: el origen actual sale marcado y la lista lo dice en el texto", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    const auto entries = keySourceEntries(e->state(), pl(3), false);
    REQUIRE(entries.size() == 13);
    CHECK_FALSE(entries.front().current); // «—» ya no es lo actual
    const auto* bombo = entryFor(entries, 3);
    REQUIRE(bombo != nullptr);
    CHECK(bombo->current);
    CHECK(bombo->text == "3 Bombo");
    int current = 0;
    for (const auto& en : entries)
        current += en.current ? 1 : 0;
    CHECK(current == 1);
    const auto choices = keySourceChoices(entries);
    REQUIRE(choices.size() == entries.size());
    const auto it = std::find_if(choices.begin(), choices.end(), [](const ChoiceEntry& c) { return c.id == "key:3"; });
    REQUIRE(it != choices.end());
    CHECK(it->text.find("actual") != std::string::npos);
}

TEST_CASE("ws204 list: A hacia B y B hacia A cierra un bucle y la entrada sale atenuada con el motivo",
          "[ws204][logic][key]")
{
    auto e = keyEngine(); // 1 Voz [pl1, pl2] · 2 Bajo [pl3, pl4] · 3 Bus FX [pl5] · 4 Guitarra
    // La Voz manda a la key del Comp bajo: Voz -> Bajo.
    REQUIRE(e->addSend(ch(1), SendTarget::toSidechain(pl(3)), true) == CommandResult::Ok);
    // Para la key de un plugin de la Voz (pl2), el Bajo cerraría un bucle (Voz ya llega al Bajo).
    const auto entries = keySourceEntries(e->state(), pl(2), false);
    const auto* bajo = entryFor(entries, 2);
    REQUIRE(bajo != nullptr);
    CHECK(bajo->dimmed);
    CHECK_FALSE(bajo->reason.empty());
    CHECK(bajo->reason.find("bucle") != std::string::npos);
    const auto choices = keySourceChoices(entries);
    const auto it = std::find_if(choices.begin(), choices.end(), [](const ChoiceEntry& c) { return c.id == "key:2"; });
    REQUIRE(it != choices.end());
    CHECK(it->dimmed);
    CHECK_FALSE(it->enabled);
    // Los demás canales siguen disponibles.
    for (const std::uint32_t other : {3u, 4u})
    {
        const auto* en = entryFor(entries, other);
        REQUIRE(en != nullptr);
        CHECK_FALSE(en->dimmed);
    }
    // Y el que ya es origen no se atenúa aunque «cerrar» el circuito sea imposible (es lo actual).
    const auto keyed = keySourceEntries(e->state(), pl(3), false);
    const auto* voz = entryFor(keyed, 1);
    REQUIRE(voz != nullptr);
    CHECK(voz->current);
    CHECK_FALSE(voz->dimmed);
    // Aplicarlo lo rechaza sin dejar nada.
    CHECK(applyKeySource(*e, pl(2), ch(2)) == CommandResult::Invalid);
    CHECK(keySends(*e, pl(2)) == 0);
}

TEST_CASE("ws204 list: un bus tambien da la key y un bus que ya llega al dueno de la key cierra el bucle",
          "[ws204][logic][key]")
{
    auto e = keyEngine();
    // El bus «Bus FX» (ch3) manda su señal a la key del Comp bajo (ch2): Bus FX -> Bajo.
    REQUIRE(e->addSend(ch(3), SendTarget::toSidechain(pl(3)), true) == CommandResult::Ok);
    // El Reverb (pl5) vive en el propio bus: el Bajo cerraría el bucle (Bus FX ya llega al Bajo).
    const auto entries = keySourceEntries(e->state(), pl(5), false);
    REQUIRE(entryFor(entries, 3) == nullptr); // su propio canal
    const auto* bajo = entryFor(entries, 2);
    REQUIRE(bajo != nullptr);
    CHECK(bajo->dimmed);
    CHECK(bajo->reason.find("bucle") != std::string::npos);
    const auto* voz = entryFor(entries, 1);
    REQUIRE(voz != nullptr);
    CHECK_FALSE(voz->dimmed);
    // En el sentido contrario, el bus aparece como una opción más para el Comp bajo.
    const auto forBajo = keySourceEntries(e->state(), pl(3), false);
    const auto* bus = entryFor(forBajo, 3);
    REQUIRE(bus != nullptr);
    CHECK(bus->text == "3 Bus FX");
    CHECK(bus->current);
}

TEST_CASE("ws204 list: con SHOW todo sale atenuado con el motivo y aplicar responde bloqueado", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    const auto entries = keySourceEntries(e->state(), pl(3), true);
    REQUIRE(entries.size() == 13);
    for (const auto& en : entries)
    {
        CHECK(en.dimmed);
        CHECK(en.reason == keyShowReason());
    }
    CHECK(keyShowReason() == "Bloqueado por el modo SHOW: el routing no cambia durante el show");
    // El actual sigue marcado: con SHOW se lee, no se cambia.
    CHECK(entryFor(entries, 3)->current);
    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    REQUIRE(e->state().showMode);
    CHECK(applyKeySource(*e, pl(3), ch(4)) == CommandResult::Locked);
    CHECK(applyKeySource(*e, pl(3), ChannelId{}) == CommandResult::Locked);
    CHECK(keySends(*e, pl(3)) == 1); // nada cambió
    CHECK(keySendOf(*e, 3, pl(3)) != nullptr);
}

TEST_CASE("ws204 list: si la key llega por un cable de la Cadena la lista lo dice y no se toca desde aqui",
          "[ws204][logic][key]")
{
    auto e = bigEngine();
    // La entrada del Bombo (ch3) llega a la key del Comp bajo por un cable del routing del Bajo.
    REQUIRE(e->connect(ch(2), epOther(3), epPlugin(3), InputPort::Sidechain) == CommandResult::Ok);
    const auto entries = keySourceEntries(e->state(), pl(3), false);
    REQUIRE(entries.size() == 13);
    CHECK(entries.front().cable);
    CHECK(entries.front().text == "Por un cable de la Cadena");
    CHECK(entries.front().current);
    CHECK(entries.front().dimmed);
    for (const auto& en : entries)
        CHECK(en.dimmed);
    for (const auto& en : entries)
        if (!en.cable)
            CHECK(en.reason.find("cable") != std::string::npos);
    // Aplicar un origen con envío no duplica la key: el cable se quita en la Cadena. Aquí sigue siendo posible
    // técnicamente (el envío convive con el cable), pero la lista no lo ofrece.
    const auto choices = keySourceChoices(entries);
    for (const auto& c : choices)
        CHECK_FALSE(c.enabled);
}

TEST_CASE("ws204 list: solo hay lista si se sabe que el plugin tiene bus de key (con bus si, sin bus y desconocido no)",
          "[ws204][logic][key]")
{
    auto session = bigSession();                              // pl3 con bus (2), pl4 sin bus (0)
    session.plugins.push_back(makePlugin(6, "Plugin nuevo")); // sidechainChannels sin valor: desconocido
    session.channels[3].chain = {PluginId{6}};
    MockEngine e(session, EditionLimits::unlimited());
    REQUIRE_FALSE(session.plugins.back().sidechainChannels.has_value());
    CHECK_FALSE(keySourceEntries(e.state(), pl(3), false).empty()); // con bus
    CHECK(keySourceEntries(e.state(), pl(4), false).empty());       // sin bus
    CHECK(keySourceEntries(e.state(), pl(6), false).empty());       // desconocido
    CHECK(keySourceEntries(e.state(), pl(99), false).empty());      // no existe
    CHECK(applyKeySource(e, pl(3), ch(3)) == CommandResult::Ok);
    CHECK(applyKeySource(e, pl(4), ch(3)) == CommandResult::Invalid);
    CHECK(applyKeySource(e, pl(6), ch(3)) == CommandResult::Invalid);
    CHECK(applyKeySource(e, pl(99), ch(3)) == CommandResult::NotFound);
    int keys = 0;
    for (const auto& c : e.session().channels)
        for (const auto& s : c.sends)
            keys += s.toSidechain == pl(4) || s.toSidechain == pl(6) ? 1 : 0;
    CHECK(keys == 0);
}

// ---- CA2: elegir
// ------------------------------------------------------------------------------------------------------

TEST_CASE("ws204 apply: elegir 3 Bombo crea en el Bombo un envio pre-fader a 0 dB hacia la key", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(keySends(*e, pl(3)) == 0);
    CHECK(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    REQUIRE(keySends(*e, pl(3)) == 1);
    const auto* send = keySendOf(*e, 3, pl(3));
    REQUIRE(send != nullptr);
    CHECK(send->pre);
    CHECK(send->gainDb == 0.0f);
    CHECK_FALSE(send->mute);
    // El Comp bajo lo dice con el número del Rack.
    const auto st = e->chainState(ch(2));
    const auto* comp = st.findNode(plNode(3));
    REQUIRE(comp != nullptr);
    REQUIRE(comp->keyOrigins.size() == 1);
    CHECK(comp->keyOrigins.front() == "3 Bombo");
    CHECK(comp->badge == "KEY \xE2\x86\x90 3 Bombo");
}

TEST_CASE("ws204 apply: cambiar de origen deja un solo envio y el guion lo quita", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    CHECK(applyKeySource(*e, pl(3), ch(3)) == CommandResult::NoChange); // lo mismo: ninguna orden
    CHECK(keySends(*e, pl(3)) == 1);
    REQUIRE(applyKeySource(*e, pl(3), ch(4)) == CommandResult::Ok);
    CHECK(keySends(*e, pl(3)) == 1); // sólo uno
    CHECK(keySendOf(*e, 3, pl(3)) == nullptr);
    const auto* caja = keySendOf(*e, 4, pl(3));
    REQUIRE(caja != nullptr);
    CHECK(caja->pre);
    CHECK(caja->gainDb == 0.0f);
    REQUIRE(applyKeySource(*e, pl(3), ChannelId{}) == CommandResult::Ok);
    CHECK(keySends(*e, pl(3)) == 0);
    CHECK(applyKeySource(*e, pl(3), ChannelId{}) == CommandResult::NoChange); // ya sin key: nada que quitar
}

TEST_CASE("ws204 apply: la key conserva el nivel que el tecnico le haya puesto si se vuelve a elegir el mismo canal",
          "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    const auto* send = keySendOf(*e, 3, pl(3));
    REQUIRE(send != nullptr);
    REQUIRE(e->setSendLevel(ch(3), send->id, -6.0f, false) == CommandResult::Ok);
    CHECK(applyKeySource(*e, pl(3), ch(3)) == CommandResult::NoChange);
    const auto* after = keySendOf(*e, 3, pl(3));
    REQUIRE(after != nullptr);
    CHECK(after->gainDb == -6.0f);
}

TEST_CASE("ws204 apply: si el origen nuevo falla, la key anterior sigue como estaba", "[ws204][logic][key]")
{
    auto e = keyEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(1)) == CommandResult::Ok);
    // Bajo -> key de pl2 (Voz) cerraría un bucle: la orden no sale y el envío anterior de la Voz se queda.
    CHECK(applyKeySource(*e, pl(2), ch(2)) == CommandResult::Invalid);
    CHECK(keySends(*e, pl(3)) == 1);
    CHECK(keySendOf(*e, 1, pl(3)) != nullptr);
}

// ---- CA3: la celda «KEY»
// ----------------------------------------------------------------------------------------------

TEST_CASE("ws204 cell: la celda KEY mide al menos un objetivo tactil y no solapa los demas controles",
          "[ws204][logic][chain][key]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO(static_cast<int>(density));
        const int ctl = controlHeight(density);
        auto e = bigEngine();
        const auto st = e->chainState(ch(2));
        const auto g = computeChainGeometry(st, density, 1.0);
        const auto* box = g.find(plNode(3));
        REQUIRE(box != nullptr);
        const auto key = nodeKeyRect(*box, false);
        REQUIRE_FALSE(key.empty());
        CHECK(key.h >= ctl); // un objetivo táctil de alto
        CHECK(key.w >= ctl);
        CHECK(key == box->keyCell);
        // Dentro del nodo, en su mitad inferior, y sin pisar el puerto key, el bypass, «...» ni el ojo.
        CHECK(key.x >= box->rect.x);
        CHECK(key.right() <= box->rect.right());
        CHECK(key.y >= box->rect.y + box->rect.h / 2);
        CHECK(key.bottom() <= box->rect.bottom());
        const auto parts = nodeParts(*box, false);
        CHECK(parts.key == key);
        for (const auto& other :
             {box->inKeyZone, box->inMainZone, box->menuButton, nodeBypassRect(*box, false), nodeEyeRect(*box, false)})
        {
            const bool overlap =
                key.x < other.right() && other.x < key.right() && key.y < other.bottom() && other.y < key.bottom();
            CHECK_FALSE(overlap);
        }
        // El nombre y la meta quedan arriba, encima de la celda.
        CHECK(parts.title.bottom() <= key.y);
        CHECK(parts.meta.bottom() <= key.y);
        // El medidor del plugin sube al borde superior de la celda (ella lo taparía) y no pisa la meta; sin miniatura.
        REQUIRE_FALSE(parts.meter.empty());
        CHECK(parts.meter.bottom() <= key.y);
        CHECK(parts.meter.y >= parts.meta.bottom());
        CHECK(parts.identity.empty());
        CHECK(parts.status.empty());
        CHECK(parts.title.y >= box->rect.y);
    }
}

TEST_CASE("ws204 cell: la celda sale con bus de key conocido; sin bus, desconocido y en la vista general no",
          "[ws204][logic][chain][key]")
{
    auto session = bigSession();                              // pl3 con bus (2), pl4 sin bus (0)
    session.plugins.push_back(makePlugin(6, "Plugin nuevo")); // desconocido
    session.channels[3].chain = {PluginId{6}};
    MockEngine e(session, EditionLimits::unlimited());
    const auto st = e.chainState(ch(2));
    const auto g = computeChainGeometry(st, Density::Normal, 1.0);
    const auto* withKey = g.find(plNode(3));
    const auto* without = g.find(plNode(4));
    REQUIRE((withKey != nullptr && without != nullptr));
    CHECK(st.findNode(plNode(3))->keyKnown);
    CHECK_FALSE(withKey->keyCell.empty()); // con bus
    CHECK(without->keyCell.empty());       // sin bus
    CHECK(nodeKeyRect(*without, false).empty());
    CHECK(nodeParts(*without, false).key.empty());
    // Sin la celda el nodo conserva su miniatura y su línea de estado.
    CHECK_FALSE(nodeParts(*without, false).identity.empty());
    CHECK_FALSE(nodeParts(*without, false).status.empty());
    // Desconocido: sin celda, con miniatura y línea de estado, y el puerto key sigue donde estaba (como antes).
    const auto st4 = e.chainState(ch(4));
    const auto* unknown = st4.findNode(plNode(6));
    REQUIRE(unknown != nullptr);
    CHECK_FALSE(unknown->keyKnown);
    CHECK(unknown->sidechainable);
    const auto g4 = computeChainGeometry(st4, Density::Normal, 1.0);
    const auto* ubox = g4.find(plNode(6));
    REQUIRE(ubox != nullptr);
    CHECK(ubox->keyCell.empty());
    CHECK_FALSE(ubox->inKeyZone.empty());
    CHECK(nodeParts(*ubox, false).key.empty());
    CHECK_FALSE(nodeParts(*ubox, false).identity.empty());
    CHECK_FALSE(nodeParts(*ubox, false).status.empty());
    // En la vista general (zoom < 100 %) no hay celdas.
    const auto overview = computeChainGeometry(st, Density::Normal, kMinOverviewZoom);
    REQUIRE(overview.find(plNode(3)) != nullptr);
    CHECK(overview.find(plNode(3))->keyCell.empty());
    CHECK(nodeKeyRect(*g.find(plNode(3)), true).empty());
}

TEST_CASE("ws204 cell: tocar la celda, y no sus vecinos, da KeyCell; el puerto key sigue siendo InPortKey",
          "[ws204][logic][chain][key]")
{
    auto e = bigEngine();
    const auto st = e->chainState(ch(2));
    const auto g = computeChainGeometry(st, Density::Normal, 1.0);
    const auto* box = g.find(plNode(3));
    REQUIRE(box != nullptr);
    const auto centre = [](const IRect& r) { return IPoint{r.x + r.w / 2, r.y + r.h / 2}; };
    const auto hit = hitTest(st, g, centre(box->keyCell), 8);
    CHECK(hit.kind == HitKind::KeyCell);
    CHECK(hit.node == plNode(3));
    CHECK(hitTest(st, g, {box->inKeyPoint.x, box->inKeyPoint.y}, 8).kind == HitKind::InPortKey);
    CHECK(hitTest(st, g, centre(box->menuButton), 8).kind == HitKind::MenuButton);
    // Arriba, en el nombre, sigue siendo el cuerpo del nodo.
    const IPoint title{box->rect.x + box->rect.w / 2, box->rect.y + box->rect.h / 4};
    CHECK(hitTest(st, g, title, 8).kind == HitKind::Node);
    // «EQ bajo» no tiene bus de key: sin celda, así que la mitad de abajo de su módulo es el cuerpo del nodo.
    const auto* other = g.find(plNode(4));
    REQUIRE(other != nullptr);
    CHECK(other->keyCell.empty());
    const auto otherHit = hitTest(st, g, {other->rect.x + other->rect.w / 2, other->rect.bottom() - 4}, 8);
    CHECK(otherHit.kind == HitKind::Node);
    CHECK(otherHit.node == plNode(4));
}

// ---- El rótulo
// -------------------------------------------------------------------------------------------------------

TEST_CASE("ws204 label: sin key dice KEY y con key dice KEY y el origen", "[ws204][logic][key]")
{
    CHECK(keyCellText({}, 500, fakeWidth) == "KEY");
    CHECK(keyCellText({"3 Bombo"}, 500, fakeWidth) == "KEY \xE2\x86\x90 3 Bombo");
    CHECK(keyCellText({"3 Bombo", "4 Caja"}, 500, fakeWidth) == "KEY \xE2\x86\x90 3 Bombo, 4 Caja");
}

TEST_CASE("ws204 label: si no cabe se acorta el nombre del canal con puntos suspensivos pero nunca su numero",
          "[ws204][logic][key]")
{
    // «KEY ← 12 Coros L» son 17 caracteres = 119 px: en 100 px hay que acortar el nombre.
    const auto text = keyCellText({"12 Coros L"}, 100, fakeWidth);
    CHECK(fakeWidth(text) <= 100);
    CHECK(text.rfind("KEY \xE2\x86\x90 12 ", 0) == 0);
    CHECK(text.find("\xE2\x80\xA6") != std::string::npos);
    CHECK(text != "KEY \xE2\x86\x90 12 Coros L");
    // Varias fuentes: la primera y cuántas más.
    const auto many = keyCellText({"3 Bombo", "4 Caja", "5 Tom 1"}, 110, fakeWidth);
    CHECK(fakeWidth(many) <= 110);
    CHECK(many.rfind("KEY \xE2\x86\x90 3 ", 0) == 0);
    // Nombre largo y ancho mínimo: el número y el «KEY ←» se conservan aunque el nombre se reduzca a «…».
    const auto tiny = keyCellText({"12 Coros de la banda de metales"}, 20, fakeWidth);
    CHECK(tiny.rfind("KEY \xE2\x86\x90 12 ", 0) == 0);
    CHECK(tiny.find("\xE2\x80\xA6") != std::string::npos);
    // Un nombre con tilde se corta por caracteres, no por bytes (UTF-8 válido).
    const auto accent = keyCellText({"7 A\xC3\xA9reo izquierdo"}, 90, fakeWidth);
    REQUIRE(accent.find("\xE2\x80\xA6") != std::string::npos); // se acortó: el bucle de abajo comprueba algo
    for (std::size_t i = 0; i < accent.size(); ++i)
    {
        const auto c = static_cast<unsigned char>(accent[i]);
        if (c >= 0xC0) // inicio de secuencia: tiene que estar completa
        {
            const std::size_t len = c >= 0xF0 ? 4 : (c >= 0xE0 ? 3 : 2);
            REQUIRE(i + len <= accent.size());
            for (std::size_t k = 1; k < len; ++k)
                CHECK((static_cast<unsigned char>(accent[i + k]) & 0xC0) == 0x80);
        }
    }
}

// ---- CA5: ayuda
// -------------------------------------------------------------------------------------------------------

TEST_CASE("ws204 help: la ayuda de la Cadena habla de la celda KEY y no de un cable al puerto", "[ws204][logic][help]")
{
    const auto& plugin = helpFor(HelpTopic::Plugin);
    CHECK(plugin.longText.find("KEY") != std::string::npos);
    const auto& side = helpFor(HelpTopic::Sidechain);
    CHECK(side.longText.find("Key desde: 3 Bombo") != std::string::npos);
}

// ---- B1: nunca dos envios a la misma key
// -----------------------------------------------------------------------------

TEST_CASE("ws204 apply: si falla quitar el envio anterior no se crea el nuevo y se devuelve el error",
          "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    int adds = 0, removes = 0;
    KeySendOps ops;
    ops.add = [&](ChannelId channel, SendTarget to, bool pre, float gainDb, bool mute)
    {
        ++adds;
        return e->addSend(channel, to, pre, gainDb, mute);
    };
    ops.remove = [&](ChannelId, NodeId)
    {
        ++removes;
        return CommandResult::Invalid; // el motor rechaza quitar el anterior
    };
    CHECK(applyKeySourceWith(e->state(), ops, pl(3), ch(4)) == CommandResult::Invalid);
    CHECK(removes == 1);
    CHECK(adds == 0);
    CHECK(keySends(*e, pl(3)) == 1);
    CHECK(keySendOf(*e, 3, pl(3)) != nullptr); // sigue el anterior
}

TEST_CASE("ws204 apply: si falla crear el envio nuevo se devuelve el anterior con su nivel", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(3)) == CommandResult::Ok);
    const auto* send = keySendOf(*e, 3, pl(3));
    REQUIRE(send != nullptr);
    REQUIRE(e->setSendLevel(ch(3), send->id, -6.0f, false) == CommandResult::Ok);
    int adds = 0;
    KeySendOps ops;
    ops.add = [&](ChannelId channel, SendTarget to, bool pre, float gainDb, bool mute)
    {
        // El primer intento (el origen nuevo, «4 Caja») falla; el segundo (devolver el Bombo) pasa.
        if (++adds == 1)
            return CommandResult::LimitReached;
        return e->addSend(channel, to, pre, gainDb, mute);
    };
    ops.remove = [&](ChannelId channel, NodeId node) { return e->removeSend(channel, node); };
    CHECK(applyKeySourceWith(e->state(), ops, pl(3), ch(4)) == CommandResult::LimitReached);
    CHECK(adds == 2);
    CHECK(keySends(*e, pl(3)) == 1);
    const auto* back = keySendOf(*e, 3, pl(3));
    REQUIRE(back != nullptr);
    CHECK(back->gainDb == -6.0f);
    CHECK(back->pre);
}

// ---- M7: la lista abre con la opcion vigente a la vista -------------------------------------------------------------

TEST_CASE("ws204 list: las opciones de menu llevan la marca de vigente para desplazar la lista", "[ws204][logic][key]")
{
    auto e = bigEngine();
    REQUIRE(applyKeySource(*e, pl(3), ch(13)) == CommandResult::Ok); // «13 Bus FX»: más allá de la novena fila
    const auto choices = keySourceChoices(keySourceEntries(e->state(), pl(3), false));
    int current = 0;
    std::size_t at = 0;
    for (std::size_t i = 0; i < choices.size(); ++i)
        if (choices[i].current)
        {
            ++current;
            at = i;
        }
    REQUIRE(current == 1);
    CHECK(at == 12);
    CHECK(choices[at].id == "key:13");
}
