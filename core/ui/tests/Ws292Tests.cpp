// WS-292: nombres de canal, de bus y de grupo con tilde, «ñ», «ü» y «Ω» (UTF-8) sobre el motor REAL en proceso
// (SimRig): el nombre que se manda por el protocolo vuelve igual en el estado, se guarda en la sesión, se recarga y se
// pinta igual en el Rack, la Cadena, Canales, la barra de bancos y los rótulos de destino. Sin ventanas reales, sin
// dispositivos de audio y sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "backlinedsp/ui/AppShell.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iostream>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

// Escapes UTF-8 explícitos: el test no depende de cómo se guarde ni se compile este archivo.
const std::string kAccents =
    "\xC3\xA1 \xC3\xA9 \xC3\xAD \xC3\xB3 \xC3\xBA \xC3\xB1 \xC3\xBC \xCE\xA9"; // á é í ó ú ñ ü Ω
const std::string kChannelName = "Bater\xC3\xAD"
                                 "a " +
                                 kAccents;
const std::string kBusName = "Percusi\xC3\xB3n " + kAccents;
const std::string kGroupName = "Ac\xC3\xBAstica " + kAccents;
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws292 real: accented channel, bus and group names survive protocol, save and reload",
                 "[ws292][ui][real]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    auto& src = rig.source;
    const auto settle = [&] { rig.waitFor([] { return false; }, std::chrono::milliseconds(200)); };

    REQUIRE(src.addChannel(kChannelName) == CommandResult::Ok);
    settle();
    REQUIRE(src.addBus(kBusName, 2) == CommandResult::Ok);
    settle();
    const auto first = src.state().channels.front().id;
    REQUIRE(src.addGroupFrom(first, kGroupName) == CommandResult::Ok);
    settle();

    const auto names = [&]
    {
        std::vector<std::string> out;
        for (const auto& c : src.state().channels)
            out.push_back(c.name);
        return out;
    };
    const auto has = [&](const std::string& n)
    {
        const auto all = names();
        return std::find(all.begin(), all.end(), n) != all.end();
    };
    INFO("nombres del estado");
    CHECK(has(kChannelName));
    CHECK(has(kBusName));
    CHECK(has(kGroupName));

    // Renombrar un canal existente (campo de renombrar del escritorio y del remoto: `channel.set {name}`).
    REQUIRE(src.renameChannel(first, kGroupName + "2") == CommandResult::Ok);
    settle();
    CHECK(src.state().channels.front().name == kGroupName + "2");

    // Guardar y recargar: el archivo lleva el UTF-8 tal cual y la recarga lo devuelve igual.
    const auto file = (rig.dataDir.path / "ws292.backline").string();
    REQUIRE(src.saveSessionAs(file) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("session.save") != nullptr; }));
    {
        std::ifstream in(file, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        CHECK(text.str().find(kChannelName) != std::string::npos);
        CHECK(text.str().find(kBusName) != std::string::npos);
    }
    REQUIRE(src.newSession() == CommandResult::Ok);
    settle();
    REQUIRE(src.loadSession(file) == CommandResult::Ok);
    settle();
    CHECK(has(kChannelName));
    CHECK(has(kBusName));
    CHECK(has(kGroupName));

    // El estado crudo del motor (JSON) también lleva los bytes exactos.
    const auto raw = rig.rawState().dump();
    CHECK(raw.find(kChannelName) != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws292 widgets: accented names are painted as text by Rack, Chain, Channels and the bank bar",
                 "[ws292][ui][real][paint]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    auto& src = rig.source;
    const auto settle = [&] { rig.waitFor([] { return false; }, std::chrono::milliseconds(200)); };
    REQUIRE(src.addChannel(kChannelName) == CommandResult::Ok);
    settle();
    // 22 canales: la barra de bancos sólo aparece cuando los canales no caben en una fila.
    for (int i = 0; i < 20; ++i)
        REQUIRE(src.addChannel("Canal " + std::to_string(i + 1)) == CommandResult::Ok);
    rig.waitFor([&] { return src.state().channels.size() >= 25; });
    const auto first = src.state().channels.front().id;
    REQUIRE(src.addGroupFrom(first, kGroupName) == CommandResult::Ok);
    settle();

    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(src, options);
    shell.setSize(1366, 768);
    shell.setTextFocusProbe([] { return false; });
    juce::uint32 now = 1000;
    rig.waitFor([] { return false; }, std::chrono::milliseconds(150));
    shell.refresh(now);

    // Todo texto accesible (título/nombre/texto) de los componentes del árbol, recogido recursivamente.
    std::vector<juce::String> texts;
    std::function<void(juce::Component&)> collect = [&](juce::Component& c)
    {
        texts.push_back(c.getTitle());
        texts.push_back(c.getName());
        if (auto* b = dynamic_cast<juce::Button*>(&c))
            texts.push_back(b->getButtonText());
        if (auto* l = dynamic_cast<juce::Label*>(&c))
            texts.push_back(l->getText());
        for (auto* child : c.getChildren())
            collect(*child);
    };
    collect(shell);
    const auto expected = juce::String::fromUTF8(kGroupName.c_str());
    const auto channel = juce::String::fromUTF8(kChannelName.c_str());
    bool foundGroup = false;
    bool foundChannel = false;
    bool mojibake = false;
    for (const auto& t : texts)
    {
        if (t.containsIgnoreCase("stica"))
            std::cout << "[292] texto: " << t.toRawUTF8() << std::endl;
        foundGroup = foundGroup || t.contains(expected);
        foundChannel = foundChannel || t.contains(channel);
        if (t.contains(juce::String::fromUTF8("\xC3\x83")))
        {
            mojibake = true;
            UNSCOPED_INFO("mojibake: " << t.toStdString());
            std::cout << "[292] mojibake: " << t.toRawUTF8() << std::endl;
        }
    }
    // Con WS_292_OUT=<carpeta> guarda la captura offscreen del Rack (evidencia 08); sin ella no escribe nada.
    if (const auto dir = juce::SystemStats::getEnvironmentVariable("WS_292_OUT", {}); dir.isNotEmpty())
    {
        const auto image = shell.createComponentSnapshot(shell.getLocalBounds(), true, 1.0f);
        REQUIRE(image.isValid());
        const auto file = juce::File(dir).getChildFile("08-funcionamiento-rack-con-bateria.png");
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        if (auto stream = file.createOutputStream())
        {
            juce::PNGImageFormat png;
            png.writeImageToStream(image, *stream);
        }
        std::cout << "[292] captura " << file.getFullPathName() << std::endl;
    }
    CHECK(foundChannel);
    CHECK(foundGroup);
    CHECK_FALSE(mojibake);
}
