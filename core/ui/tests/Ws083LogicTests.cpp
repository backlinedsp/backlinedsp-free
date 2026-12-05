// WS-083: colecciones de plugins, plantillas de canal y copia de cadenas. Lógica pura y motor simulado, sin JUCE.
// Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "ChainTestSupport.h"
#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <fstream>

using namespace chain_test;
namespace fs = std::filesystem;

namespace
{
/// Carpeta temporal propia de cada caso (se borra al salir).
struct TempDir
{
    TempDir()
    {
        static std::atomic<int> counter{0};
        path = fs::temp_directory_path() /
               ("ws083-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    fs::path path;
};

PluginKey key(const char* uid, PluginFormatId format = PluginFormatId::Vst3)
{
    return PluginKey{format, uid};
}

PluginDescription describe(const char* name, const char* uid, PluginFormatId format = PluginFormatId::Vst3)
{
    PluginDescription d;
    d.ref.name = name;
    d.ref.uid = uid;
    d.ref.format = format;
    d.ref.vendor = "Acme";
    return d;
}

std::string slurp(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> labelsOf(const RackState& st, ChannelId channel)
{
    std::vector<std::string> out;
    if (const auto* c = viewOf(st, channel))
        for (const auto& s : c->slots)
            out.push_back(s.label);
    return out;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Colecciones
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws083 collections: crear, renombrar y quitar validan el nombre", "[ws083][logic][collections]")
{
    LibraryPrefs prefs;
    std::string voz;
    CHECK(prefs.createCollection("  Voz  ", &voz) == CollectionResult::Ok);
    CHECK(prefs.collections().front().name == "Voz"); // sin espacios en los extremos
    CHECK(prefs.createCollection("") == CollectionResult::Empty);
    CHECK(prefs.createCollection("   ") == CollectionResult::Empty);
    CHECK(prefs.createCollection("voz") == CollectionResult::Duplicate); // sin distinguir mayusculas
    CHECK(prefs.createCollection(std::string(41, 'a')) == CollectionResult::TooLong);

    std::string guitarra;
    REQUIRE(prefs.createCollection("Guitarra", &guitarra) == CollectionResult::Ok);
    CHECK(prefs.renameCollection(guitarra, "Voz") == CollectionResult::Duplicate);
    CHECK(prefs.renameCollection(guitarra, "Guitarra") == CollectionResult::NoChange);
    CHECK(prefs.renameCollection(guitarra, "Guitarras") == CollectionResult::Ok);
    CHECK(prefs.renameCollection("c99", "Otra") == CollectionResult::NotFound);

    CHECK(prefs.removeCollection(voz));
    CHECK_FALSE(prefs.removeCollection(voz));
    std::string nueva;
    REQUIRE(prefs.createCollection("Nueva", &nueva) == CollectionResult::Ok);
    CHECK(nueva != voz); // los ids no se reutilizan
    CHECK(describeCollectionResult(CollectionResult::Duplicate) == "Ya existe una colecci\xC3\xB3n con ese nombre");
}

TEST_CASE("ws083 collections: un plugin puede estar en varias y se guarda el nombre", "[ws083][logic][collections]")
{
    LibraryPrefs prefs;
    std::string a, b;
    REQUIRE(prefs.createCollection("A", &a) == CollectionResult::Ok);
    REQUIRE(prefs.createCollection("B", &b) == CollectionResult::Ok);
    CHECK(prefs.addToCollection(a, key("u1"), "EQ uno") == CollectionResult::Ok);
    CHECK(prefs.addToCollection(a, key("u1"), "EQ uno") == CollectionResult::NoChange);
    CHECK(prefs.addToCollection(b, key("u1"), "EQ uno") == CollectionResult::Ok);
    CHECK(prefs.addToCollection("c99", key("u1"), "x") == CollectionResult::NotFound);
    CHECK(prefs.collectionsOf(key("u1")) == std::vector<std::string>{a, b});
    CHECK(prefs.inCollection(a, key("u1")));
    CHECK_FALSE(prefs.inCollection(a, key("u1", PluginFormatId::Clap))); // formato + uid
    CHECK(prefs.removeFromCollection(a, key("u1")));
    CHECK_FALSE(prefs.removeFromCollection(a, key("u1")));
    CHECK(prefs.collectionsOf(key("u1")) == std::vector<std::string>{b});
    CHECK(prefs.findCollection(b)->items.front().name == "EQ uno");
}

TEST_CASE("ws083 collections: persisten en plugin-library.json junto a favoritos y se leen de vuelta",
          "[ws083][logic][collections]")
{
    TempDir dir;
    std::string voz, gtr;
    {
        LibraryPrefs prefs(dir.path);
        prefs.toggleFavorite(key("fav"));
        prefs.setKeyParams(key("kp"), {ParamId{3}});
        REQUIRE(prefs.createCollection("Voz", &voz) == CollectionResult::Ok);
        REQUIRE(prefs.createCollection("Guitarra", &gtr) == CollectionResult::Ok);
        prefs.addToCollection(voz, key("u1"), "EQ uno");
        prefs.addToCollection(voz, key("u2", PluginFormatId::Clap), "Comp dos");
        prefs.addToCollection(gtr, key("u1"), "EQ uno");
    }
    REQUIRE(fs::exists(dir.path / "plugin-library.json"));
    LibraryPrefs back(dir.path);
    REQUIRE(back.load());
    REQUIRE(back.collections().size() == 2);
    CHECK(back.collections()[0].name == "Voz"); // orden del usuario
    CHECK(back.collections()[1].name == "Guitarra");
    CHECK(back.collections()[0].items.size() == 2);
    CHECK(back.collections()[0].items[1].key == key("u2", PluginFormatId::Clap));
    CHECK(back.collections()[0].items[1].name == "Comp dos");
    CHECK(back.isFavorite(key("fav"))); // lo anterior sigue ahi
    CHECK(back.keyParamsOf(key("kp")) != nullptr);
    std::string next;
    REQUIRE(back.createCollection("Otra", &next) == CollectionResult::Ok);
    CHECK(next != voz);
    CHECK(next != gtr); // el contador sigue desde los ids guardados
}

TEST_CASE("ws083 collections: un archivo anterior sin colecciones, o con otra version o entradas rotas, se lee igual",
          "[ws083][logic][collections]")
{
    TempDir dir;
    const auto file = dir.path / "plugin-library.json";
    {
        std::ofstream out(file);
        out << R"({"version":1,"favorites":[{"format":"VST3","uid":"fav"}],"recent":[],"scanFolders":[]})";
    }
    LibraryPrefs old(dir.path);
    REQUIRE(old.load());
    CHECK(old.collections().empty());
    CHECK(old.isFavorite(key("fav")));

    {
        std::ofstream out(file);
        out << R"({"version":1,"favorites":[{"format":"VST3","uid":"fav"}],"collectionsVersion":99,
                   "collections":[{"id":"c1","name":"Futura","keys":[]}]})";
    }
    LibraryPrefs future(dir.path);
    REQUIRE(future.load());
    CHECK(future.collections().empty()); // version desconocida: se ignora esa parte
    CHECK(future.isFavorite(key("fav")));

    {
        std::ofstream out(file);
        out << R"({"version":1,"collectionsVersion":1,"collections":[
                   {"id":"c1","name":"Buena","keys":[{"format":"VST3","uid":"a","name":"A"},{"format":"XX","uid":"b"},{"uid":"c"}]},
                   {"id":"c2","name":"buena","keys":[]},
                   {"id":"c3","name":"","keys":[]},
                   {"name":"SinId"},
                   7,
                   {"id":"c1","name":"IdRepetido","keys":[]}]})";
    }
    LibraryPrefs broken(dir.path);
    REQUIRE(broken.load());
    REQUIRE(broken.collections().size() == 1); // se saltan el nombre repetido, el vacio, sin id e id repetido
    CHECK(broken.collections()[0].name == "Buena");
    CHECK(broken.collections()[0].items.size() == 1); // y las claves con formato desconocido o incompletas
}

TEST_CASE("ws083 collections: el filtro por coleccion combina con la busqueda y un plugin ausente se marca",
          "[ws083][logic][collections]")
{
    LibraryPrefs prefs;
    const std::vector<PluginDescription> catalog = {describe("Alfa EQ", "a"), describe("Beta Comp", "b"),
                                                    describe("Gamma EQ", "g")};
    std::string voz;
    REQUIRE(prefs.createCollection("Voz", &voz) == CollectionResult::Ok);
    prefs.addToCollection(voz, key("a"), "Alfa EQ");
    prefs.addToCollection(voz, key("g"), "Gamma EQ");
    prefs.addToCollection(voz, key("ausente"), "Plugin viejo"); // ya no esta en el catalogo

    LibraryFilter filter;
    filter.collection = voz;
    CHECK(filter.active());
    CHECK(filterPlugins(catalog, filter, prefs) == std::vector<std::size_t>{0, 2});
    filter.query = "gamma";
    CHECK(filterPlugins(catalog, filter, prefs) == std::vector<std::size_t>{2});
    filter.query.clear();
    filter.collection = "c99"; // una coleccion que ya no existe no deja pasar nada
    CHECK(filterPlugins(catalog, filter, prefs).empty());

    const auto missing = missingCollectionItems(*prefs.findCollection(voz), catalog);
    REQUIRE(missing.size() == 1);
    CHECK(missing[0].name == "Plugin viejo");
    CHECK(collectionLabel(*prefs.findCollection(voz), catalog) == "Voz (2 de 3)");
    CHECK(prefs.removeFromCollection(voz, key("ausente"))); // se pueden quitar
    CHECK(collectionLabel(*prefs.findCollection(voz), catalog) == "Voz (2)");
}

// ---------------------------------------------------------------------------------------------------------------------
// Respuestas del motor y plan
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws083 transfer: se leen las respuestas de exportar e importar", "[ws083][logic][template]")
{
    ChainTransferResult exported;
    exported.kind = ChainTransferResult::Kind::Export;
    REQUIRE(parseChainTransfer(R"({"exported":3,"path":"C:/x/voz.RfxChain","warnings":["Sin estado: EQ"]})", exported));
    CHECK(exported.count == 3);
    CHECK(exported.path == "C:/x/voz.RfxChain");
    CHECK(exported.warnings == std::vector<std::string>{"Sin estado: EQ"});

    ChainTransferResult imported;
    imported.kind = ChainTransferResult::Kind::Import;
    REQUIRE(parseChainTransfer(
        R"({"imported":2,"missing":["Viejo"],"stateNotImported":["A"],"substituted":["B -> C"],"warnings":[]})",
        imported));
    CHECK(imported.count == 2);
    CHECK(imported.missing == std::vector<std::string>{"Viejo"});
    CHECK(imported.stateNotImported == std::vector<std::string>{"A"});
    CHECK(imported.substituted == std::vector<std::string>{"B -> C"});

    ChainTransferResult bad;
    bad.kind = ChainTransferResult::Kind::Import;
    CHECK_FALSE(parseChainTransfer("no es json", bad));
    CHECK_FALSE(parseChainTransfer(R"({"otra":1})", bad));
}

TEST_CASE("ws083 transfer: el plan comprueba SHOW, cupo, destino y presupuesto de latencia", "[ws083][logic][copy]")
{
    auto e = makeEngine();
    const auto source = chainSource(e->state(), ch(1));
    REQUIRE(source.has_value());
    CHECK(source->pluginCount == 2);

    auto plan = planTransfer(e->state(), *source, ch(4), TransferMode::Append); // ch4 vacio
    CHECK(plan.allowed());
    CHECK_FALSE(plan.needsChoice);
    CHECK(plan.destinationName == "4 \xC2\xB7 Guitarra");
    plan = planTransfer(e->state(), *source, ch(2), TransferMode::Append); // ch2 tiene dos
    CHECK(plan.allowed());
    CHECK(plan.needsChoice);
    CHECK(plan.usedAfter == 7);

    CHECK(planTransfer(e->state(), *source, ch(1), TransferMode::Append).block == TransferBlock::SameChannel);
    CHECK(planTransfer(e->state(), *source, ch(99), TransferMode::Append).block == TransferBlock::NotFound);
    CHECK(planTransfer(e->state(), TransferSource{}, ch(4), TransferMode::Append).block == TransferBlock::Empty);

    auto st = e->state();
    st.showMode = true;
    plan = planTransfer(st, *source, ch(4), TransferMode::Append);
    CHECK(plan.block == TransferBlock::ShowMode);
    CHECK(plan.blockReason.rfind("No permitido", 0) == 0);

    // Cupo de los limites de referencia: 5 plugins; la sesion de prueba ya trae 5.
    auto free = makeEngine(kReferenceLimits);
    plan = planTransfer(free->state(), *chainSource(free->state(), ch(1)), ch(4), TransferMode::Append);
    CHECK(plan.block == TransferBlock::Limit);
    // Reemplazar libera los plugins del destino: ch2 tiene 2 y llegan 2.
    plan = planTransfer(free->state(), *chainSource(free->state(), ch(1)), ch(2), TransferMode::Replace);
    CHECK(plan.allowed());
    CHECK(plan.usedAfter == 5);
    CHECK(planTransfer(free->state(), *chainSource(free->state(), ch(1)), ch(2), TransferMode::Append).block ==
          TransferBlock::Limit);

    // Presupuesto: avisa pero no bloquea.
    st = e->state();
    st.latencyBudgetMs = 3.0f;
    for (auto& c : st.channels)
        for (auto& s : c.slots)
            s.latencyMs = 2.0f;
    const auto heavy = *chainSource(st, ch(1)); // 4 ms
    plan = planTransfer(st, heavy, ch(4), TransferMode::Append);
    CHECK(plan.allowed());
    CHECK(plan.exceedsBudget);
    CHECK(plan.budgetWarning == "Superar\xC3\xA1 el presupuesto de 3,0 ms: 4,0 ms");
    plan = planTransfer(st, TransferSource{1, 1.0, ChannelId{}}, ch(4), TransferMode::Append);
    CHECK_FALSE(plan.exceedsBudget);

    CHECK(transferSummary(3, 4.1, 48000.0) == "3 plugins \xC2\xB7 4,1 ms a 48 kHz");
    CHECK(transferSummary(1, 0.7, 44100.0) == "1 plugin \xC2\xB7 0,7 ms a 44,1 kHz");
    CHECK(transferSummary(2, -1.0, 48000.0) == "2 plugins");
}

TEST_CASE("ws083 transfer: un canal con routing libre o fuera de la edicion no admite la copia", "[ws083][logic][copy]")
{
    auto session = makeSession();
    makeParallel(session.channels[1]); // ch2 en paralelo
    MockEngine e(std::move(session), EditionLimits::unlimited());
    const auto source = *chainSource(e.state(), ch(1));
    CHECK(planTransfer(e.state(), source, ch(2), TransferMode::Append).block == TransferBlock::NotLinear);
    CHECK(planTransfer(e.state(), source, ch(4), TransferMode::Append).allowed());
    CHECK(transferTargets(e.state(), ch(1)) == std::vector<ChannelId>{ch(2), ch(3), ch(4)});
}

// ---------------------------------------------------------------------------------------------------------------------
// Copiar la cadena plugin a plugin
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws083 copy: ChainCopyJob copia la cadena entera en orden al final del destino", "[ws083][logic][copy]")
{
    auto e = makeEngine();
    const auto sources = std::vector<PluginId>{pl(1), pl(2)};
    ChainCopyJob job(sources, ch(2), e->state()); // ch2 ya tiene Comp bajo y EQ bajo
    CHECK(job.step(*e, 0) == ChainCopyJob::Phase::Done);
    CHECK(job.copied() == 2);
    CHECK(labelsOf(e->state(), ch(2)) ==
          std::vector<std::string>{"Comp bajo", "EQ bajo", "EQ voz", "Comp voz"});        // orden de origen, al final
    CHECK(labelsOf(e->state(), ch(1)) == std::vector<std::string>{"EQ voz", "Comp voz"}); // el origen no cambia
    // El deshacer de una entrada ve exactamente los nuevos.
    RackUndo undo;
    undo.kind = UndoKind::CopyChain;
    undo.channel = ch(2);
    undo.before = job.before();
    undo.count = 2;
    const auto plan = planUndo(e->state(), undo);
    REQUIRE(plan.possible);
    CHECK(plan.plugins.size() == 2);
    CHECK(undoLabel(undo) == "Deshacer: copiar la cadena (2 plugins)");
    for (const auto id : plan.plugins)
        REQUIRE(e->removePlugin(id) == CommandResult::Ok);
    CHECK(labelsOf(e->state(), ch(2)) == std::vector<std::string>{"Comp bajo", "EQ bajo"});
}

TEST_CASE("ws083 copy: el deshacer de la cadena no vale si el canal cambio desde entonces", "[ws083][logic][copy]")
{
    auto e = makeEngine();
    ChainCopyJob job({pl(1), pl(2)}, ch(4), e->state());
    REQUIRE(job.step(*e, 0) == ChainCopyJob::Phase::Done);
    RackUndo undo;
    undo.kind = UndoKind::CopyChain;
    undo.channel = ch(4);
    undo.before = job.before();
    undo.count = 2;
    REQUIRE(e->addPlugin(ch(4), "Otro") == CommandResult::Ok); // alguien anade algo despues
    const auto plan = planUndo(e->state(), undo);
    CHECK_FALSE(plan.possible);
    CHECK(plan.reason == "No se puede deshacer: el rack cambi\xC3\xB3 desde entonces");
    e->setShowMode(true);
    CHECK_FALSE(planUndo(e->state(), undo).possible);
}

TEST_CASE("ws083 copy: si el cupo se agota a mitad de la cadena el trabajo falla y dice cuantos entraron",
          "[ws083][logic][copy]")
{
    auto limits = EditionLimits::unlimited();
    limits.pluginInstances = 6; // la sesion trae 5: cabe uno mas
    auto e = makeEngine(limits);
    ChainCopyJob job({pl(1), pl(2)}, ch(4), e->state());
    CHECK(job.step(*e, 0) == ChainCopyJob::Phase::Failed);
    CHECK(job.failure() == CommandResult::LimitReached);
    CHECK(job.copied() == 1);
}

TEST_CASE(
    "ws083 copy: una cadena vacia termina al instante y un destino ausente o el modo SHOW hacen fallar el trabajo",
    "[ws083][logic][copy]")
{
    auto e = makeEngine();
    ChainCopyJob empty({}, ch(4), e->state());
    CHECK(empty.phase() == ChainCopyJob::Phase::Done);
    CHECK(empty.step(*e, 0) == ChainCopyJob::Phase::Done);

    ChainCopyJob missing({pl(1)}, ch(99), e->state());
    CHECK(missing.step(*e, 0) == ChainCopyJob::Phase::Failed);
    CHECK(missing.failure() == CommandResult::NotFound);

    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    ChainCopyJob locked({pl(1)}, ch(4), e->state());
    CHECK(locked.step(*e, 0) == ChainCopyJob::Phase::Failed);
    CHECK(locked.failure() == CommandResult::Locked);
    CHECK(labelsOf(e->state(), ch(4)).empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Plantillas
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws083 templates: nombres validos y unicos, archivo seguro y nombre sugerido", "[ws083][logic][template]")
{
    TemplateStore store; // en memoria
    CHECK(store.checkName("") == TemplateResult::Empty);
    CHECK(store.checkName(std::string(61, 'x')) == TemplateResult::TooLong);
    CHECK(store.checkName("Voz") == TemplateResult::Ok);
    TemplateInfo info;
    info.name = "Voz";
    info.file = "Voz.RfxChain";
    REQUIRE(store.add(info) == TemplateResult::Ok);
    CHECK(store.checkName("voz") == TemplateResult::Duplicate);
    CHECK(store.checkName("Voz", "Voz") == TemplateResult::Ok); // renombrar a si misma
    CHECK(store.suggestName("Voz", "2026-11-06") == "Voz \xC2\xB7 2026-11-06");
    info.name = "Voz \xC2\xB7 2026-11-06";
    info.file = "x.RfxChain";
    REQUIRE(store.add(info) == TemplateResult::Ok);
    CHECK(store.suggestName("Voz", "2026-11-06") == "Voz \xC2\xB7 2026-11-06 (2)");
    CHECK(store.suggestName("", "2026-11-06") == "Canal \xC2\xB7 2026-11-06");

    CHECK(store.freeFileName("Mi: cadena/1?") == "Mi_ cadena_1_.RfxChain");
    CHECK(store.freeFileName("CON") == "plantilla CON.RfxChain");
    CHECK(store.freeFileName("fin.") == "fin.RfxChain");
    CHECK(store.freeFileName("Voz") == "Voz (2).RfxChain"); // "Voz.RfxChain" ya lo usa una plantilla
}

TEST_CASE("ws083 templates: el indice y los archivos se guardan, se leen, se renombran y se quitan",
          "[ws083][logic][template]")
{
    TempDir dir;
    TemplateInfo info;
    info.name = "Voz principal";
    info.description = "Para el cantante";
    info.created = "2026-11-06 12:30";
    info.latencyMs = 4.1;
    info.sampleRate = 48000.0;
    info.plugins = {{key("u1"), "EQ voz", true}, {key("u2", PluginFormatId::Clap), "Comp voz", true}};
    {
        TemplateStore store(dir.path);
        REQUIRE(store.ensureFolder());
        info.file = store.freeFileName(info.name);
        CHECK(store.add(info) == TemplateResult::IoError); // el motor no escribio el archivo
        std::ofstream(store.fileOf(info)) << "<FXCHAIN\n>\n";
        REQUIRE(store.add(info) == TemplateResult::Ok);
    }
    REQUIRE(fs::exists(dir.path / "templates.json"));
    TemplateStore back(dir.path);
    REQUIRE(back.load());
    REQUIRE(back.templates().size() == 1);
    const auto* found = back.find("VOZ PRINCIPAL");
    REQUIRE(found != nullptr);
    CHECK(found->description == "Para el cantante");
    CHECK(found->plugins.size() == 2);
    CHECK(found->plugins[1].key == key("u2", PluginFormatId::Clap));
    CHECK(found->latencyMs == 4.1);
    CHECK(back.pathOf(*found).find("templates/Voz principal.RfxChain") != std::string::npos);

    CHECK(back.rename("Voz principal", "Voz 2") == TemplateResult::Ok);
    CHECK(back.rename("Voz 2", "Voz 2") == TemplateResult::NoChange);
    CHECK(back.rename("nada", "x") == TemplateResult::NotFound);
    CHECK(back.setDescription("Voz 2", "Otra") == TemplateResult::Ok);
    CHECK(fs::exists(back.fileOf(*back.find("Voz 2")))); // renombrar no mueve el archivo
    TemplateStore again(dir.path);
    REQUIRE(again.load());
    CHECK(again.find("Voz 2") != nullptr);
    CHECK(again.find("Voz 2")->description == "Otra");

    const auto file = again.fileOf(*again.find("Voz 2"));
    CHECK(again.remove("Voz 2") == TemplateResult::Ok);
    CHECK_FALSE(fs::exists(file));
    CHECK(again.remove("Voz 2") == TemplateResult::NotFound);
}

TEST_CASE("ws083 templates: importar un .RfxChain lo copia, lista sus plugins y rechaza lo que no lo es",
          "[ws083][logic][template]")
{
    TempDir dir;
    TempDir outside;
    const auto rfx = outside.path / "externa.RfxChain";
    {
        std::ofstream out(rfx);
        out << "<FXCHAIN\n  <VST \"VST3: Pro-Q 3 (FabFilter)\" \"FabFilter Pro-Q 3.vst3\" 0 \"\" 1234<AAAA>\n  >\n"
               "  <CLAP \"CLAP: Surge XT (Surge Synth Team)\" x\n  >\n>\n";
    }
    CHECK(pluginNamesInRfxChain(slurp(rfx)) ==
          std::vector<std::string>{"VST3: Pro-Q 3 (FabFilter)", "CLAP: Surge XT (Surge Synth Team)"});

    TemplateStore store(dir.path);
    std::string name;
    REQUIRE(store.importFile(rfx, {}, "2026-11-06 12:00", &name) == TemplateResult::Ok);
    CHECK(name == "externa");
    const auto* info = store.find("externa");
    REQUIRE(info != nullptr);
    CHECK(info->plugins.size() == 2);
    CHECK_FALSE(info->plugins[0].known); // sin formato ni uid: no se puede comprobar contra el catalogo
    CHECK(fs::exists(store.fileOf(*info)));
    CHECK(store.importFile(rfx, {}, "x") == TemplateResult::Duplicate);

    const auto notChain = outside.path / "texto.txt";
    std::ofstream(notChain) << "esto no es una cadena";
    CHECK(store.importFile(notChain, "Otra", "x") == TemplateResult::NotAChain);
    CHECK(store.importFile(outside.path / "no-existe.RfxChain", {}, "x") == TemplateResult::NotFound);
}

TEST_CASE("ws083 templates: los plugins ausentes del catalogo se listan y las importadas no se comprueban",
          "[ws083][logic][template]")
{
    TemplateInfo info;
    info.name = "T";
    info.plugins = {{key("a"), "Alfa", true}, {key("z"), "Zeta", true}, {PluginKey{}, "Externo", false}};
    const std::vector<PluginDescription> catalog = {describe("Alfa", "a")};
    CHECK(missingTemplatePlugins(info, catalog) == std::vector<std::string>{"Zeta"});
    const auto source = templateSource(info);
    CHECK(source.pluginCount == 3);
    CHECK_FALSE(source.channel.isValid());
}

// ---------------------------------------------------------------------------------------------------------------------
// Motor simulado: exportar e importar
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws083 mock: exportar e importar una cadena la reproduce en orden y avisa de lo ausente",
          "[ws083][logic][template][mock]")
{
    TempDir dir;
    auto e = makeEngine();
    const auto path = (dir.path / "voz.RfxChain").generic_string();
    REQUIRE(e->exportChain(ch(1), path, true) == CommandResult::Ok);
    CHECK(e->chainTransfer().ok);
    CHECK(e->chainTransfer().kind == ChainTransferResult::Kind::Export);
    CHECK(e->chainTransfer().count == 2);
    CHECK(fs::exists(path));

    const auto seq = e->chainTransfer().seq;
    REQUIRE(e->importChain(ch(4), path) == CommandResult::Ok);
    CHECK(e->chainTransfer().seq == seq + 1);
    CHECK(e->chainTransfer().ok);
    CHECK(e->chainTransfer().count == 2);
    CHECK(labelsOf(e->state(), ch(4)) == std::vector<std::string>{"EQ voz", "Comp voz"});
    CHECK(e->chainTransfer().missing.size() == 2); // el mock no tiene catalogo: todo queda como ausente

    CHECK(e->exportChain(ch(99), path, true) == CommandResult::NotFound);
    CHECK(e->exportChain(ch(1), "", true) == CommandResult::Invalid);
    REQUIRE(e->importChain(ch(4), (dir.path / "no-existe.RfxChain").generic_string()) == CommandResult::Ok);
    CHECK_FALSE(e->chainTransfer().ok);
    CHECK(e->chainTransfer().errorCode == "session.io");

    REQUIRE(e->setShowMode(true) == CommandResult::Ok);
    CHECK(e->importChain(ch(4), path) == CommandResult::Locked);   // importar carga plugins
    CHECK(e->exportChain(ch(1), path, true) == CommandResult::Ok); // exportar sólo lee
}

TEST_CASE("ws083 mock: los plugins ausentes no consumen cupo al importar (como en el motor)",
          "[ws083][logic][template][mock]")
{
    TempDir dir;
    auto big = makeEngine();
    const auto path = (dir.path / "voz.RfxChain").generic_string();
    REQUIRE(big->exportChain(ch(1), path, false) == CommandResult::Ok);
    auto free = makeEngine(kReferenceLimits); // 5 de 5
    REQUIRE(free->importChain(ch(4), path) == CommandResult::Ok);
    CHECK(free->chainTransfer().ok);
    CHECK(free->chainTransfer().missing.size() == 2);
    const auto* view = viewOf(free->state(), ch(4));
    REQUIRE(view != nullptr);
    REQUIRE(view->slots.size() == 2);
    CHECK(view->slots[0].missing); // quedan como huecos sin binario
    CHECK(view->slots[1].missing);
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-102: recorte por palabra (medida simulada: 8 px por byte, el «…» cuenta 3 bytes)
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
float eightPerByte(const std::string& s)
{
    return static_cast<float>(s.size()) * 8.0f;
}
} // namespace

TEST_CASE("ws102 fitWords: recorta por palabra con puntos suspensivos y nunca parte una palabra",
          "[ws102][logic][text]")
{
    using namespace backlinedsp::ui;
    CHECK(fitWords("Voz principal", 200.0f, eightPerByte) == "Voz principal");
    // 'Voz' + '…' = 6 bytes = 48 px; 'Voz principal' no cabe en 100 px.
    CHECK(fitWords("Voz principal", 100.0f, eightPerByte) == "Voz\xE2\x80\xA6");
    CHECK(fitWords("Compresor de bus principal", 150.0f, eightPerByte) == "Compresor de\xE2\x80\xA6");
    // Ni la primera palabra cabe: vacío, sin partirla.
    CHECK(fitWords("Sobrecompresion", 40.0f, eightPerByte).empty());
}

TEST_CASE("ws102 fitTitleWithName: el nombre pierde palabras y, si ninguna cabe, se usa el titulo sin nombre",
          "[ws102][logic][text]")
{
    using namespace backlinedsp::ui;
    const std::string prefix = "Copiar la cadena de ";
    const std::string suffix = " a\xE2\x80\xA6";
    const std::string name = "1 \xC2\xB7 Voz principal";
    CHECK(fitTitleWithName(prefix, name, suffix, "Copiar la cadena a\xE2\x80\xA6", 1000.0f, eightPerByte) ==
          prefix + name + suffix);
    const auto cut = fitTitleWithName(prefix, name, suffix, "Copiar", 20 * 8 + 8 * 8 + 8 * 8, eightPerByte);
    CHECK(cut.rfind(prefix, 0) == 0);
    CHECK(cut.find("Voz pr") == std::string::npos); // ni «Voz pri…» ni «Voz prin…»
    CHECK(fitTitleWithName(prefix, "Sobrecompresion", suffix, "Copiar", 190.0f, eightPerByte) == "Copiar");
}

TEST_CASE("ws102 fitTemplateRow: la fecha conserva su sitio y se recorta antes el resumen", "[ws102][logic][text]")
{
    using namespace backlinedsp::ui;
    const std::string summary = "2 plugins \xC2\xB7 3.2 ms a 48 kHz";
    const std::string date = "2026-11-06";
    const auto wide = fitTemplateRow("Voz base", summary, date, 2000.0f, eightPerByte);
    CHECK(wide == "Voz base  \xC2\xB7  " + summary + "  \xC2\xB7  " + date);
    const auto narrow = fitTemplateRow("Voz base", summary, date, 240.0f, eightPerByte);
    CHECK(narrow.size() >= date.size());
    CHECK(narrow.substr(narrow.size() - date.size()) == date); // la fecha entera, siempre
    CHECK(narrow.find("kHz") == std::string::npos);            // lo primero que se pierde es el resumen
    CHECK(eightPerByte(narrow) <= 240.0f);
    // Con un nombre largo se recorta el nombre por palabra y la fecha sigue entera.
    const auto longName =
        fitTemplateRow("Plantilla de voz principal del cantante", summary, date, 240.0f, eightPerByte);
    CHECK(longName.substr(longName.size() - date.size()) == date);
    CHECK(longName.find("\xE2\x80\xA6") != std::string::npos);
    CHECK(eightPerByte(longName) <= 240.0f);
}
