// WS-083: colecciones en la biblioteca, copiar la cadena de un canal y plantillas de canal, con widgets JUCE sin
// ventana dentro de AppShell sobre el motor simulado (MockEngine). El selector de archivo y "Mostrar en el explorador"
// se sustituyen por funciones inyectadas: no se abre ningún diálogo ni ventana del sistema. Sin entrada simulada: las
// pulsaciones llaman a los mismos manejadores que un toque. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "Ws087Support.h"
#include "backlinedsp/ui/AppShell.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>

using namespace chain_test;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    AppShell shell;
    juce::uint32 now = 1000;

    static AppShellOptions options(Density density)
    {
        AppShellOptions o;
        o.density = density;
        o.animate = false;
        o.autoRefresh = false;
        return o;
    }

    explicit Rig(Density density = Density::Normal, EditionLimits limits = EditionLimits::unlimited(), int w = 1366,
                 int h = 820)
        : engine(makeEngine(limits)), shell(*engine, options(density))
    {
        shell.setSize(w, h);
        shell.rack().setPluginLibrary(engine.get(), tmp.path / "datos");
        shell.refresh(now);
    }

    void tick()
    {
        now += 100;
        shell.refresh(now);
    }
    RackView& rack()
    {
        return shell.rack();
    }
    LibraryPrefs& prefs()
    {
        return *rack().libraryPrefs();
    }
    TemplateStore& store()
    {
        return *rack().templateStore();
    }
    PluginLibraryView& library()
    {
        rack().showPlugins(true);
        auto* view = rack().pluginsView();
        REQUIRE(view != nullptr);
        view->refresh();
        return *view;
    }
    std::vector<std::string> labels(std::uint32_t channel) const
    {
        std::vector<std::string> out;
        if (const auto* c = viewOf(engine->state(), ch(channel)))
            for (const auto& s : c->slots)
                out.push_back(s.label);
        return out;
    }
    /// Lo último que produjo el Rack para el usuario (WS-253 a: se haya mostrado en la línea de motivo o no).
    std::string status()
    {
        return alertsprobe::rackNotices(rack()).lastAny();
    }
    /// ¿Salió en la línea de motivo? (true = motivo / aviso; false = confirmación descartada)
    bool statusShown()
    {
        return alertsprobe::rackNotices(rack()).lastWasShown();
    }
    std::vector<std::string> panelIds()
    {
        std::vector<std::string> ids;
        if (rack().channelMenuPanel() != nullptr)
            for (const auto& e : rack().channelMenuPanel()->entries())
                if (!e.separator)
                    ids.push_back(e.id);
        return ids;
    }
    /// Guarda la cadena de un canal como plantilla (por el panel de nombre).
    void saveTemplate(std::uint32_t channel, const std::string& name, const std::string& description = {})
    {
        REQUIRE(rack().runAction("tplopen:ch" + juce::String(static_cast<int>(channel))) == "ok");
        REQUIRE(rack().templateEntryPanel() != nullptr);
        rack().templateEntryPanel()->setName(juce::String::fromUTF8(name.c_str()));
        rack().templateEntryPanel()->setDescription(juce::String::fromUTF8(description.c_str()));
        REQUIRE(rack().templateEntryPanel()->submit());
    }
};

bool anyEntryContains(ChainChoicePanel* panel, const std::string& text)
{
    if (panel == nullptr)
        return false;
    return std::any_of(panel->entries().begin(), panel->entries().end(),
                       [&](const ChoiceEntry& e) { return e.text.find(text) != std::string::npos; });
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Colecciones en el cajón
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws083 widgets: el chip Coleccion filtra la lista y Gestionar abre los Ajustes",
                 "[ws083][widgets][collections]")
{
    Rig rig;
    auto& lib = rig.library();
    std::string voz;
    REQUIRE(rig.prefs().createCollection("Voz", &voz) == CollectionResult::Ok);
    for (int i = 0; i < 3; ++i)
        rig.prefs().addToCollection(voz, keyOf(lib.rowPlugin(i)->ref), lib.rowPlugin(i)->ref.name);
    const int total = lib.rowCount();
    lib.refresh(); // el cajón nota el cambio hecho desde fuera
    REQUIRE(total > 3);

    CHECK(lib.collectionButton().text().toStdString() == "Colecci\xC3\xB3n \xE2\x96\xBE");
    CHECK(lib.collectionButton().getHeight() >= 44);
    CHECK(lib.collectionButton().isVisible());
    lib.collectionButton().onClick();
    REQUIRE(lib.collectionPanelOpen());
    CHECK(anyEntryContains(const_cast<ChainChoicePanel*>(lib.collectionPanel()), "Voz (3)"));

    bool manage = false;
    lib.onCollectionsRequested = [&] { manage = true; };
    REQUIRE(lib.chooseCollectionEntry("col:" + voz));
    CHECK_FALSE(lib.collectionPanelOpen());
    CHECK(lib.rowCount() == 3);
    CHECK(lib.filter().collection == voz);
    CHECK(lib.collectionButton().isSelected());
    CHECK(lib.collectionButton().text().toStdString() == "Voz \xE2\x96\xBE");

    lib.collectionButton().onClick();
    REQUIRE(lib.chooseCollectionEntry("col:" + voz)); // tocar la activa la quita
    CHECK(lib.rowCount() == total);
    CHECK_FALSE(lib.collectionButton().isSelected());

    lib.collectionButton().onClick();
    REQUIRE(lib.chooseCollectionEntry("col-manage"));
    CHECK(manage);
    CHECK_FALSE(lib.chooseCollectionEntry("col-manage")); // el panel ya se cerro
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: Coleccion... en la vista previa crea, anade y quita el plugin",
                 "[ws083][widgets][collections]")
{
    Rig rig;
    auto& lib = rig.library();
    lib.selectRow(0);
    const auto key = keyOf(lib.rowPlugin(0)->ref);
    REQUIRE(lib.previewCollectionButton().isVisible());
    CHECK(lib.previewCollectionButton().getHeight() >= 44);
    CHECK(lib.previewCollectionButton().text().toStdString().find("Colecci") == 0);

    lib.openCollectionPicker();
    REQUIRE(lib.collectionPanelOpen());
    REQUIRE(lib.chooseCollectionEntry("pick-new"));
    REQUIRE(lib.entryPanel().isOpen());
    lib.entryPanel().setName("");
    CHECK_FALSE(lib.entryPanel().submit()); // sin nombre no se crea
    CHECK(lib.entryPanel().error().isNotEmpty());
    lib.entryPanel().setName("Guitarra");
    CHECK(lib.entryPanel().submit());
    CHECK_FALSE(lib.entryPanel().isOpen());
    REQUIRE(rig.prefs().collections().size() == 1);
    const auto id = rig.prefs().collections()[0].id;
    CHECK(rig.prefs().inCollection(id, key)); // crear desde un plugin lo anade
    CHECK(lib.previewCollectionButton().text().toStdString().find("(1)") != std::string::npos);

    lib.openCollectionPicker();
    CHECK(anyEntryContains(const_cast<ChainChoicePanel*>(lib.collectionPanel()), "Quitar de \xC2\xABGuitarra\xC2\xBB"));
    REQUIRE(lib.chooseCollectionEntry("pick:" + id));
    CHECK_FALSE(rig.prefs().inCollection(id, key));
    lib.openCollectionPicker();
    CHECK(anyEntryContains(const_cast<ChainChoicePanel*>(lib.collectionPanel()), "A\xC3\xB1"
                                                                                 "adir a \xC2\xABGuitarra\xC2\xBB"));
    REQUIRE(lib.chooseCollectionEntry("pick:" + id));
    CHECK(rig.prefs().inCollection(id, key));

    // Persistente: lo que vería el próximo arranque.
    LibraryPrefs saved(rig.tmp.path / "datos");
    REQUIRE(saved.load());
    CHECK(saved.inCollection(id, key));
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: un plugin que ya no esta instalado se ve en gris y se puede quitar",
                 "[ws083][widgets][collections]")
{
    Rig rig;
    auto& lib = rig.library();
    std::string voz;
    REQUIRE(rig.prefs().createCollection("Voz", &voz) == CollectionResult::Ok);
    rig.prefs().addToCollection(voz, keyOf(lib.rowPlugin(0)->ref), lib.rowPlugin(0)->ref.name);
    rig.prefs().addToCollection(voz, PluginKey{PluginFormatId::Vst3, "desinstalado"}, "Plugin Viejo");
    lib.refresh();
    lib.selectCollection(voz);
    CHECK(lib.rowCount() == 1);
    REQUIRE(lib.missingRowCount() == 1);
    CHECK(lib.missingRow(0).name == "Plugin Viejo");
    CHECK(lib.emptyMessage().isEmpty()); // hay una fila real, no se muestra el aviso de vacio

    lib.removeMissingRow(0);
    CHECK(lib.missingRowCount() == 0);
    CHECK_FALSE(rig.prefs().inCollection(voz, PluginKey{PluginFormatId::Vst3, "desinstalado"}));
    CHECK(rig.prefs().findCollection(voz)->items.size() == 1);

    // Una coleccion quitada desde otro sitio deja de filtrar.
    REQUIRE(rig.prefs().removeCollection(voz));
    lib.refresh();
    CHECK(lib.filter().collection.empty());
    CHECK(lib.rowCount() > 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// Copiar la cadena a otro canal
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: el menu del canal ofrece copiar, guardar y aplicar, y dejan quitar como antes",
                 "[ws083][widgets][copy]")
{
    Rig rig;
    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    CHECK(rig.panelIds() ==
          std::vector<std::string>{"copy-chain", "save-template", "apply-template", "remove-channel"});
    for (const auto& e : rig.rack().channelMenuPanel()->entries())
        CHECK_FALSE(e.dimmed); // WS-197: ch1 ya no es fijo; ninguna entrada atenuada
    // Un canal sin plugins no tiene que copiar ni guardar.
    rig.rack().closeChannelMenu();
    REQUIRE(rig.rack().runAction("chmenu:ch4") == "ok");
    for (const auto& e : rig.rack().channelMenuPanel()->entries())
        if (e.id == "copy-chain" || e.id == "save-template")
            CHECK(e.dimmed);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: copiar la cadena a un canal vacio la copia en orden y se deshace de una vez",
                 "[ws083][widgets][copy]")
{
    Rig rig;
    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
    REQUIRE(rig.rack().channelMenuOpen());
    CHECK(rig.panelIds() == std::vector<std::string>{"copy-to:ch2", "copy-to:ch3", "copy-to:ch4"});
    CHECK(rig.rack().channelMenuPanel()->message().toStdString().find("2 plugins") == 0);

    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch4"));
    CHECK_FALSE(rig.rack().channelMenuOpen());
    CHECK(rig.labels(4) == std::vector<std::string>{"EQ voz", "Comp voz"});
    CHECK(rig.labels(1) == std::vector<std::string>{"EQ voz", "Comp voz"});
    CHECK(rig.status().find("Cadena copiada: 2 plugins a 4") == 0);
    CHECK_FALSE(rig.statusShown()); // una confirmación: ya no se muestra (WS-253 a)
    CHECK_FALSE(rig.rack().templateFlowActive());

    REQUIRE(rig.rack().hasUndo());
    CHECK(rig.rack().undoText() == "Deshacer: copiar la cadena (2 plugins)");
    CHECK(rig.rack().undoLastOperation());
    CHECK(rig.labels(4).empty()); // una sola entrada quita los dos
    CHECK_FALSE(rig.rack().hasUndo());
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: copiar a un canal con plugins pregunta Anadir al final o Reemplazar",
                 "[ws083][widgets][copy]")
{
    Rig rig;
    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch2"));
    REQUIRE(rig.rack().channelMenuOpen()); // el destino tiene plugins: espera la decision
    CHECK(rig.panelIds() == std::vector<std::string>{"mode-append", "mode-replace"});
    CHECK(rig.rack().channelMenuPanel()->message().toStdString().find("ya tiene 2 plugins") != std::string::npos);
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo"}); // aun nada ha cambiado

    // Cancelar deja todo como estaba y cierra el flujo.
    rig.rack().closeChannelMenu();
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo"});
    CHECK_FALSE(rig.rack().templateFlowActive());
    CHECK_FALSE(rig.rack().chooseChannelMenuEntry("mode-append"));

    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch2"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("mode-append"));
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo", "EQ voz", "Comp voz"});
    CHECK(rig.rack().hasUndo());
    CHECK(rig.rack().undoLastOperation());
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo"});

    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch2"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("mode-replace"));
    CHECK(rig.labels(2) == std::vector<std::string>{"EQ voz", "Comp voz"}); // los anteriores se quitaron
    CHECK(rig.status().find("reemplaz") != std::string::npos);
    CHECK_FALSE(rig.statusShown());    // una confirmación: ya no se muestra (WS-253 a)
    CHECK_FALSE(rig.rack().hasUndo()); // reemplazar no entra en la pila de deshacer
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: copiar respeta SHOW y el cupo de Free y lo explica",
                 "[ws083][widgets][copy]")
{
    {
        Rig rig(Density::Normal, kReferenceLimits); // 5 de 5 plugins
        REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
        // ch4 (vacio) no admite 2 mas; ch2 si en Reemplazar (2 por 2): la entrada se atenua sólo si ningun modo vale.
        bool ch4Dimmed = false, ch2Dimmed = true;
        for (const auto& e : rig.rack().channelMenuPanel()->entries())
        {
            if (e.id == "copy-to:ch4")
                ch4Dimmed = e.dimmed;
            if (e.id == "copy-to:ch2")
                ch2Dimmed = e.dimmed;
        }
        CHECK(ch4Dimmed);
        CHECK_FALSE(ch2Dimmed);
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch4"));
        CHECK_FALSE(rig.rack().channelMenuOpen());
        CHECK(rig.status().find("No permitido") == 0);
        CHECK(rig.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
        CHECK(rig.labels(4).empty());

        // En ch2 "Anadir al final" se atenua (pasaria del cupo) y Reemplazar si cabe.
        REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch2"));
        for (const auto& e : rig.rack().channelMenuPanel()->entries())
            CHECK(e.dimmed == (e.id == "mode-append"));
        REQUIRE(rig.rack().chooseChannelMenuEntry("mode-append")); // tocar la atenuada explica y no cambia nada
        CHECK(rig.rack().channelMenuOpen());
        CHECK(rig.status().find("No permitido") == 0);
        CHECK(rig.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
        CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo"});
    }
    {
        Rig rig;
        REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
        REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
        rig.tick();
        REQUIRE(rig.rack().channelMenuOpen());
        // Con SHOW activo las entradas siguen ahi pero copiar queda rechazado con el motivo.
        REQUIRE(rig.rack().chooseChannelMenuEntry("copy-to:ch4"));
        CHECK(rig.status().find("modo SHOW") != std::string::npos);
        CHECK(rig.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
        CHECK(rig.labels(4).empty());
        CHECK_FALSE(rig.rack().beginCopyChain(ch(1), ch(4)));
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Plantillas de canal
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: guardar como plantilla pide nombre unico, escribe el archivo y actualiza el indice",
                 "[ws083][widgets][template]")
{
    Rig rig;
    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("save-template"));
    CHECK_FALSE(rig.rack().channelMenuOpen());
    auto* entry = rig.rack().templateEntryPanel();
    REQUIRE(entry != nullptr);
    REQUIRE(entry->isOpen());
    CHECK(entry->name().toStdString().find("Voz \xC2\xB7 ") == 0); // sugerido: «<canal> · <fecha>»
    CHECK(entry->summary().toStdString().find("2 plugins") == 0);
    CHECK(entry->confirmButton().getHeight() >= 44);
    CHECK(entry->cancelButton().getHeight() >= 44);

    entry->setName("   ");
    CHECK_FALSE(entry->submit());
    CHECK(entry->error().toStdString() == "Escribe un nombre para la plantilla");
    entry->setName("Voz base");
    entry->setDescription("Para el cantante");
    REQUIRE(entry->submit());
    CHECK_FALSE(entry->isOpen());

    REQUIRE(rig.store().templates().size() == 1);
    const auto& info = rig.store().templates()[0];
    CHECK(info.name == "Voz base");
    CHECK(info.description == "Para el cantante");
    CHECK(info.plugins.size() == 2);
    CHECK(info.plugins[0].name == "EQ voz");
    CHECK(fs::exists(rig.store().fileOf(info)));
    CHECK(rig.status().find("Plantilla \xC2\xABVoz base\xC2\xBB guardada") == 0);
    // WS-253 (a): «Plantilla guardada» es una confirmación (no se muestra), salvo que traiga un aviso del motor («·
    // Aviso: …», p. ej. plugins sin estado): entonces algo no quedó guardado del todo y SÍ sale en la línea de motivo.
    CHECK(rig.statusShown() == (rig.status().find("Aviso: ") != std::string::npos));
    CHECK(fs::exists(rig.tmp.path / "datos" / "templates.json"));
    TemplateStore saved(rig.tmp.path / "datos");
    REQUIRE(saved.load());
    CHECK(saved.find("Voz base") != nullptr);

    // El nombre es unico: la segunda vez el panel se queda abierto con el motivo.
    REQUIRE(rig.rack().runAction("tplopen:ch2") == "ok");
    rig.rack().templateEntryPanel()->setName("voz BASE");
    CHECK_FALSE(rig.rack().templateEntryPanel()->submit());
    CHECK(rig.rack().templateEntryPanel()->isOpen());
    CHECK(rig.rack().templateEntryPanel()->error().toStdString() == "Ya existe una plantilla con ese nombre");
    rig.rack().templateEntryPanel()->cancel();
    CHECK(rig.store().templates().size() == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: aplicar una plantilla a un canal vacio la reproduce en orden y se deshace",
                 "[ws083][widgets][template]")
{
    Rig rig;
    rig.saveTemplate(1, "Voz base");
    REQUIRE(rig.rack().runAction("chmenu:ch4") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("apply-template"));
    CHECK(rig.panelIds() == std::vector<std::string>{"tpl:Voz base"});
    CHECK(anyEntryContains(rig.rack().channelMenuPanel(), "2 plugins"));
    REQUIRE(rig.rack().chooseChannelMenuEntry("tpl:Voz base"));
    CHECK_FALSE(rig.rack().channelMenuOpen());
    CHECK(rig.labels(4) == std::vector<std::string>{"EQ voz", "Comp voz"});
    CHECK(rig.status().find("Plantilla \xC2\xABVoz base\xC2\xBB aplicada a 4") == 0);
    // WS-253 (a): «Plantilla aplicada» es una confirmación, salvo que algo no quedara como en la plantilla (ausentes o
    // estado no aplicado): entonces sale en la línea de motivo.
    CHECK(rig.statusShown() == (rig.status().find("ausentes") != std::string::npos ||
                                rig.status().find("estado no aplicado") != std::string::npos));
    CHECK_FALSE(rig.rack().templateFlowActive());
    REQUIRE(rig.rack().hasUndo());
    CHECK(rig.rack().undoLastOperation());
    CHECK(rig.labels(4).empty());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: aplicar a un canal con plugins pregunta el modo y Reemplazar los quita antes",
                 "[ws083][widgets][template]")
{
    Rig rig;
    rig.saveTemplate(1, "Voz base");
    REQUIRE(rig.rack().beginApplyTemplate("Voz base", ch(2)));
    REQUIRE(rig.rack().channelMenuOpen());
    CHECK(rig.panelIds() == std::vector<std::string>{"mode-append", "mode-replace"});
    REQUIRE(rig.rack().chooseChannelMenuEntry("mode-append"));
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo", "EQ voz", "Comp voz"});
    CHECK(rig.rack().undoLastOperation());
    CHECK(rig.labels(2) == std::vector<std::string>{"Comp bajo", "EQ bajo"});

    REQUIRE(rig.rack().beginApplyTemplate("Voz base", ch(2)));
    REQUIRE(rig.rack().chooseChannelMenuEntry("mode-replace"));
    CHECK(rig.labels(2) == std::vector<std::string>{"EQ voz", "Comp voz"});
    CHECK_FALSE(rig.rack().hasUndo());
    CHECK_FALSE(rig.rack().beginApplyTemplate("No existe", ch(2)));
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: aplicar una plantilla en SHOW queda bloqueado",
                 "[ws083][widgets][template]")
{
    Rig rig;
    rig.saveTemplate(1, "Voz base");
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    REQUIRE(rig.rack().runAction("chmenu:ch4") == "ok");
    for (const auto& e : rig.rack().channelMenuPanel()->entries())
        if (e.id == "apply-template")
            CHECK(e.dimmed);
    CHECK(rig.rack().beginApplyTemplate("Voz base", ch(4))); // empieza y se rechaza con motivo
    CHECK(rig.status().find("modo SHOW") != std::string::npos);
    CHECK(rig.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
    CHECK(rig.labels(4).empty());
    // Guardar sí vale en SHOW: sólo lee.
    REQUIRE(rig.rack().runAction("tplopen:ch1") == "ok");
    rig.rack().templateEntryPanel()->setName("En directo");
    CHECK(rig.rack().templateEntryPanel()->submit());
    CHECK(rig.store().find("En directo") != nullptr);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: una plantilla con plugins ausentes avisa y deja aplicar todo o sin los ausentes",
                 "[ws083][widgets][template]")
{
    Rig rig;
    auto& lib = rig.library();
    const auto present = lib.rowPlugin(0)->ref;
    TemplateInfo info;
    info.name = "Con ausente";
    info.file = rig.store().freeFileName(info.name);
    info.created = "2026-11-06 12:00";
    info.plugins = {{keyOf(present), present.name, true},
                    {PluginKey{PluginFormatId::Vst3, "no-instalado"}, "Plugin Viejo", true}};
    // El archivo es una cadena valida de dos plugins (la que escribe el motor simulado).
    REQUIRE(rig.store().ensureFolder());
    REQUIRE(rig.engine->exportChain(ch(1), rig.store().pathOf(info), false) == CommandResult::Ok);
    REQUIRE(rig.store().add(info) == TemplateResult::Ok);
    CHECK(missingTemplatePlugins(info, rig.engine->catalog()) == std::vector<std::string>{"Plugin Viejo"});

    REQUIRE(rig.rack().beginApplyTemplate("Con ausente", ch(4)));
    REQUIRE(rig.rack().channelMenuOpen());
    CHECK(rig.panelIds() == std::vector<std::string>{"missing-skip", "missing-all"});
    CHECK(rig.rack().channelMenuPanel()->message().toStdString().find("Plugin Viejo") != std::string::npos);
    CHECK(rig.labels(4).empty());

    REQUIRE(rig.rack().chooseChannelMenuEntry("missing-all"));
    CHECK(rig.labels(4).size() == 2); // todo, con los ausentes como huecos
    CHECK(rig.status().find("ausentes") != std::string::npos);
    CHECK(rig.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
    REQUIRE(rig.rack().undoLastOperation());

    REQUIRE(rig.rack().beginApplyTemplate("Con ausente", ch(4)));
    REQUIRE(rig.rack().chooseChannelMenuEntry("missing-skip"));
    rig.tick();
    // Sin los ausentes: los huecos que quedaron sin binario se quitan (el motor simulado no tiene catalogo, asi que
    // todos lo estan).
    for (const auto& c : rig.engine->state().channels)
        if (c.id == ch(4))
            for (const auto& s : c.slots)
                CHECK_FALSE(s.missing);
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: el segmento Plantillas del cajon lista tarjetas y aplica con Aplicar a",
                 "[ws083][widgets][template]")
{
    Rig rig;
    auto& lib = rig.library();
    CHECK(lib.templatesTabButton().text().toStdString() == "Plantillas (0)");
    lib.showTab(PluginLibraryView::Tab::Templates);
    CHECK(lib.templateRowCount() == 0);
    CHECK(lib.emptyMessage().toStdString().find("Aún no hay plantillas") == 0);

    rig.saveTemplate(1, "Voz base", "Para el cantante");
    rig.saveTemplate(2, "Bajo limpio");
    CHECK(lib.templatesTabButton().text().toStdString() == "Plantillas (2)");
    REQUIRE(lib.templateRowCount() == 2);
    CHECK(lib.templateRow(0)->name == "Voz base");
    REQUIRE(lib.templateApplyButtonCount(0) == 4); // un boton por canal
    CHECK(lib.templateApplyButton(0, 0)->text().toStdString() == "1 \xC2\xB7 Voz");
    for (int i = 0; i < lib.templateApplyButtonCount(0); ++i)
        CHECK(lib.templateApplyButton(0, i)->getHeight() >= 44);

    lib.setQuery("bajo");
    CHECK(lib.templateRowCount() == 1);
    CHECK(lib.templateRow(0)->name == "Bajo limpio");
    lib.setQuery({});
    REQUIRE(lib.templateRowCount() == 2);

    // «Aplicar a: 4 · Guitarra» sobre el canal vacio.
    lib.templateApplyButton(0, 3)->onClick();
    rig.tick();
    CHECK(rig.labels(4) == std::vector<std::string>{"EQ voz", "Comp voz"});

    // Otras pestañas siguen funcionando y no dejan botones colgados.
    lib.showTab(PluginLibraryView::Tab::Plugins);
    CHECK(lib.templateRowCount() == 0);
    CHECK(lib.rowCount() > 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Ajustes › Plugins
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: Ajustes lista las colecciones y deja crear, renombrar y quitar con confirmacion",
                 "[ws083][widgets][settings]")
{
    Rig rig;
    rig.shell.openSettings(SettingsSection::Plugins);
    rig.tick();
    auto& settings = rig.shell.settings();
    REQUIRE(settings.newCollectionButton() != nullptr);
    CHECK(settings.newCollectionButton()->getHeight() >= 44);
    bool notified = false;
    settings.onLibraryChanged = [&] { notified = true; };

    settings.newCollectionButton()->onClick(); // abre el panel de nombre
    REQUIRE(settings.entryPanel().isOpen());
    settings.entryPanel().setName("Voz");
    REQUIRE(settings.entryPanel().submit());
    rig.tick();
    CHECK(notified);
    REQUIRE(rig.prefs().collections().size() == 1);
    const auto id = rig.prefs().collections()[0].id;
    rig.prefs().addToCollection(id, PluginKey{PluginFormatId::Vst3, "u1"}, "EQ uno");
    rig.prefs().addToCollection(id, PluginKey{PluginFormatId::Vst3, "u2"}, "Comp dos");
    rig.tick();
    REQUIRE(settings.renameCollectionButton(0) != nullptr);
    REQUIRE(settings.removeCollectionItemButton(1) != nullptr);

    // Crear con un nombre repetido se rechaza en el panel.
    settings.newCollectionButton()->onClick();
    settings.entryPanel().setName("voz");
    CHECK_FALSE(settings.entryPanel().submit());
    CHECK(settings.entryPanel().error().toStdString() == "Ya existe una colecci\xC3\xB3n con ese nombre");
    settings.entryPanel().cancel();

    settings.renameCollectionButton(0)->onClick();
    REQUIRE(settings.entryPanel().isOpen());
    CHECK(settings.entryPanel().name().toStdString() == "Voz");
    settings.entryPanel().setName("Cantante");
    REQUIRE(settings.entryPanel().submit());
    CHECK(rig.prefs().findCollection(id)->name == "Cantante");

    // Quitar un plugin de la lista.
    settings.removeCollectionItemButton(0)->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(rig.prefs().findCollection(id)->items.size() == 1);

    // Quitar la coleccion pide un segundo toque.
    settings.removeCollectionButton(0)->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(rig.prefs().collections().size() == 1);
    REQUIRE(settings.removeCollectionButton(0) != nullptr);
    CHECK(settings.removeCollectionButton(0)->text().toStdString() == "\xC2\xBFQuitar?");
    settings.removeCollectionButton(0)->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(rig.prefs().collections().empty());
    CHECK(settings.libraryMessage().find("Colecci\xC3\xB3n quitada") == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws083 widgets: Ajustes gestiona las plantillas: renombrar, quitar, importar y mostrar la carpeta",
                 "[ws083][widgets][settings][template]")
{
    Rig rig;
    rig.saveTemplate(1, "Voz base");
    rig.shell.openSettings(SettingsSection::Plugins);
    rig.tick();
    auto& settings = rig.shell.settings();
    REQUIRE(settings.renameTemplateButton(0) != nullptr);
    REQUIRE(settings.removeTemplateButton(0) != nullptr);
    REQUIRE(settings.importTemplateButton() != nullptr);
    REQUIRE(settings.revealTemplatesButton() != nullptr);
    for (auto* b : {settings.renameTemplateButton(0), settings.removeTemplateButton(0), settings.importTemplateButton(),
                    settings.revealTemplatesButton()})
        CHECK(b->getHeight() >= 44);

    // Mostrar en el explorador: sólo por la funcion inyectada, con la carpeta de plantillas.
    std::string revealed;
    settings.onRevealFolder = [&](const std::string& folder) { revealed = folder; };
    settings.revealTemplatesButton()->onClick();
    CHECK(revealed.size() > 0);
    CHECK(revealed.find("templates") != std::string::npos);

    // Importar un .RfxChain de fuera: se copia a la carpeta y aparece en la lista.
    ws087::TempDir outside;
    const auto rfx = outside.path / "externa.RfxChain";
    {
        std::ofstream out(rfx);
        out << "<FXCHAIN\n  <VST \"VST3: Pro-Q 3 (FabFilter)\" \"Pro-Q 3.vst3\" 0 \"\" 1234<AAAA>\n  >\n>\n";
    }
    int pickerCalls = 0;
    settings.onPickRfxFile = [&](std::function<void(const std::string&)> chosen)
    {
        ++pickerCalls;
        chosen(rfx.generic_string());
    };
    settings.importTemplateButton()->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(pickerCalls == 1);
    REQUIRE(rig.store().find("externa") != nullptr);
    CHECK(fs::exists(rig.store().fileOf(*rig.store().find("externa"))));
    CHECK(settings.libraryMessage().find("Plantilla importada: externa") == 0);

    // Renombrar.
    settings.renameTemplateButton(0)->onClick();
    REQUIRE(settings.entryPanel().isOpen());
    settings.entryPanel().setName("Voz principal");
    REQUIRE(settings.entryPanel().submit());
    CHECK(rig.store().find("Voz principal") != nullptr);
    CHECK(rig.store().find("Voz base") == nullptr);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50); // la lista se reconstruye con el nombre nuevo
    rig.tick();

    // Quitar con segundo toque; el archivo se borra.
    const auto file = rig.store().fileOf(*rig.store().find("Voz principal"));
    settings.removeTemplateButton(0)->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(rig.store().find("Voz principal") != nullptr);
    CHECK(fs::exists(file));
    settings.removeTemplateButton(0)->onClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    rig.tick();
    CHECK(rig.store().find("Voz principal") == nullptr);
    CHECK_FALSE(fs::exists(file));

    // En SHOW todo queda en sólo lectura: ni importar ni mostrar la carpeta.
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.tick();
    CHECK_FALSE(settings.importTemplateButton()->isEnabled());
    CHECK_FALSE(settings.revealTemplatesButton()->isEnabled());
    CHECK(settings.importTemplate(rfx.generic_string()) == TemplateResult::NotFound);
    revealed.clear();
    settings.revealTemplates();
    CHECK(revealed.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws083 widgets: en Tactil los botones nuevos miden al menos 56 px",
                 "[ws083][widgets][touch]")
{
    Rig rig(Density::Touch, EditionLimits::unlimited(), 1366, 900);
    rig.saveTemplate(1, "Voz base");
    auto& lib = rig.library();
    lib.showTab(PluginLibraryView::Tab::Templates);
    REQUIRE(lib.templateApplyButtonCount(0) > 0);
    for (int i = 0; i < lib.templateApplyButtonCount(0); ++i)
        CHECK(lib.templateApplyButton(0, i)->getHeight() >= 56);
    CHECK(lib.collectionButton().getHeight() >= 56);
    CHECK(lib.templatesTabButton().getHeight() >= 56);

    REQUIRE(rig.rack().runAction("tplopen:ch1") == "ok");
    auto* entry = rig.rack().templateEntryPanel();
    REQUIRE(entry != nullptr);
    CHECK(entry->confirmButton().getHeight() >= 56);
    CHECK(entry->cancelButton().getHeight() >= 56);
    entry->cancel();

    rig.shell.openSettings(SettingsSection::Plugins);
    rig.tick();
    auto& settings = rig.shell.settings();
    REQUIRE(settings.newCollectionButton() != nullptr);
    CHECK(settings.newCollectionButton()->getHeight() >= 56);
    CHECK(settings.renameTemplateButton(0)->getHeight() >= 56);
    CHECK(settings.removeTemplateButton(0)->getHeight() >= 56);
    CHECK(settings.importTemplateButton()->getHeight() >= 56);
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-102: títulos y filas que no se cortan a mitad de palabra
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE_METHOD(JuceFixture, "ws102 widgets: el titulo del panel recorta el nombre del canal por palabra",
                 "[ws102][widgets][copy]")
{
    Rig rig(Density::Normal, EditionLimits::unlimited(), 520, 700);
    // Con nombre corto el titulo de «Copiar cadena a...» sale entero.
    REQUIRE(rig.rack().runAction("chmenu:ch1") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("copy-chain"));
    const auto shortTitle = rig.rack().channelMenuPanel()->title().toStdString();
    CHECK(shortTitle.rfind("Copiar la cadena de ", 0) == 0);
    CHECK(shortTitle.find("\xE2\x80\xA6") == shortTitle.size() - 3); // sólo el «…» final de «a…»
    rig.rack().closeChannelMenu();

    // Con un nombre largo pierde palabras enteras y acaba en «…»: nunca un trozo de palabra.
    const std::string longName = "Canal con un nombre muy largo para el cantante principal";
    REQUIRE(rig.engine->addChannel(longName) == CommandResult::Ok);
    rig.tick();
    const auto& channels = rig.engine->state().channels;
    const auto id = channels.back().id;
    rig.rack().openChannelMenu(id);
    REQUIRE(rig.rack().chooseChannelMenuEntry("apply-template"));
    const auto title = rig.rack().channelMenuPanel()->title().toStdString();
    const std::string prefix = "Aplicar plantilla a ";
    REQUIRE(title.rfind(prefix, 0) == 0);
    const auto name = title.substr(prefix.size());
    REQUIRE(name.size() > 3);
    CHECK(name.substr(name.size() - 3) == "\xE2\x80\xA6");
    const auto kept = name.substr(0, name.size() - 3);
    const auto label = channelDisplayName(rig.engine->state(), id);
    CHECK(label.rfind(kept, 0) == 0);                   // son las primeras palabras del nombre
    CHECK((kept.empty() || label[kept.size()] == ' ')); // y el corte cae en un espacio
}

TEST_CASE_METHOD(JuceFixture, "ws102 widgets: en Aplicar plantilla la fecha se ve entera aunque el nombre sea largo",
                 "[ws102][widgets][template]")
{
    Rig rig(Density::Normal, EditionLimits::unlimited(), 520, 700);
    rig.saveTemplate(1, "Plantilla de voz principal del cantante con delay largo",
                     "Descripcion muy larga que no debe empujar la fecha");
    REQUIRE(rig.rack().runAction("chmenu:ch4") == "ok");
    REQUIRE(rig.rack().chooseChannelMenuEntry("apply-template"));
    const auto& entries = rig.rack().channelMenuPanel()->entries();
    REQUIRE(entries.size() == 1);
    const auto date = rig.store().templates()[0].created.substr(0, 10);
    REQUIRE(date.size() == 10);
    const auto& text = entries[0].text;
    REQUIRE(text.size() > date.size());
    CHECK(text.substr(text.size() - date.size()) == date);
    CHECK(text.find("\xE2\x80\xA6") != std::string::npos); // el nombre se recortó con «…»
    // El identificador de la fila no cambia: la plantilla sigue siendo elegible.
    CHECK(entries[0].id == "tpl:Plantilla de voz principal del cantante con delay largo");
}
