// WS-083: copiar la cadena de un canal y plantillas de canal contra el motor real en proceso (audio simulado, sin
// dispositivos), con un plugin de prueba que SI guarda y recibe estado. Sin ventanas (ningún editor se abre), sin
// entrada simulada y con carpetas de datos temporales propias. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "AlertsProbe.h"
#include "Ws032bSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
struct RealRig
{
    EditorRig rig;
    std::unique_ptr<RackView> rack;

    RealRig()
    {
        REQUIRE(rig.scan());
        rack = std::make_unique<RackView>(rig.source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setSize(1366, 820);
        rack->setPluginLibrary(&rig.source, rig.dataDir.path / "ui");
    }
    ~RealRig()
    {
        rack.reset(); // antes de que el rig suelte la fuente
    }

    std::vector<std::string> labels(std::uint32_t channel)
    {
        std::vector<std::string> out;
        for (const auto& c : rig.source.state().channels)
            if (c.id == ChannelId{channel})
                for (const auto& s : c.slots)
                    out.push_back(s.label);
        return out;
    }
    std::size_t count(std::uint32_t channel)
    {
        return labels(channel).size();
    }
    int missingSlots(std::uint32_t channel)
    {
        int n = 0;
        for (const auto& c : rig.source.state().channels)
            if (c.id == ChannelId{channel})
                for (const auto& s : c.slots)
                    n += s.missing ? 1 : 0;
        return n;
    }
    /// Pone el canal 2 con dos plugins de prueba que llevan cada uno su propio estado.
    void fillChannelTwo()
    {
        probeInitialState() = "estado-uno";
        REQUIRE(rig.addPlugin(kEditorPlugin, 2).value != 0);
        probeInitialState() = "estado-dos";
        REQUIRE(rig.addPlugin(kSecondEditorPlugin, 2).value != 0);
    }
    /// El motor sólo lleva a su modelo el estado de los plugins que cambiaron desde el plugin, y sólo en un guardado
    /// (cada 30 s del autoguardado o a mano): se mueve un parámetro como lo haría el editor y se fuerza un guardado en
    /// la carpeta temporal del rig, nunca en una sesión del usuario.
    void captureState()
    {
        for (auto* probe : probeInstances())
            probe->tweakFromPlugin();
        rig.settle(300);
        rig.outcomes.clear();
        REQUIRE(rig.source.saveSession((rig.dataDir.path / "captura.wstage").generic_string()) == CommandResult::Ok);
        REQUIRE(rig.waitFor([&] { return rig.outcomeOf("session.save") != nullptr; }));
        REQUIRE(rig.outcomeOf("session.save")->result == CommandResult::Ok);
    }
    void saveTemplate(std::uint32_t channel, const std::string& name)
    {
        REQUIRE(rack->beginSaveTemplate(ChannelId{channel}));
        rack->templateEntryPanel()->setName(juce::String::fromUTF8(name.c_str()));
        REQUIRE(rack->templateEntryPanel()->submit());
        REQUIRE(rig.waitFor([&] { return rack->templateStore()->find(name) != nullptr; }));
    }
    /// Lo último que produjo el Rack para el usuario (WS-253 a: se haya mostrado en la línea de motivo o no).
    std::string status()
    {
        return alertsprobe::rackNotices(*rack).lastAny();
    }
    /// ¿Salió en la línea de motivo? (true = motivo / aviso; false = confirmación descartada)
    bool statusShown()
    {
        return alertsprobe::rackNotices(*rack).lastWasShown();
    }
    std::vector<std::string> receivedStates()
    {
        const std::lock_guard lock(probeStateMutex());
        return probeStatesReceived();
    }
};

std::string slurp(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
} // namespace

TEST_CASE(
    "ws083 real: guardar la cadena exporta un .RfxChain con estado y aplicarla la reproduce en orden con su estado",
    "[ws083][real][template]")
{
    ProbeInitialState state("");
    RealRig r;
    r.fillChannelTwo();
    // WS-099: sin captureState(). El export pide el estado vivo a los plugins recién añadidos.
    {
        const std::lock_guard lock(probeStateMutex());
        probeStatesReceived().clear();
    }

    r.saveTemplate(2, "Cadena real");
    const auto* info = r.rack->templateStore()->find("Cadena real");
    REQUIRE(info != nullptr);
    REQUIRE(info->plugins.size() == 2);
    CHECK(info->plugins[0].name == kEditorPlugin);
    CHECK(info->plugins[1].name == kSecondEditorPlugin);
    CHECK(info->plugins[0].known);
    const auto file = r.rack->templateStore()->fileOf(*info);
    REQUIRE(std::filesystem::exists(file));
    CHECK(file.extension() == ".RfxChain");
    CHECK(std::filesystem::exists(r.rig.dataDir.path / "ui" / "templates.json"));
    const auto text = slurp(file);
    const auto first = text.find(kEditorPlugin);
    const auto second = text.find(kSecondEditorPlugin);
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    CHECK(first < second); // el orden de la cadena
    // Con estado: cada bloque trae su chunk binario en base64 (más largo que el bloque sin estado).
    CHECK(text.size() > 2 * 200);
    CHECK(r.status().find("Plantilla \xC2\xAB"
                          "Cadena real\xC2\xBB guardada") == 0);
    CHECK_FALSE(r.statusShown()); // una confirmación: ya no se muestra (WS-253 a)

    // Aplicarla al canal 3 (vacío): los dos plugins, en el mismo orden, y cada uno recibe SU estado.
    REQUIRE(r.rack->beginApplyTemplate("Cadena real", ChannelId{3}));
    REQUIRE(r.rig.waitFor([&] { return r.count(3) == 2; }));
    CHECK(r.labels(3) == std::vector<std::string>{kEditorPlugin, kSecondEditorPlugin});
    REQUIRE(r.rig.waitFor([&] { return r.receivedStates().size() >= 2; }));
    const auto received = r.receivedStates();
    CHECK(std::find(received.begin(), received.end(), "estado-uno") != received.end());
    CHECK(std::find(received.begin(), received.end(), "estado-dos") != received.end());
    CHECK(r.status().find("aplicada a 3") != std::string::npos);
    CHECK_FALSE(r.statusShown()); // una confirmación: ya no se muestra (WS-253 a)
    CHECK(r.rack->hasUndo());

    // Deshacer quita los dos de una vez.
    CHECK(r.rack->undoLastOperation());
    REQUIRE(r.rig.waitFor([&] { return r.count(3) == 0; }));
}

TEST_CASE("ws083 real: copiar la cadena a otro canal envia un plugin.copy por plugin, en orden", "[ws083][real][copy]")
{
    ProbeInitialState state("");
    RealRig r;
    r.fillChannelTwo();
    REQUIRE(r.rack->beginCopyChain(ChannelId{2}, ChannelId{4}));
    REQUIRE(r.rig.waitFor([&] { return r.count(4) == 2 && !r.rack->templateFlowActive(); }));
    CHECK(r.labels(4) == std::vector<std::string>{kEditorPlugin, kSecondEditorPlugin});
    CHECK(r.labels(2) == std::vector<std::string>{kEditorPlugin, kSecondEditorPlugin}); // el origen sigue igual
    CHECK(r.status().find("Cadena copiada: 2 plugins a 4") == 0);
    CHECK_FALSE(r.statusShown()); // una confirmación: ya no se muestra (WS-253 a)

    REQUIRE(r.rack->hasUndo());
    CHECK(r.rack->undoLastOperation());
    REQUIRE(r.rig.waitFor([&] { return r.count(4) == 0; }));
    CHECK(r.count(2) == 2);
}

TEST_CASE("ws083 real: copiar sobre un canal con plugins y Reemplazar quita antes los del destino",
          "[ws083][real][copy]")
{
    ProbeInitialState state("");
    RealRig r;
    r.fillChannelTwo();
    REQUIRE(r.count(1) == 2); // el canal 1 de la sesion de prueba trae dos plugins del usuario (sin binario)
    REQUIRE(r.rack->beginCopyChain(ChannelId{2}, ChannelId{1}));
    REQUIRE(r.rack->channelMenuOpen()); // pregunta: Anadir al final / Reemplazar
    REQUIRE(r.rack->chooseChannelMenuEntry("mode-replace"));
    REQUIRE(r.rig.waitFor([&] { return !r.rack->templateFlowActive() && r.count(1) == 2 && r.missingSlots(1) == 0; }));
    CHECK(r.labels(1) == std::vector<std::string>{kEditorPlugin, kSecondEditorPlugin});
    CHECK_FALSE(r.rack->hasUndo()); // reemplazar no se deshace
}

TEST_CASE("ws083 real: una plantilla con plugins ausentes avisa y aplica todo o sin los ausentes",
          "[ws083][real][template]")
{
    ProbeInitialState state("");
    RealRig r;
    // El canal 1 trae dos plugins sin binario en esta maquina: su plantilla los pide y el catalogo no los tiene.
    r.saveTemplate(1, "Con ausentes");
    const auto* info = r.rack->templateStore()->find("Con ausentes");
    REQUIRE(info != nullptr);
    REQUIRE(info->plugins.size() == 2);
    CHECK(missingTemplatePlugins(*info, r.rig.source.catalog()).size() == 2);

    REQUIRE(r.rack->beginApplyTemplate("Con ausentes", ChannelId{3}));
    REQUIRE(r.rack->channelMenuOpen());
    REQUIRE(r.rack->chooseChannelMenuEntry("missing-all"));
    REQUIRE(r.rig.waitFor([&] { return r.count(3) == 2 && !r.rack->templateFlowActive(); }));
    CHECK(r.missingSlots(3) == 2); // los ausentes quedan como huecos
    CHECK(r.status().find("ausentes") != std::string::npos);
    CHECK(r.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
    CHECK(r.rack->undoLastOperation());
    REQUIRE(r.rig.waitFor([&] { return r.count(3) == 0; }));

    REQUIRE(r.rack->beginApplyTemplate("Con ausentes", ChannelId{3}));
    REQUIRE(r.rack->chooseChannelMenuEntry("missing-skip"));
    // Se importan y despues se quitan los que no tienen binario: el canal acaba vacio.
    REQUIRE(r.rig.waitFor([&] { return !r.rack->templateFlowActive() && r.count(3) == 0; }, std::chrono::seconds(20)));
    CHECK(r.rig.source.chainTransfer().kind == ChainTransferResult::Kind::Import);
    CHECK(r.rig.source.chainTransfer().ok);
    CHECK(r.rig.source.chainTransfer().count == 2);
}

TEST_CASE("ws083 real: importar una cadena inexistente falla con session.io y SHOW bloquea aplicar",
          "[ws083][real][template]")
{
    ProbeInitialState state("");
    RealRig r;
    r.fillChannelTwo();
    r.saveTemplate(2, "Para SHOW");

    // Archivo que desaparece: el motor responde session.io y la fuente lo cuenta.
    const auto* info = r.rack->templateStore()->find("Para SHOW");
    REQUIRE(info != nullptr);
    const auto seq = r.rig.source.chainTransfer().seq;
    REQUIRE(r.rig.source.importChain(ChannelId{4}, (r.rig.dataDir.path / "no-existe.RfxChain").generic_string()) ==
            CommandResult::Ok);
    REQUIRE(r.rig.waitFor([&] { return r.rig.source.chainTransfer().seq > seq; }));
    CHECK_FALSE(r.rig.source.chainTransfer().ok);
    CHECK(r.rig.source.chainTransfer().errorCode == "session.io");
    CHECK(r.count(4) == 0);

    REQUIRE(r.rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(r.rig.waitFor([&] { return r.rig.source.state().showMode; }));
    CHECK(r.rig.source.importChain(ChannelId{4}, r.rack->templateStore()->pathOf(*info)) == CommandResult::Locked);
    CHECK(r.rack->beginApplyTemplate("Para SHOW", ChannelId{4})); // se rechaza con el motivo
    CHECK(r.status().find("modo SHOW") != std::string::npos);
    CHECK(r.statusShown()); // un motivo: sale en la línea de motivo (WS-253 a)
    CHECK(r.count(4) == 0);
    // Exportar si vale en SHOW: sólo lee.
    r.saveTemplate(2, "Guardada en SHOW");
    CHECK(r.rack->templateStore()->find("Guardada en SHOW") != nullptr);
}
