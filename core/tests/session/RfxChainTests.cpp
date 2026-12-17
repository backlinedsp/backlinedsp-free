// Tests de WS-038: export e import de cadenas `.RfxChain` de Reaper. Los fixtures estan escritos a mano siguiendo el
// formato (no hay Reaper en la maquina: ver WS-038). Nombres de test en ASCII (ctest/Windows).

#include "TestTmp.h" // WS-250
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/protocol/Codec.h"
#include "backlinedsp/session/RfxChain.h"
#include "engine/RfxCommands.h"
#include "engine/ShowMode.h"
#include "protocol/EngineTexts.h" // WS-334 (fase 4ab, L3)

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <variant>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string fixture(const char* name)
{
    return readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / ".." / "session" / "fixtures" / "rfx" / name);
}

constexpr const char* kEqUid = "11111111222222223333333344444444";
constexpr const char* kCompUid = "AAAAAAAABBBBBBBBCCCCCCCCDDDDDDDD";

/// Catalogo en memoria. `find` por formato + uid; `substitutesFor` por nombre + fabricante.
class FakeCatalog final : public PluginCatalog
{
public:
    void add(PluginFormatId format, std::string uid, std::string name, std::string vendor, std::string path = {})
    {
        PluginDescription d;
        d.ref.format = format;
        d.ref.uid = std::move(uid);
        d.ref.name = std::move(name);
        d.ref.vendor = std::move(vendor);
        d.ref.path = std::move(path);
        items.push_back(std::move(d));
    }

    bool load() override
    {
        return true;
    }
    std::vector<PluginDescription> all() const override
    {
        return items;
    }
    std::optional<PluginDescription> find(PluginFormatId format, std::string_view uid) const override
    {
        for (const auto& d : items)
            if (d.ref.format == format && d.ref.uid == uid)
                return d;
        return std::nullopt;
    }
    std::vector<PluginDescription> substitutesFor(const PluginRef& missing) const override
    {
        std::vector<PluginDescription> out;
        for (const auto& d : items)
            if (d.ref.name == missing.name && d.ref.vendor == missing.vendor &&
                !(d.ref.format == missing.format && d.ref.uid == missing.uid))
                out.push_back(d);
        return out;
    }
    bool isBlacklisted(const fs::path&) const override
    {
        return false;
    }
    std::vector<BlacklistedFile> blacklisted() const override
    {
        return {};
    }
    void unblacklist(const fs::path&) override
    {
    }

    std::vector<PluginDescription> items;
};

PluginModel makePlugin(SessionModel& session, ChannelId channel, PluginFormatId format, const char* uid,
                       const char* name, bool bypass = false)
{
    PluginModel plugin;
    plugin.id = PluginId{session.nextId.pl++};
    plugin.ref.format = format;
    plugin.ref.uid = uid;
    plugin.ref.name = name;
    plugin.ref.vendor = "BacklineDSP Test";
    plugin.ref.path = std::string("$VST3/") + name + ".vst3";
    plugin.label = name;
    plugin.bypass = bypass;
    for (auto& c : session.channels)
        if (c.id == channel)
            c.chain.push_back(plugin.id);
    session.plugins.push_back(plugin);
    return plugin;
}

SessionModel makeSession()
{
    SessionModel session;
    ChannelModel ch;
    ch.id = ChannelId{session.nextId.ch++};
    ch.name = "Voz";
    session.channels.push_back(ch);
    ChannelModel ch2;
    ch2.id = ChannelId{session.nextId.ch++};
    ch2.name = "Guitarra";
    session.channels.push_back(ch2);
    return session;
}

RfxChain parseOk(const std::string& text)
{
    auto parsed = parseRfxChain(text);
    REQUIRE(parsed.chain.has_value());
    return *parsed.chain;
}

std::vector<std::byte> bytesOf(std::string_view text)
{
    std::vector<std::byte> out;
    for (const char c : text)
        out.push_back(static_cast<std::byte>(c));
    return out;
}

fs::path tempDir()
{
    static const backlinedsp::testing::ScratchDir dir("ws038"); // WS-250: única por proceso, dentro de build/
    return dir.path();
}
} // namespace

TEST_CASE("Rfx parse del fixture con dos VST3 conserva identidad, orden, bypass y estado", "[rfx]")
{
    const auto chain = parseOk(fixture("two-vst3.RfxChain"));
    REQUIRE(chain.plugins.size() == 2);

    const auto& eq = chain.plugins[0];
    CHECK(eq.type == "VST3");
    CHECK(eq.name == "Synthetic EQ");
    CHECK(eq.vendor == "BacklineDSP Test");
    CHECK(eq.file == "SyntheticEQ.vst3");
    CHECK(eq.uid == kEqUid);
    CHECK(eq.label == "Mi EQ");
    CHECK_FALSE(eq.bypass);
    CHECK(eq.fxid == "{AAAAAAAA-0000-4000-8000-000000000001}");
    CHECK(eq.stateUnderstood);
    CHECK(eq.state == bytesOf("HELLO"));
    CHECK(eq.rawState.size() == 13);

    const auto& comp = chain.plugins[1];
    CHECK(comp.name == "Synthetic Comp"); // VST3i: la i de instrumento se normaliza
    CHECK(comp.type == "VST3");
    CHECK(comp.uid == kCompUid);
    CHECK(comp.bypass);
    CHECK_FALSE(comp.stateUnderstood); // cabecera que no cuadra
    CHECK(comp.rawState.size() == 5);
    CHECK(comp.state.empty());
}

TEST_CASE("Rfx parse del fixture VST2 une las lineas base64 y no entiende el estado", "[rfx]")
{
    const auto chain = parseOk(fixture("vst2.RfxChain"));
    REQUIRE(chain.plugins.size() == 1);
    const auto& p = chain.plugins[0];
    CHECK(p.type == "VST");
    CHECK(p.name == "SynthVerb");
    CHECK(p.vendor == "Test Audio");
    CHECK(p.file == "synthverb.dll");
    CHECK(p.uid == "1398362884");
    CHECK(p.rawState.size() == 200);
    CHECK(static_cast<int>(p.rawState[199]) == 199);
    CHECK_FALSE(p.stateUnderstood);
}

TEST_CASE("Rfx parse del fixture AU sin envoltura FXCHAIN", "[rfx]")
{
    const auto chain = parseOk(fixture("au.RfxChain"));
    REQUIRE(chain.plugins.size() == 1);
    CHECK(chain.plugins[0].type == "AU");
    CHECK(chain.plugins[0].name == "Synthetic AU");
    CHECK(chain.plugins[0].vendor == "Test Audio");
    CHECK(chain.plugins[0].uid.empty());
    CHECK(chain.plugins[0].fxid == "{CCCCCCCC-0000-4000-8000-000000000001}");
}

TEST_CASE("Rfx parse rechaza texto ajeno y tolera CRLF, bloques desconocidos y base64 roto", "[rfx]")
{
    const auto garbage = parseRfxChain("hola mundo\nesto no es una cadena\n");
    CHECK_FALSE(garbage.chain.has_value());
    REQUIRE_FALSE(garbage.issues.empty());
    CHECK(garbage.issues.front().severity == IssueSeverity::Error);

    std::string text = fixture("two-vst3.RfxChain");
    std::string crlf;
    for (const char c : text)
    {
        if (c == '\n')
            crlf += '\r';
        crlf += c;
    }
    CHECK(parseOk(crlf).plugins.size() == 2);

    const auto withJs = parseRfxChain("<FXCHAIN\nBYPASS 0 0 0\n<JS \"loser/foo\" \"\"\n<NESTED\n>\n>\n"
                                      "BYPASS 0 0 0\n<VST \"VST3: A (B)\" \"a.vst3\" 0 \"\" 1{" +
                                      std::string(kEqUid) + "} \"\"\n!!!no-es-base64!!!\n>\n>\n");
    REQUIRE(withJs.chain.has_value());
    REQUIRE(withJs.chain->plugins.size() == 1); // el JSFX se omite
    CHECK(withJs.chain->plugins[0].rawState.empty());
    CHECK(std::any_of(withJs.issues.begin(), withJs.issues.end(),
                      [](const RfxIssue& i) { return i.severity == IssueSeverity::Warning; }));
}

TEST_CASE("Rfx write y parse son idempotentes para los tres fixtures", "[rfx]")
{
    for (const char* name : {"two-vst3.RfxChain", "vst2.RfxChain", "au.RfxChain"})
    {
        CAPTURE(name);
        const auto first = parseOk(fixture(name));
        const auto text = writeRfxChain(first);
        const auto second = parseOk(text);
        CHECK(second == first);
        CHECK(writeRfxChain(second) == text);
    }
}

TEST_CASE("Rfx write es determinista y rellena el FXID si falta", "[rfx]")
{
    RfxChain chain;
    RfxChainPlugin p;
    p.type = "VST3";
    p.name = "X";
    p.vendor = "Y";
    p.uid = kEqUid;
    chain.plugins = {p, p};
    const auto a = writeRfxChain(chain);
    CHECK(a == writeRfxChain(chain));
    const auto parsed = parseOk(a);
    REQUIRE(parsed.plugins.size() == 2);
    CHECK_FALSE(parsed.plugins[0].fxid.empty());
    CHECK(parsed.plugins[0].fxid != parsed.plugins[1].fxid); // la posicion entra en el GUID
    CHECK(writeRfxChain(parsed) == a);
}

TEST_CASE("Rfx write sin envoltura FXCHAIN se lee igual", "[rfx]")
{
    const auto chain = parseOk(fixture("two-vst3.RfxChain"));
    RfxWriteOptions options;
    options.fxchainWrapper = false;
    const auto bare = writeRfxChain(chain, options);
    CHECK(bare.find("<FXCHAIN") == std::string::npos);
    CHECK(parseOk(bare) == chain);
    CHECK(writeRfxChain(chain).rfind("<FXCHAIN\n", 0) == 0);
}

TEST_CASE("Rfx export de un canal con tres plugins y bypass", "[rfx]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(session, ch, PluginFormatId::Vst3, kCompUid, "Synthetic Comp", true);
    auto third = makePlugin(session, ch, PluginFormatId::Vst3, "0123456789ABCDEF0123456789ABCDEF", "Synthetic Verb");
    session.plugins.back().label = "Reverb sala";
    (void)third;

    const auto chain = exportChannelChain(session, ch, nullptr);
    REQUIRE(chain.has_value());
    REQUIRE(chain->plugins.size() == 3);
    CHECK(chain->warnings.empty());
    CHECK(chain->plugins[0].name == "Synthetic EQ");
    CHECK(chain->plugins[0].file == "Synthetic EQ.vst3");
    CHECK(chain->plugins[0].label.empty());
    CHECK(chain->plugins[1].bypass);
    CHECK(chain->plugins[2].label == "Reverb sala");
    CHECK(chain->plugins[1].rawState.empty()); // por defecto no se exporta estado

    const auto text = writeRfxChain(*chain);
    CHECK(text.find("BYPASS 1 0 0") != std::string::npos);
    CHECK(text.find(std::string("{") + kCompUid + "}") != std::string::npos);
    const auto back = parseOk(text);
    REQUIRE(back.plugins.size() == 3);
    CHECK(back.plugins[0].uid == kEqUid);
    CHECK(back.plugins[2].uid == "0123456789ABCDEF0123456789ABCDEF");
    CHECK(back.plugins[2].label == "Reverb sala");

    CHECK_FALSE(exportChannelChain(session, ChannelId{99}, nullptr).has_value());
}

TEST_CASE("Rfx export de un canal no lineal avisa y exporta la cadena en orden", "[rfx]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(session, ch, PluginFormatId::Vst3, kCompUid, "Synthetic Comp");
    ConnectionModel c;
    c.from = {EndpointKind::In, 0};
    c.to = {EndpointKind::Plugin, 1};
    session.channels[0].routing.push_back(c);

    const auto chain = exportChannelChain(session, ch, nullptr);
    REQUIRE(chain.has_value());
    CHECK(chain->plugins.size() == 2);
    REQUIRE(chain->warnings.size() == 1);
    CHECK(chain->warnings[0].find("routing libre") != std::string::npos);
}

TEST_CASE("Rfx CLAP se exporta como comentario con aviso y se vuelve a leer", "[rfx]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    auto clap = makePlugin(session, ch, PluginFormatId::Clap, "com.test.clapfx", "Clap FX", true);
    (void)clap;

    const auto chain = exportChannelChain(session, ch, nullptr);
    REQUIRE(chain.has_value());
    REQUIRE(chain->warnings.size() == 1);
    CHECK(chain->warnings[0].find("CLAP") != std::string::npos);
    const auto text = writeRfxChain(*chain);
    CHECK(text.find("# WS-CLAP 1 \"com.test.clapfx\"") != std::string::npos);
    const auto back = parseOk(text);
    REQUIRE(back.plugins.size() == 2);
    CHECK(back.plugins[1].type == "CLAP");
    CHECK(back.plugins[1].uid == "com.test.clapfx");
    CHECK(back.plugins[1].bypass);
    CHECK(back.plugins[0].name == "Synthetic EQ"); // el orden se conserva
}

TEST_CASE("Rfx estado de JUCE hace round trip a traves del archivo con la cabecera provisional", "[rfx]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    session.plugins[0].state = PluginState{"juce.vst3", bytesOf("estado-de-prueba-0123456789")};

    RfxExportOptions options;
    options.embedState = true;
    const auto chain = exportChannelChain(session, ch, nullptr, options);
    REQUIRE(chain.has_value());
    const auto parsed = parseOk(writeRfxChain(*chain));
    REQUIRE(parsed.plugins.size() == 1);
    CHECK(parsed.plugins[0].stateUnderstood);

    FakeCatalog catalog;
    catalog.add(PluginFormatId::Vst3, kEqUid, "Synthetic EQ", "BacklineDSP Test");
    auto target = makeSession();
    const auto report = importChainIntoChannel(target, ChannelId{2}, parsed, &catalog, nullptr);
    REQUIRE(report.status == ImportReport::Status::Ok);
    REQUIRE(target.plugins.size() == 1);
    REQUIRE(target.plugins[0].state.has_value());
    CHECK(target.plugins[0].state->codec == "juce.vst3");
    CHECK(target.plugins[0].state->data == bytesOf("estado-de-prueba-0123456789"));
    CHECK(report.stateNotImported.empty());
}

TEST_CASE("Rfx import resuelve por uid conocido, respeta nextId, orden y bypass", "[rfx]")
{
    FakeCatalog catalog;
    catalog.add(PluginFormatId::Vst3, kEqUid, "Synthetic EQ", "BacklineDSP Test", "$VST3/Real/SyntheticEQ.vst3");
    catalog.add(PluginFormatId::Vst3, kCompUid, "Synthetic Comp", "BacklineDSP Test");

    auto session = makeSession();
    makePlugin(session, ChannelId{2}, PluginFormatId::Vst3, "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF", "Previo");
    const auto chain = parseOk(fixture("two-vst3.RfxChain"));
    const auto report = importChainIntoChannel(session, ChannelId{2}, chain, &catalog, nullptr);

    REQUIRE(report.status == ImportReport::Status::Ok);
    CHECK(report.imported == 2);
    CHECK(report.missing.empty());
    CHECK(report.substituted.empty());
    // el primero tiene estado entendido; el segundo trae un chunk que no cuadra con la cabecera
    CHECK(report.stateNotImported == std::vector<std::string>{"Synthetic Comp (BacklineDSP Test)"});

    const auto& ch = session.channels[1];
    REQUIRE(ch.chain.size() == 3); // se anade al final
    CHECK(ch.chain[1].value == 2);
    CHECK(ch.chain[2].value == 3);
    CHECK(session.nextId.pl == 4);
    const auto& eq = session.plugins[1];
    CHECK(eq.ref.path == "$VST3/Real/SyntheticEQ.vst3"); // la referencia sale del catalogo
    CHECK(eq.label == "Mi EQ");
    CHECK_FALSE(eq.missing);
    CHECK_FALSE(eq.bypass);
    REQUIRE(eq.state.has_value());
    CHECK(eq.state->codec == "juce.vst3");
    CHECK(eq.state->data == bytesOf("HELLO"));
    const auto& comp = session.plugins[2];
    CHECK(comp.bypass);
    REQUIRE(comp.state.has_value());
    CHECK(comp.state->codec == kReaperRawStateCodec);
    CHECK(comp.state->data.size() == 5);
}

TEST_CASE("Rfx import usa un sustituto por nombre y fabricante y no aplica su estado", "[rfx]")
{
    FakeCatalog catalog;
    // El mismo plugin con otro class ID (otra version) y la version CLAP del segundo.
    catalog.add(PluginFormatId::Vst3, "99999999999999999999999999999999", "Synthetic EQ", "BacklineDSP Test");
    catalog.add(PluginFormatId::Clap, "com.test.comp", "Synthetic Comp", "BacklineDSP Test");

    auto session = makeSession();
    const auto report =
        importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("two-vst3.RfxChain")), &catalog, nullptr);
    REQUIRE(report.status == ImportReport::Status::Ok);
    CHECK(report.missing.empty());
    REQUIRE(report.substituted.size() == 2);
    CHECK(report.substituted[0] == "Synthetic EQ (BacklineDSP Test) -> Synthetic EQ (VST3)");
    CHECK(report.substituted[1] == "Synthetic Comp (BacklineDSP Test) -> Synthetic Comp (CLAP)");
    CHECK(session.plugins[0].ref.uid == "99999999999999999999999999999999");
    CHECK(session.plugins[1].ref.format == PluginFormatId::Clap);
    CHECK_FALSE(session.plugins[0].missing);
    // el estado era de otra clase: se guarda en bruto y se avisa
    REQUIRE(session.plugins[0].state.has_value());
    CHECK(session.plugins[0].state->codec == kReaperRawStateCodec);
    CHECK(report.stateNotImported.size() == 2);
}

TEST_CASE("Rfx import deja missing lo que no existe y lo que el host no carga", "[rfx]")
{
    FakeCatalog catalog; // vacio
    auto session = makeSession();
    const auto vst2 =
        importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("vst2.RfxChain")), &catalog, nullptr);
    REQUIRE(vst2.status == ImportReport::Status::Ok);
    CHECK(vst2.missing == std::vector<std::string>{"SynthVerb (Test Audio)"});
    CHECK_FALSE(vst2.warnings.empty()); // VST2 no soportado
    REQUIRE(session.plugins.size() == 1);
    CHECK(session.plugins[0].missing);
    REQUIRE(session.plugins[0].state.has_value()); // se conserva el blob
    CHECK(session.plugins[0].state->codec == kReaperRawStateCodec);

    const auto au = importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("au.RfxChain")), nullptr, nullptr);
    CHECK(au.missing == std::vector<std::string>{"Synthetic AU (Test Audio)"});
    CHECK(session.channels[0].chain.size() == 2);

    // un VST3 faltante con estado entendido conserva el blob de JUCE para cuando aparezca el plugin
    const auto vst3 =
        importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("two-vst3.RfxChain")), nullptr, nullptr);
    CHECK(vst3.missing.size() == 2);
    REQUIRE(session.plugins[2].state.has_value());
    CHECK(session.plugins[2].state->codec == "juce.vst3");
    CHECK(session.plugins[2].ref.uid == kEqUid);
}

TEST_CASE("Rfx import respeta limit.pluginInstances de Free y deja la sesion intacta", "[rfx]")
{
    FakeCatalog catalog;
    catalog.add(PluginFormatId::Vst3, kEqUid, "Synthetic EQ", "BacklineDSP Test");
    catalog.add(PluginFormatId::Vst3, kCompUid, "Synthetic Comp", "BacklineDSP Test");

    auto session = makeSession();
    for (int i = 0; i < 4; ++i) // Free admite 5 instancias: queda un hueco, la cadena trae 2
        makePlugin(session, ChannelId{1}, PluginFormatId::Vst3, "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF", "Previo");
    const auto before = session;

    const auto report = importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("two-vst3.RfxChain")), &catalog,
                                               &kReferenceLimits);
    CHECK(report.status == ImportReport::Status::LimitReached);
    REQUIRE(report.limit.has_value());
    CHECK(report.limit->code == ErrorCode::LimitPluginInstances);
    CHECK(report.limit->max == 5);
    CHECK(report.imported == 0);
    CHECK(session.plugins.size() == before.plugins.size());
    CHECK(session.channels[0].chain == before.channels[0].chain);
    CHECK(session.nextId.pl == before.nextId.pl);

    // sin limites (Pro) cabe
    const auto pro =
        importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("two-vst3.RfxChain")), &catalog, nullptr);
    CHECK(pro.status == ImportReport::Status::Ok);
    CHECK(session.channels[0].chain.size() == 6);
}

TEST_CASE("Rfx import detecta canal inexistente y canal fuera de la edicion", "[rfx]")
{
    auto session = makeSession();
    const auto chain = parseOk(fixture("two-vst3.RfxChain"));
    CHECK(importChainIntoChannel(session, ChannelId{42}, chain, nullptr, nullptr).status ==
          ImportReport::Status::ChannelNotFound);

    EditionLimits oneChannel = kReferenceLimits;
    oneChannel.channels = 1;
    CHECK(importChainIntoChannel(session, ChannelId{2}, chain, nullptr, &oneChannel).status ==
          ImportReport::Status::ChannelInactive);
    CHECK(session.plugins.empty());
}

TEST_CASE("Rfx comandos chain.exportRfx y chain.importRfx hacen round trip en el codec", "[rfx][protocol]")
{
    const Command exportCmd = ChainExportRfx{ChannelId{3}, "C:/tmp/cadena.RfxChain", true};
    const Command importCmd = ChainImportRfx{ChannelId{1}, "C:/tmp/cadena.RfxChain"};
    for (const auto& command : {exportCmd, importCmd})
    {
        const auto text = serialize(ClientMessage{CommandEnvelope{7, command}});
        ErrorInfo error;
        const auto parsed = parseClientMessage(text, error);
        REQUIRE(parsed.has_value());
        CHECK(serialize(*parsed) == text);
    }
    ErrorInfo error;
    const auto parsed = parseClientMessage(
        R"({"type":"chain.exportRfx","id":1,"data":{"channelId":"ch2","path":"x.RfxChain"}})", error);
    REQUIRE(parsed.has_value());
    const auto& envelope = std::get<CommandEnvelope>(*parsed);
    const auto& cmd = std::get<ChainExportRfx>(envelope.command);
    CHECK(cmd.channelId.value == 2);
    CHECK_FALSE(cmd.includeState);
}

TEST_CASE("Rfx el modo SHOW bloquea el import pero no el export", "[rfx][protocol]")
{
    CHECK(isLockedByShowMode(Command{ChainImportRfx{ChannelId{1}, "x"}}));
    CHECK_FALSE(isLockedByShowMode(Command{ChainExportRfx{ChannelId{1}, "x", false}}));
}

TEST_CASE("Rfx comandos del motor escriben y leen el archivo", "[rfx][protocol]")
{
    auto session = makeSession();
    makePlugin(session, ChannelId{1}, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(session, ChannelId{1}, PluginFormatId::Vst3, kCompUid, "Synthetic Comp", true);
    const auto file = tempDir() / "cadena.RfxChain";
    const auto utf8 = file.generic_u8string();
    const std::string path(utf8.begin(), utf8.end());

    const auto exported = runChainExportRfx(session, nullptr, ChainExportRfx{ChannelId{1}, path, false});
    REQUIRE(exported.ok());
    CHECK(exported.data.find("\"exported\":2") != std::string::npos);
    CHECK(readAll(file).rfind("<FXCHAIN", 0) == 0);

    auto target = makeSession();
    const auto imported = runChainImportRfx(target, nullptr, kReferenceLimits, ChainImportRfx{ChannelId{2}, path});
    REQUIRE(imported.ok());
    CHECK(imported.data.find("\"imported\":2") != std::string::npos);
    CHECK(imported.data.find("\"missing\":[\"Synthetic EQ (BacklineDSP Test)\"") != std::string::npos);
    CHECK(target.channels[1].chain.size() == 2);

    const auto noFile =
        runChainImportRfx(target, nullptr, kReferenceLimits, ChainImportRfx{ChannelId{2}, path + ".no-existe"});
    REQUIRE_FALSE(noFile.ok());
    CHECK(noFile.error->code == ErrorCode::SessionIo);

    const auto noChannel = runChainExportRfx(session, nullptr, ChainExportRfx{ChannelId{9}, path, false});
    REQUIRE_FALSE(noChannel.ok());
    CHECK(noChannel.error->code == ErrorCode::NotFoundChannel);

    {
        std::ofstream(tempDir() / "basura.RfxChain") << "esto no es una cadena\n";
    }
    const auto garbage = (tempDir() / "basura.RfxChain").generic_u8string();
    const auto bad = runChainImportRfx(target, nullptr, kReferenceLimits,
                                       ChainImportRfx{ChannelId{2}, std::string(garbage.begin(), garbage.end())});
    CHECK_FALSE(bad.ok());
}

// --- WS-099: estado vivo de CLAP y AU, aviso plugin.noState y slot --------------------------------------------------

TEST_CASE("Rfx99 CLAP con estado hace ida y vuelta por el campo final de la linea WS-CLAP", "[rfx][ws099]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Clap, "com.test.clapfx", "Clap FX");
    session.plugins[0].state = PluginState{"clap.state", bytesOf("estado-clap-0123456789")};

    RfxExportOptions options;
    options.embedState = true;
    const auto chain = exportChannelChain(session, ch, nullptr, options);
    REQUIRE(chain.has_value());
    const auto text = writeRfxChain(*chain);
    CHECK(text.find("# WS-CLAP 0 \"com.test.clapfx\" \"Clap FX\" \"BacklineDSP Test\" ") != std::string::npos);

    const auto parsed = parseOk(text);
    REQUIRE(parsed.plugins.size() == 1);
    CHECK(parsed.plugins[0].stateUnderstood);
    CHECK(parsed.plugins[0].state == bytesOf("estado-clap-0123456789"));

    FakeCatalog catalog;
    catalog.add(PluginFormatId::Clap, "com.test.clapfx", "Clap FX", "BacklineDSP Test");
    auto target = makeSession();
    const auto report = importChainIntoChannel(target, ChannelId{2}, parsed, &catalog, nullptr);
    REQUIRE(report.status == ImportReport::Status::Ok);
    REQUIRE(target.plugins[0].state.has_value());
    CHECK(target.plugins[0].state->codec == "clap.state");
    CHECK(target.plugins[0].state->data == bytesOf("estado-clap-0123456789"));
    CHECK(report.stateNotImported.empty());
}

TEST_CASE("Rfx99 la linea WS-CLAP sin campo de estado se sigue leyendo", "[rfx][ws099]")
{
    const auto parsed = parseOk("# WS-CLAP 1 \"com.test.clapfx\" \"Clap FX\" \"BacklineDSP Test\"\n");
    REQUIRE(parsed.plugins.size() == 1);
    CHECK(parsed.plugins[0].type == "CLAP");
    CHECK(parsed.plugins[0].bypass);
    CHECK_FALSE(parsed.plugins[0].stateUnderstood);
    CHECK(parsed.plugins[0].state.empty());

    const auto broken = parseRfxChain("# WS-CLAP 0 \"a\" \"B\" \"C\" !!!no-es-base64!!!\n");
    REQUIRE(broken.chain.has_value());
    CHECK(broken.chain->plugins.size() == 1);
    CHECK_FALSE(broken.issues.empty());
}

TEST_CASE("Rfx99 AU con estado hace ida y vuelta por el comentario WS-AU-STATE", "[rfx][ws099]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::AudioUnit, "aufx-test-wsv", "AU FX");
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    session.plugins[0].state = PluginState{"juce.au", bytesOf("estado-au-0123456789")};

    RfxExportOptions options;
    options.embedState = true;
    const auto chain = exportChannelChain(session, ch, nullptr, options);
    REQUIRE(chain.has_value());
    const auto text = writeRfxChain(*chain);
    CHECK(text.find("# WS-AU-STATE ") != std::string::npos);

    const auto parsed = parseOk(text);
    REQUIRE(parsed.plugins.size() == 2);
    CHECK(parsed.plugins[0].type == "AU");
    CHECK(parsed.plugins[0].state == bytesOf("estado-au-0123456789"));
    CHECK_FALSE(parsed.plugins[1].stateUnderstood); // el estado del AU no se pega al plugin siguiente

    FakeCatalog catalog;
    catalog.add(PluginFormatId::AudioUnit, "aufx-test-wsv", "AU FX", "BacklineDSP Test");
    auto target = makeSession();
    const auto report = importChainIntoChannel(target, ChannelId{2}, parsed, &catalog, nullptr);
    REQUIRE(report.status == ImportReport::Status::Ok);
    REQUIRE(target.plugins[0].state.has_value());
    CHECK(target.plugins[0].state->codec == "juce.au");
    CHECK(target.plugins[0].state->data == bytesOf("estado-au-0123456789"));
}

TEST_CASE("Rfx99 un plugin sin estado sale sin el y avisa con plugin.noState", "[rfx][ws099]")
{
    auto session = makeSession();
    const ChannelId ch{1};
    makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(session, ch, PluginFormatId::Vst3, kCompUid, "Synthetic Comp");
    session.plugins[1].state = PluginState{"juce.vst3", bytesOf("estado-de-prueba-0123456789")};

    RfxExportOptions options;
    options.embedState = true;
    const auto chain = exportChannelChain(session, ch, nullptr, options);
    REQUIRE(chain.has_value());
    REQUIRE(chain->warnings.size() == 1);
    CHECK(chain->warnings[0].rfind("plugin.noState: Synthetic EQ", 0) == 0);
    CHECK_FALSE(chain->plugins[0].stateUnderstood);
    CHECK(chain->plugins[1].stateUnderstood);

    // Sin includeState no hay estado que esperar, así que tampoco aviso.
    CHECK(exportChannelChain(session, ch, nullptr)->warnings.empty());
}

TEST_CASE("Rfx99 chain.importRfx con slot inserta en esa posicion y sin slot al final", "[rfx][ws099]")
{
    FakeCatalog catalog;
    catalog.add(PluginFormatId::Vst3, kEqUid, "Synthetic EQ", "BacklineDSP Test");
    catalog.add(PluginFormatId::Vst3, kCompUid, "Synthetic Comp", "BacklineDSP Test");
    auto source = makeSession();
    makePlugin(source, ChannelId{1}, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(source, ChannelId{1}, PluginFormatId::Vst3, kCompUid, "Synthetic Comp");
    const auto chain = exportChannelChain(source, ChannelId{1}, &catalog);
    REQUIRE(chain.has_value());

    auto target = makeSession();
    makePlugin(target, ChannelId{2}, PluginFormatId::Vst3, kCompUid, "Primero");
    makePlugin(target, ChannelId{2}, PluginFormatId::Vst3, kCompUid, "Segundo");
    REQUIRE(importChainIntoChannel(target, ChannelId{2}, *chain, &catalog, nullptr, 1).status ==
            ImportReport::Status::Ok);
    const auto& ids = target.channels[1].chain;
    REQUIRE(ids.size() == 4);
    const auto labelAt = [&](std::size_t i)
    {
        for (const auto& p : target.plugins)
            if (p.id == ids[i])
                return p.label;
        return std::string{};
    };
    CHECK(labelAt(0) == "Primero");
    CHECK(labelAt(1) == "Synthetic EQ");
    CHECK(labelAt(2) == "Synthetic Comp");
    CHECK(labelAt(3) == "Segundo");

    // slot fuera de rango = al final; slot en el codec ida y vuelta.
    REQUIRE(importChainIntoChannel(target, ChannelId{2}, *chain, &catalog, nullptr, 99).status ==
            ImportReport::Status::Ok);
    CHECK(target.channels[1].chain.size() == 6);
    CHECK(labelAt(5) == "Synthetic Comp");

    const Command withSlot = ChainImportRfx{ChannelId{1}, "x.RfxChain", 2};
    const auto text = serialize(ClientMessage{CommandEnvelope{1, withSlot}});
    CHECK(text.find("\"slot\":2") != std::string::npos);
    ErrorInfo error;
    const auto back = parseClientMessage(text, error);
    REQUIRE(back.has_value());
    CHECK(std::get<ChainImportRfx>(std::get<CommandEnvelope>(*back).command).slot == 2);
}

namespace
{
/// WS-334 (fase 4ab, L3): la causa de cada aviso recompone su texto con `engine.status.chain.warning`.
void checkWarningCauses(const std::vector<std::string>& warnings, const std::vector<std::string>& causes)
{
    REQUIRE(causes.size() == warnings.size());
    for (std::size_t i = 0; i < warnings.size(); ++i)
    {
        INFO(warnings[i]);
        const auto cause = engine_texts::causeFromText(causes[i]);
        REQUIRE(cause.is_object());
        CHECK(engine_texts::argsDepth(nlohmann::json{{"cause", cause}}) == 1);
        const auto rebuilt = i18n::trJson("engine.status.chain.warning", nlohmann::json{{"cause", cause}}.dump());
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == warnings[i]);
    }
}
} // namespace

TEST_CASE("Rfx los avisos de export y de import llevan su causa y conservan su texto (WS-334 L3)", "[rfx][ws334]")
{
    i18n::resetForTests();
    // Export: canal no lineal, CLAP y un plugin sin estado con `includeState`.
    {
        auto session = makeSession();
        const ChannelId ch{1};
        makePlugin(session, ch, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
        makePlugin(session, ch, PluginFormatId::Clap, "com.test.clapfx", "Clap FX");
        ConnectionModel c;
        c.from = {EndpointKind::In, 0};
        c.to = {EndpointKind::Plugin, 1};
        session.channels[0].routing.push_back(c);
        session.channels[0].chain.push_back(PluginId{9}); // un hueco: el plugin no existe en la sesión
        RfxExportOptions options;
        options.embedState = true;
        const auto chain = exportChannelChain(session, ch, nullptr, options);
        REQUIRE(chain.has_value());
        REQUIRE(chain->warnings.size() == 5);
        CHECK(chain->warnings[0] == "El canal ch1 tiene routing libre: se exporta s\xC3\xB3lo su cadena en orden, sin "
                                    "paralelos ni env\xC3\xADos");
        CHECK(chain->warnings[1] ==
              "plugin.noState: Synthetic EQ (BacklineDSP Test) no entreg\xC3\xB3 estado, se exporta sin \xC3\xA9l");
        CHECK(chain->warnings[2] == "CLAP Clap FX (BacklineDSP Test): la forma de Reaper no est\xC3\xA1 verificada, se "
                                    "exporta como comentario");
        CHECK(chain->warnings[3] ==
              "plugin.noState: Clap FX (BacklineDSP Test) no entreg\xC3\xB3 estado, se exporta sin \xC3\xA9l");
        CHECK(chain->warnings[4] == "El plugin pl9 no existe en la sesi\xC3\xB3n: se omite");
        checkWarningCauses(chain->warnings, chain->warningCauses);
    }
    // Import: canal con routing libre y un formato que el host no soporta.
    {
        auto session = makeSession();
        ConnectionModel c;
        c.from = {EndpointKind::In, 0};
        c.to = {EndpointKind::Pre, 0};
        session.channels[0].routing.push_back(c);
        const auto report =
            importChainIntoChannel(session, ChannelId{1}, parseOk(fixture("vst2.RfxChain")), nullptr, nullptr);
        REQUIRE(report.status == ImportReport::Status::Ok);
        REQUIRE(report.warnings.size() == 2);
        CHECK(report.warnings[0] == "El canal ch1 tiene routing libre: los plugins se a\xC3\xB1"
                                    "aden al final de la cadena sin conexiones");
        CHECK(report.warnings[1] ==
              "SynthVerb (Test Audio): formato VST no soportado por este host, queda como faltante");
        checkWarningCauses(report.warnings, report.warningCauses);
    }
    // Lectura: cada incidencia del lector lleva su causa en `args`.
    {
        const auto result =
            parseRfxChain("<FXCHAIN\nBYPASS 0 0 0\n<JS \"loser/foo\" \"\"\n>\nBYPASS 0 0 0\n<VST \"VST3: A (B)\" "
                          "\"a.vst3\" 0 \"\" 1{" +
                          std::string(kEqUid) + "} \"\"\n!!!no-es-base64!!!\n>\n<VST \"\" \"\" 0 \"\" 1{12}\n>\n");
        REQUIRE_FALSE(result.issues.empty());
        std::vector<std::string> messages;
        std::vector<std::string> causes;
        for (const auto& issue : result.issues)
        {
            messages.push_back(issue.message);
            causes.push_back(issue.args);
        }
        checkWarningCauses(messages, causes);
        CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& m)
                          { return m == "El estado de A no es base64 v\xC3\xA1lido: se ignora"; }));
        CHECK(std::any_of(messages.begin(), messages.end(),
                          [](const std::string& m)
                          {
                              return m.rfind("Bloque '", 0) == 0 &&
                                     m.find("no soportado (JSFX u otro): se omite") != std::string::npos;
                          }));
    }
    {
        const auto result = parseRfxChain("hola mundo\n");
        REQUIRE(result.issues.size() == 1);
        CHECK(result.issues[0].message == "El texto no contiene una cadena de FX de Reaper");
        checkWarningCauses({result.issues[0].message}, {result.issues[0].args});
    }
    // Un aviso del estado vivo (`plugin.noState`) también lleva su causa.
    const auto live = engine_texts::causeChainExportLiveState("pl3 (EQ)");
    CHECK(engine_texts::causeMessage(live) ==
          "plugin.noState: pl3 (EQ) no entreg\xC3\xB3 su estado vivo, se exporta el \xC3\xBAltimo conocido");
}

namespace
{
/// WS-334 (L3, R1 del arquitecto): `warningCauses` del JSON de una orden: mismo tamaño que `warnings` y cada elemento
/// recompone su texto con `engine.status.chain.warning`.
void checkCommandWarnings(const std::string& data)
{
    const auto json = nlohmann::json::parse(data);
    const auto& warnings = json.at("warnings");
    REQUIRE(json.contains("warningCauses"));
    const auto& causes = json.at("warningCauses");
    REQUIRE(causes.size() == warnings.size());
    for (std::size_t i = 0; i < warnings.size(); ++i)
    {
        REQUIRE(causes[i].is_object());
        const auto rebuilt = i18n::trJson("engine.status.chain.warning", nlohmann::json{{"cause", causes[i]}}.dump());
        REQUIRE(rebuilt.has_value());
        CHECK(*rebuilt == warnings[i].get<std::string>());
    }
}
} // namespace

TEST_CASE("Rfx las ordenes chain.exportRfx y chain.importRfx publican warningCauses paralelo a warnings (WS-334 L3)",
          "[rfx][ws334]")
{
    i18n::resetForTests();
    auto session = makeSession();
    makePlugin(session, ChannelId{1}, PluginFormatId::Vst3, kEqUid, "Synthetic EQ");
    makePlugin(session, ChannelId{1}, PluginFormatId::Clap, "com.test.clapfx", "Clap FX");
    ConnectionModel c;
    c.from = {EndpointKind::In, 0};
    c.to = {EndpointKind::Plugin, 1};
    session.channels[0].routing.push_back(c);
    const auto file = tempDir() / "avisos.RfxChain";
    const auto utf8 = file.generic_u8string();
    const std::string path(utf8.begin(), utf8.end());

    const auto exported = runChainExportRfx(session, nullptr, ChainExportRfx{ChannelId{1}, path, false});
    REQUIRE(exported.ok());
    CHECK(nlohmann::json::parse(exported.data).at("warnings").size() == 2); // routing libre y CLAP
    checkCommandWarnings(exported.data);

    // Importar el archivo sobre un canal con routing libre, con un bloque JSFX y un estado roto añadidos al texto.
    {
        std::ofstream out(file, std::ios::binary | std::ios::app);
        out << "<JS \"loser/foo\" \"\"\n>\n";
    }
    auto target = makeSession();
    target.channels[1].routing.push_back(c);
    const auto imported = runChainImportRfx(target, nullptr, kReferenceLimits, ChainImportRfx{ChannelId{2}, path});
    REQUIRE(imported.ok());
    const auto json = nlohmann::json::parse(imported.data);
    CHECK(json.at("warnings").size() >= 2);
    checkCommandWarnings(imported.data);
}
