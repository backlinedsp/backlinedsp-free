// WS-309 (i2): los textos de la vista Canales (lista, ficha y «Quitar canal») salen del catálogo. Lógica pura (sin
// JUCE): cada clave que usa el código existe en `es` y en `en`, el español sale carácter a carácter como antes en todas
// las variantes de cada plantilla, con `qps-ploc` los textos del grupo salen entre ⟦ ⟧ y con `en` no queda español. El
// inglés es provisional (lo revisa el architect): estos tests no lo fijan, salvo una muestra. Cada test fija el idioma
// él mismo y el guardián lo restaura a `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
// Los archivos del grupo de WS-309 (relativos a la raíz del repositorio): sin texto en español escrito.
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/ChannelsView.cpp",
    "core/ui/src/rack/ChannelsLogic.cpp",
    "core/ui/src/rack/RemoveLogic.cpp",
    "core/ui/include/backlinedsp/ui/ChannelsView.h",
    "core/ui/include/backlinedsp/ui/rack/ChannelsLogic.h",
    "core/ui/include/backlinedsp/ui/rack/RemoveLogic.h",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Literales de texto de C++ sin comentarios.
std::vector<std::string> literalsOf(const std::string& src)
{
    std::vector<std::string> out;
    std::size_t i = 0;
    const auto n = src.size();
    while (i < n)
    {
        const char c = src[i];
        if (c == '/' && i + 1 < n && src[i + 1] == '/')
        {
            while (i < n && src[i] != '\n')
                ++i;
        }
        else if (c == '/' && i + 1 < n && src[i + 1] == '*')
        {
            const auto end = src.find("*/", i + 2);
            i = end == std::string::npos ? n : end + 2;
        }
        else if (c == '\'' && !(i > 0 && std::isalnum(static_cast<unsigned char>(src[i - 1]))))
        {
            ++i;
            while (i < n && src[i] != '\'')
                i += src[i] == '\\' ? 2 : 1;
            ++i;
        }
        else if (c == '"')
        {
            std::string text;
            ++i;
            while (i < n && src[i] != '"')
            {
                if (src[i] == '\\' && i + 1 < n)
                {
                    text += src[i];
                    text += src[i + 1];
                    i += 2;
                }
                else
                    text += src[i++];
            }
            ++i;
            out.push_back(text);
        }
        else
            ++i;
    }
    return out;
}

/// Sin comentarios ni literales: sólo el código.
std::string codeOnly(const std::string& src)
{
    std::string out;
    std::size_t i = 0;
    const auto n = src.size();
    while (i < n)
    {
        const char c = src[i];
        if (c == '/' && i + 1 < n && src[i + 1] == '/')
        {
            while (i < n && src[i] != '\n')
                ++i;
        }
        else if (c == '/' && i + 1 < n && src[i + 1] == '*')
        {
            const auto end = src.find("*/", i + 2);
            i = end == std::string::npos ? n : end + 2;
        }
        else if (c == '"')
        {
            ++i;
            while (i < n && src[i] != '"')
                i += src[i] == '\\' ? 2 : 1;
            ++i;
            out += "\"\"";
        }
        else
            out += src[i++];
    }
    return out;
}

/// Un texto del idioma `qps-ploc`: empieza con la marca ⟦ y la cierra con ⟧.
void checkMarked(const std::string& text)
{
    INFO(text);
    CHECK(text.rfind("⟦", 0) == 0);
    CHECK(text.find("⟧") != std::string::npos);
}

/// Sin tildes ni signos propios del español (los nombres de los datos de estos tests son ASCII).
bool hasSpanishMarks(const std::string& text)
{
    for (const char* mark : {"á", "é", "í", "ó", "ú", "ñ", "¿", "«", "»", "Á", "É", "Í", "Ó", "Ú", "Ñ"})
        if (text.find(mark) != std::string::npos)
            return true;
    return false;
}

struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

ChannelView channel(std::uint32_t id, const std::string& name, std::vector<int> in, std::vector<int> out)
{
    ChannelView c;
    c.id = ChannelId{id};
    c.name = name;
    c.in = std::move(in);
    c.out = std::move(out);
    return c;
}

ChannelView bus(std::uint32_t id, const std::string& name, std::vector<int> out, bool group)
{
    auto c = channel(id, name, {}, std::move(out));
    c.bus = true;
    c.busRole = group ? BusRole::Group : BusRole::Fx;
    return c;
}

/// Una sesión con grupo: 1 Voz y 2 Bajo salen por el grupo 3 (con y sin salida física), 4 es un bus de efecto.
RackState groupState(const std::string& group, const std::string& voz, const std::string& bajo)
{
    RackState s;
    s.io.inputNames = {"Mic 1", "Mic 2"};
    s.io.outputNames = {"Main L", "Main R", "Aux 1", "Aux 2", "Aux 3", "Aux 4"};
    auto a = channel(1, voz, {1}, {1, 2});
    a.outBus = ChannelId{3};
    auto b = channel(2, bajo, {2}, {});
    b.outBus = ChannelId{3};
    s.channels = {a, b, bus(3, group, {3, 4}, true), bus(4, "Reverb", {5, 6}, false)};
    return s;
}

std::string rowsAccessible(const RackState& s, std::size_t index)
{
    return channelsRows(s).at(index).accessible;
}

/// Todas las salidas de texto del grupo que no necesitan el motor, en una sesión de nombres ASCII (para `en`).
std::vector<std::string> sampleTexts()
{
    std::vector<std::string> out;
    auto s = groupState("Drums", "Vox", "Bass");
    s.channels[1].mute = true;
    s.channels[1].solo = true;
    s.channels[1].active = false;
    for (const auto& r : channelsRows(s))
    {
        out.push_back(r.patchText);
        out.push_back(r.accessible);
    }
    out.push_back(channelsCountText(s));
    s.limits.channels = 4;
    out.push_back(channelsCountText(s));
    s.isFreeEdition = false;
    out.push_back(channelsCountText(s));
    out.push_back(channelsShowText(true));
    out.push_back(channelsTabLabel(ChannelsTab::Channels));
    out.push_back(channelsTabLabel(ChannelsTab::Device));
    out.push_back(channelNameProblem(""));
    out.push_back(channelNameProblem(std::string(60, 'x')));
    out.push_back(channelNameProblem("a\nb"));
    out.push_back(noPortsText(RackState{}, true, true));
    out.push_back(noPortsText(RackState{}, true, false));
    out.push_back(noPortsText(RackState{}, false, false));
    out.push_back(moveUnsupportedText());
    for (const bool input : {true, false})
        for (const auto& o : patchOptions(s, s.channels[0], input))
            out.push_back(o.menuText);
    for (const auto id : {1u, 2u, 3u, 4u, 9u})
    {
        const auto plan = planChannelRemoval(s, ChannelId{id});
        for (const auto& text :
             {plan.actionText, plan.blockReason, plan.confirmTitle, plan.confirmDetail, plan.doneText})
            if (!text.empty())
                out.push_back(text);
    }
    return out;
}
} // namespace

TEST_CASE("ws309 i2 claves: toda clave que usa el codigo del grupo existe en es y en en", "[ws309][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex quoted(R"re("(app\.channels\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        REQUIRE_FALSE(text.empty());
        for (auto it = std::sregex_iterator(text.begin(), text.end(), quoted); it != std::sregex_iterator(); ++it)
            keys.insert((*it)[1]);
    }
    CHECK(keys.size() >= 120);
    const auto en = readAll(root / "i18n/app/en.json");
    REQUIRE_FALSE(en.empty());
    for (const auto& key : keys)
    {
        INFO(key);
        // Una clave con plural existe como `_one` / `_other`.
        CHECK((i18n::has(key) || i18n::has(key + "_other")));
        CHECK(
            (en.find("\"" + key + "\"") != std::string::npos || en.find("\"" + key + "_other\"") != std::string::npos));
    }
}

TEST_CASE("ws309 i2 lint: no queda texto en espanol escrito en el codigo del grupo", "[ws309][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::set<std::string> words = {"Canal",     "Canales",     "Bus",     "Mute",   "Solo",  "Nombre",
                                         "Quitar",    "Mantener",    "Entrada", "Salida", "Subir", "Bajar",
                                         "Renombrar", "Dispositivo", "Patch",   "Orden",  "Color", "Fader",
                                         "Aplicar",   "Crear",       "Grupo"};
    for (const auto& file : kGroupFiles)
    {
        const auto src = readAll(root / file);
        REQUIRE_FALSE(src.empty());
        for (const auto& lit : literalsOf(src))
        {
            INFO(file << " -> \"" << lit << "\"");
            CHECK_FALSE(hasSpanishMarks(lit));
            CHECK(words.count(lit) == 0);
            CHECK(lit.rfind("Ent ", 0) != 0);
            CHECK(lit.rfind("Sal ", 0) != 0);
            CHECK(lit.find(" en uso") == std::string::npos);
            CHECK(lit.find(" no disponible") == std::string::npos);
        }
    }
}

TEST_CASE("ws309 i2 X5: ningun recorte ni busqueda sobre texto traducido en el codigo del grupo", "[ws309][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    for (const auto& file : kGroupFiles)
    {
        const auto code = codeOnly(readAll(root / file));
        REQUIRE_FALSE(code.empty());
        for (const char* banned : {".replace(", ".compare(", "upToFirstOccurrenceOf", ".startsWith(", ".endsWith(",
                                   "withoutFinalDot", "fromFirstOccurrenceOf", "upToLastOccurrenceOf"})
        {
            INFO(file << " usa " << banned);
            CHECK(code.find(banned) == std::string::npos);
        }
        // `substr` sólo recorta el nombre que escribe el usuario (normalizeChannelName), nunca un texto traducido.
        int substrs = 0;
        for (auto p = code.find("substr("); p != std::string::npos; p = code.find("substr(", p + 1))
            ++substrs;
        INFO(file);
        CHECK(substrs == (file == "core/ui/src/rack/ChannelsLogic.cpp" ? 1 : 0));
    }
}

TEST_CASE("ws309 i2 es: resumen del patch y filas de la lista, caracter a caracter", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    ChannelView c = channel(1, "Voz", {1}, {1, 2});
    CHECK(patchSummaryText(c) == "Ent 1 · Sal 1-2");
    CHECK(patchSummaryText(channel(1, "x", {}, {})) == "sin entrada · sin salida");
    CHECK(patchSummaryText(channel(1, "x", {1, 3}, {2})) == "Ent 1, 3 · Sal 2");
    CHECK(patchSummaryText(bus(5, "Rev", {5, 6}, false)) == "Bus · Sal 5-6");
    CHECK(patchSummaryText(bus(5, "Rev", {}, false)) == "Bus · sin salida");
    // WS-196: lo que el dispositivo no tiene.
    CHECK(patchSummaryText(channel(1, "x", {3}, {1}), 2, 2) == "Ent 3 (no disponible) · Sal 1");
    CHECK(patchSummaryText(channel(1, "x", {1}, {1, 3}), 2, 2) == "Ent 1 · Sal 1, 3 (3 no disponible)");
    CHECK(patchSummaryText(bus(5, "Rev", {3}, true), 2, 2) == "Bus · Sal 3 (no disponible)");

    // Filas con grupo (WS-166 a): «→ 3 Batería», «Sal 1-2 + 3 Batería», «Grupo · …», «Bus de efecto · …».
    const auto s = groupState("Batería", "Voz", "Bajo");
    const auto rows = channelsRows(s);
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].patchText == "Ent 1 · Sal 1-2 + 3 Batería");
    CHECK(rows[1].patchText == "Ent 2 · → 3 Batería");
    CHECK(rows[2].patchText == "Grupo · Sal 3-4");
    CHECK(rows[3].patchText == "Bus de efecto · Sal 5-6");
    CHECK(rows[0].accessible == "Canal 1, Voz, Ent 1 · Sal 1-2 + 3 Batería");
    CHECK(rows[2].accessible == "Bus 3, Batería, Grupo · Sal 3-4");
    // Un grupo que también tiene un grupo y una salida física: «Sal 3-4 + 4 Sala».
    auto t = s;
    t.channels[2].outBus = ChannelId{4};
    CHECK(channelsRows(t)[2].patchText == "Grupo · Sal 3-4 + 4 Reverb");
    t.channels[2].out.clear();
    CHECK(channelsRows(t)[2].patchText == "Grupo · → 4 Reverb");
}

TEST_CASE("ws309 i2 es: nombre accesible de una fila en las 16 combinaciones", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    // Cada combinación de mute, solo y fuera del límite es una frase propia del catálogo.
    struct Flags
    {
        bool mute, solo, active;
        const char* tail;
    };
    const Flags flags[] = {{false, false, true, ""},
                           {true, false, true, ", mute"},
                           {false, true, true, ", solo"},
                           {true, true, true, ", mute, solo"},
                           {false, false, false, ", fuera del límite de la edición"},
                           {true, false, false, ", mute, fuera del límite de la edición"},
                           {false, true, false, ", solo, fuera del límite de la edición"},
                           {true, true, false, ", mute, solo, fuera del límite de la edición"}};
    for (const bool isBus : {false, true})
        for (const auto& f : flags)
        {
            RackState s;
            auto c = isBus ? bus(1, "Rev", {1, 2}, false) : channel(1, "Voz", {1}, {1, 2});
            c.mute = f.mute;
            c.solo = f.solo;
            c.active = f.active;
            s.channels = {c};
            const std::string expected =
                std::string(isBus ? "Bus 1, Rev, Bus de efecto · Sal 1-2" : "Canal 1, Voz, Ent 1 · Sal 1-2") + f.tail;
            INFO(expected);
            CHECK(rowsAccessible(s, 0) == expected);
        }
}

TEST_CASE("ws309 i2 es: cabecera, avisos, nombre y pestanas", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    RackState s;
    s.channels = {channel(1, "Voz", {}, {}), channel(2, "Bajo", {}, {}), channel(3, "Caja", {}, {})};
    CHECK(channelsCountText(s) == "3 canales");
    s.channels.pop_back();
    s.channels.pop_back();
    CHECK(channelsCountText(s) == "1 canal");
    s.channels.push_back(channel(2, "Bajo", {}, {}));
    s.limits.channels = 4;
    s.isFreeEdition = true;
    CHECK(channelsCountText(s) == "2 de 4 canales (Free)");
    s.isFreeEdition = false;
    CHECK(channelsCountText(s) == "2 de 4 canales");

    CHECK(channelsTabLabel(ChannelsTab::Channels) == "Canales");
    CHECK(channelsTabLabel(ChannelsTab::Device) == "Dispositivo");
    CHECK(channelsShowText(false).empty());
    CHECK(channelsShowText(true) ==
          "SHOW activo: el patch, el dispositivo y la estructura (añadir, quitar y mover canales) están bloqueados. "
          "El nombre, el color, el fader, el mute y el solo siguen disponibles.");

    CHECK(channelNameProblem("   ") == "Escribe un nombre.");
    CHECK(channelNameProblem(std::string(41, 'x')) ==
          "El nombre admite como máximo " + std::to_string(kChannelNameMaxChars) + " caracteres.");
    CHECK(channelNameProblem("a\nb") == "El nombre no puede llevar saltos de línea ni caracteres de control.");
    CHECK(channelNameProblem("Voz").empty());

    CHECK(noPortsText(s, true, true) == "Un bus no tiene entradas físicas: recibe los envíos de otros canales.");
    CHECK(noPortsText(s, true, false) == "El dispositivo no ofrece entradas. Elige otro en la subpestaña Dispositivo.");
    CHECK(noPortsText(s, false, false) == "El dispositivo no ofrece salidas. Elige otro en la subpestaña Dispositivo.");

    PatchRejection r;
    r.channel = ChannelId{2};
    r.input = true;
    r.message = "crearía un ciclo";
    CHECK(patchRejectedText(s, r) == "No se pudo cambiar la entrada de «Bajo»: crearía un ciclo");
    r.input = false;
    r.message.clear();
    r.result = CommandResult::Locked;
    CHECK(patchRejectedText(s, r) ==
          "No se pudo cambiar la salida de «Bajo»: " + describeResult(CommandResult::Locked));
}

TEST_CASE("ws309 i2 es: menus de patch, selectores y canal nuevo", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    RackState s;
    s.io.inputNames = {"Mic 1", "Mic 2"};
    s.io.outputNames = {"Main L", "Main R", "Aux 1"};
    s.channels = {channel(1, "Voz", {}, {2, 5}), channel(2, "Bajo", {1, 2}, {1}), channel(3, "Guitarra", {1}, {})};
    s.listen.designated = true;
    s.listen.outputs = {3};

    const auto outs = patchOptions(s, s.channels[0], false);
    REQUIRE(outs.size() == 6);
    const char* outLabels[] = {"Sin salida", "Sal 2, 5", "Sal 1", "Sal 2", "Sal 3", "Sal 1-2"};
    const char* outMenus[] = {"Sin salida",     "Sal 2, 5 · 5 no disponible", "Sal 1 · Main L · en uso: Bajo",
                              "Sal 2 · Main R", "Sal 3 · Aux 1 · Escucha",    "Sal 1-2 · en uso: Bajo"};
    for (std::size_t i = 0; i < outs.size(); ++i)
    {
        INFO(i);
        CHECK(outs[i].label == outLabels[i]);
        CHECK(outs[i].menuText == outMenus[i]);
    }
    CHECK(outs[4].listen);

    const auto ins = patchOptions(s, s.channels[0], true);
    REQUIRE(ins.size() == 4);
    CHECK(ins[0].menuText == "Sin entrada");
    CHECK(ins[1].menuText == "Ent 1 · Mic 1 · en uso: Bajo, Guitarra");
    CHECK(ins[2].menuText == "Ent 2 · Mic 2 · en uso: Bajo");
    CHECK(ins[3].menuText == "Ent 1-2 · en uso: Bajo, Guitarra");

    CHECK(patchSelectText(s.channels[0], true) == "Sin entrada");
    CHECK(patchSelectText(s.channels[0], false) == "Sal 2, 5");
    CHECK(patchSelectText(s.channels[0], false, 3) == "Sal 2, 5 · 5 no disponible");
    CHECK(patchSelectText(s.channels[1], true) == "Ent 1-2");
    CHECK(patchSelectText(s.channels[2], false) == "Sin salida");

    // Canal nuevo sin entrada: tres motivos.
    CHECK(newChannelPatch(RackState{}).notice == "Canal creado sin entrada: no hay dispositivo de audio abierto");
    RackState noInputs;
    noInputs.io.outputNames = {"L"};
    CHECK(newChannelPatch(noInputs).notice == "Canal creado sin entrada: el dispositivo no tiene entradas");
    RackState noMore;
    noMore.io.inputNames = {"M1"};
    noMore.channels = {channel(1, "Voz", {1}, {})};
    CHECK(newChannelPatch(noMore).notice == "Canal creado sin entrada: el dispositivo no tiene más");
}

TEST_CASE("ws309 i2 es: orden, anadir, confirmacion y avisos de cada orden", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    RackState s;
    s.channels = {channel(1, "Voz", {}, {}), channel(2, "Bajo", {}, {})};
    CHECK(moveUnsupportedText() == "Mover canales llegará en una versión posterior");
    CHECK(planMove(s, ChannelId{1}, false).reason == "Mover canales llegará en una versión posterior");
    CHECK(planMove(s, ChannelId{9}, true).reason == "El canal ya no existe.");
    s.showMode = true;
    CHECK(planMove(s, ChannelId{1}, true).reason == "Bloqueado por el modo SHOW.");
    CHECK(planAdd(s, false).reason == "Bloqueado por el modo SHOW.");
    s.showMode = false;
    s.limits.channels = 2;
    s.isFreeEdition = true;
    CHECK(planAdd(s, false).reason ==
          "BacklineDSP Free admite 2 canales (buses incluidos) y ya están todos. Pro no tiene límite.");
    s.isFreeEdition = false;
    CHECK(planAdd(s, true).reason == "Se alcanzó el límite de 2 canales.");

    RemovePlan plan;
    CHECK(removeConfirmText(plan) == "¿Quitar este canal?");
    plan.bus = true;
    CHECK(removeConfirmText(plan) == "¿Quitar este bus?");
    plan.confirmTitle = "¿Quitar el bus X?";
    CHECK(removeConfirmText(plan) == plan.confirmTitle);

    const auto done = [](ChannelOp::Kind kind, bool flag = false, int port = 0)
    {
        ChannelOp op;
        op.kind = kind;
        op.flag = flag;
        op.port = port;
        op.db = 2.5f;
        return channelOpDoneText(op);
    };
    CHECK(done(ChannelOp::Kind::Rename) == "Canal renombrado");
    CHECK(done(ChannelOp::Kind::SetColour) == "Color cambiado");
    CHECK(done(ChannelOp::Kind::SetTrim) == "Fader: " + trimText(2.5f));
    CHECK(done(ChannelOp::Kind::SetMute, true) == "Canal en mute");
    CHECK(done(ChannelOp::Kind::SetMute, false) == "Mute quitado");
    CHECK(done(ChannelOp::Kind::SetSolo, true).empty());
    CHECK(done(ChannelOp::Kind::PatchIn, true, 3) == "Entrada 3 asignada");
    CHECK(done(ChannelOp::Kind::PatchIn, false, 3) == "Entrada 3 quitada");
    CHECK(done(ChannelOp::Kind::PatchOut, true, 4) == "Salida 4 asignada");
    CHECK(done(ChannelOp::Kind::PatchOut, false, 4) == "Salida 4 quitada");
    CHECK(done(ChannelOp::Kind::SetPatch, true) == "Entrada cambiada");
    CHECK(done(ChannelOp::Kind::SetPatch, false) == "Salida cambiada");
    CHECK(done(ChannelOp::Kind::Move) == "Canal movido");
    CHECK(done(ChannelOp::Kind::Add) == "Canal añadido");
    CHECK(done(ChannelOp::Kind::AddBus) == "Bus añadido");
    CHECK(done(ChannelOp::Kind::Remove) == "Canal quitado");
    ChannelOp withNotice;
    withNotice.kind = ChannelOp::Kind::Add;
    withNotice.notice = "un aviso";
    CHECK(channelOpDoneText(withNotice) == "un aviso");
}

TEST_CASE("ws309 i2 es: quitar un canal o un bus, cada frase de la confirmacion", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    RackState s;
    s.channels = {channel(1, "Voz", {1}, {1, 2}), channel(2, "Bajo", {2}, {1, 2}), bus(3, "Reverb", {1, 2}, false)};
    s.channels[2].sendSources = {ChannelId{1}, ChannelId{2}, ChannelId{1}};
    s.channels[2].keySources = {ChannelId{1}, ChannelId{2}};
    s.channels[2].slots.resize(2);

    // Un bus con envíos, cables key y plugins: tres frases en plural.
    auto plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.allowed());
    CHECK(plan.needsConfirm);
    CHECK(plan.actionText == "Quitar bus");
    CHECK(plan.doneText == "Bus quitado");
    CHECK(plan.confirmTitle == "¿Quitar el bus Reverb?");
    CHECK(plan.confirmDetail == "3 envíos de Voz, Bajo y Voz se quitarán. 2 cables key de Voz y Bajo se quitarán. "
                                "2 plugins se descargarán.");
    // En singular.
    s.channels[2].sendSources = {ChannelId{2}};
    s.channels[2].keySources = {ChannelId{1}};
    s.channels[2].slots.resize(1);
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.confirmDetail == "1 envío de Bajo se quitará. 1 cable key de Voz se quitará. 1 plugin se descargará.");
    // Un canal sin nada que avisar.
    plan = planChannelRemoval(s, ChannelId{1});
    CHECK(plan.actionText == "Quitar canal");
    CHECK(plan.doneText == "Canal quitado");
    CHECK(plan.confirmTitle == "¿Quitar el canal Voz?");
    CHECK(plan.confirmDetail.empty());
    CHECK_FALSE(plan.needsConfirm);

    const auto entries = removeConfirmEntries(plan);
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].text == "Mantener");
    CHECK(entries[1].text == "Quitar canal");
    CHECK(channelMenuEntries(plan).front().text == "Quitar canal");

    // Bloqueos.
    plan = planChannelRemoval(s, ChannelId{9});
    CHECK(plan.actionText == "Quitar canal");
    CHECK(plan.blockReason == "El canal ya no existe");
    s.showMode = true;
    CHECK(planChannelRemoval(s, ChannelId{1}).blockReason == "Quitar canal está bloqueado en modo SHOW");
    CHECK(planChannelRemoval(s, ChannelId{3}).blockReason == "Quitar bus está bloqueado en modo SHOW");
}

TEST_CASE("ws309 i2 es: quitar un grupo dice a donde pasan sus canales", "[ws309][i18n]")
{
    const LanguageGuard guard; // WS-308: el test fija el idioma él mismo y lo devuelve a es
    REQUIRE(i18n::setLanguage("es"));
    RackState s;
    s.io.outputNames = {"L", "R", "A", "B", "C", "D"};
    auto voz = channel(1, "Voz", {1}, {});
    auto bajo = channel(2, "Bajo", {2}, {});
    voz.outBus = ChannelId{3};
    bajo.outBus = ChannelId{3};
    s.channels = {voz, bajo, bus(3, "Batería", {5, 6}, true), bus(4, "Sala", {}, true)};

    // Los dos pasan a la salida física del grupo: un destino común, en plural.
    auto plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.outCount == 2);
    CHECK(plan.outHeirs == "Sal 5-6");
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz, 2 Bajo; pasarán a Sal 5-6.");
    // Uno solo: singular.
    s.channels[1].outBus = ChannelId{};
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz; pasará a Sal 5-6.");
    // Sin salida física en el grupo: se quedan sin salida.
    s.channels[2].out.clear();
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.outHeirs.empty());
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz; pasará a quedarse sin salida.");
    // El grupo sale por otro grupo y por una salida física: «4 Sala + Sal 5-6».
    s.channels[2].out = {5, 6};
    s.channels[2].outBus = ChannelId{4};
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.outHeirs == "4 Sala + Sal 5-6");
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz; pasará a 4 Sala + Sal 5-6.");
    // Destinos distintos: uno a uno.
    s.channels[1].outBus = ChannelId{3};
    s.channels[1].out = {1, 2};
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz (pasa a 4 Sala + Sal 5-6), 2 Bajo (pasa a 4 Sala + Sal 1-2).");
    // El grupo ya no sale por ningún sitio: Voz se queda sin salida y Bajo conserva la suya.
    s.channels[2].out.clear();
    s.channels[2].outBus = ChannelId{};
    plan = planChannelRemoval(s, ChannelId{3});
    CHECK(plan.confirmDetail == "Salen por él: 1 Voz (pasa a quedarse sin salida), 2 Bajo (pasa a Sal 1-2).");
}

TEST_CASE("ws309 i2 qps-ploc: los textos del grupo salen entre marcas", "[ws309][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    auto s = groupState("Drums", "Vox", "Bass");
    s.channels[1].mute = true;
    s.channels[1].active = false;
    for (const auto& r : channelsRows(s))
    {
        checkMarked(r.patchText);
        checkMarked(r.accessible);
    }
    checkMarked(channelsCountText(s));
    s.limits.channels = 4;
    checkMarked(channelsCountText(s));
    checkMarked(channelsShowText(true));
    checkMarked(channelsTabLabel(ChannelsTab::Channels));
    checkMarked(channelsTabLabel(ChannelsTab::Device));
    checkMarked(channelNameProblem(""));
    checkMarked(channelNameProblem(std::string(60, 'x')));
    checkMarked(channelNameProblem("a\nb"));
    checkMarked(noPortsText(RackState{}, true, true));
    checkMarked(noPortsText(RackState{}, true, false));
    checkMarked(noPortsText(RackState{}, false, false));
    checkMarked(moveUnsupportedText());
    checkMarked(planMove(s, ChannelId{9}, true).reason);
    for (const bool input : {true, false})
        for (const auto& o : patchOptions(s, s.channels[0], input))
        {
            checkMarked(o.label);
            checkMarked(o.menuText);
        }
    checkMarked(patchSelectText(s.channels[0], true));
    checkMarked(patchSelectText(s.channels[0], false, 1));
    checkMarked(newChannelPatch(RackState{}).notice);
    s.limits.channels = 4;
    s.isFreeEdition = true;
    s.channels.push_back(channel(7, "Extra", {}, {}));
    checkMarked(planAdd(s, false).reason);
    s.isFreeEdition = false;
    checkMarked(planAdd(s, false).reason);
    RemovePlan generic;
    checkMarked(removeConfirmText(generic));
    for (const auto id : {1u, 2u, 3u, 4u, 9u})
    {
        const auto plan = planChannelRemoval(s, ChannelId{id});
        checkMarked(plan.actionText);
        checkMarked(plan.confirmTitle.empty() ? plan.blockReason : plan.confirmTitle);
        if (!plan.confirmDetail.empty())
            checkMarked(plan.confirmDetail);
        if (!plan.doneText.empty())
            checkMarked(plan.doneText);
    }
    for (const auto& e : removeConfirmEntries(planChannelRemoval(s, ChannelId{1})))
        checkMarked(e.text);
    s.showMode = true;
    checkMarked(planChannelRemoval(s, ChannelId{1}).blockReason);
    checkMarked(planChannelRemoval(s, ChannelId{3}).blockReason);
    checkMarked(planMove(s, ChannelId{1}, true).reason);
    for (const auto kind :
         {ChannelOp::Kind::Rename, ChannelOp::Kind::SetColour, ChannelOp::Kind::SetTrim, ChannelOp::Kind::SetMute,
          ChannelOp::Kind::PatchIn, ChannelOp::Kind::PatchOut, ChannelOp::Kind::SetPatch, ChannelOp::Kind::Move,
          ChannelOp::Kind::Add, ChannelOp::Kind::AddBus, ChannelOp::Kind::Remove})
    {
        ChannelOp op;
        op.kind = kind;
        op.flag = true;
        op.port = 2;
        checkMarked(channelOpDoneText(op));
    }
}

TEST_CASE("ws309 i2 en: no queda espanol en los textos del grupo y una muestra", "[ws309][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(channelsTabLabel(ChannelsTab::Channels) == "Channels"); // muestra; el resto lo revisa el architect
    for (const auto& text : sampleTexts())
    {
        INFO(text);
        CHECK_FALSE(hasSpanishMarks(text));
        for (const char* word : {"Canal ", "canales", "Sin entrada", "sin salida", "Quitar", "Salen por", "se quitar"})
            CHECK(text.find(word) == std::string::npos);
    }
}
