// WS-114 (c): el modo Canales de la app (RackView sobre ProtocolRackSource) contra el motor REAL en proceso (audio
// simulado, sesión de prueba del motor). Sin hardware, sin ventanas y sin entrada simulada del sistema: las capturas
// son de la propia vista, fuera del escritorio. Recorre el flujo del técnico: abrir Canales, renombrar y colorear un
// canal, mover el trim, cambiar el patch, cambiar el búfer en Dispositivo y ver la latencia nueva, añadir y quitar un
// canal, y entrar en SHOW (se ve todo; patch y estructura bloqueados por el motor; nombre, color y trim siguen).
//
// Con WS_114C_OUT=<carpeta> guarda PNG `c-08-NN-*-real.png`; sin ella sólo ejecuta y registra el recorrido ([08] en la
// salida). Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws060aSupport.h"
#include "Ws144PatchMenu.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/IoLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
void savePng(juce::Component& c, const std::string& dir, const std::string& name)
{
    if (dir.empty())
        return;
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    const juce::File file = juce::File(juce::String(dir)).getChildFile(juce::String(name));
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "[08] guardado " << file.getFullPathName() << "\n";
}

std::string envOr(const char* name)
{
    const char* v = std::getenv(name);
    return v == nullptr ? std::string() : std::string(v);
}

const ChannelView* channelOf(SimRig& rig, ChannelId id)
{
    for (const auto& c : rig.source.state().channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

std::string describeChannel(const ChannelView& c)
{
    return c.name + " | " + patchSummaryText(c) + " | trim " + trimText(c.gainDb) + " | color " +
           colourHex(c.colourArgb) + (c.mute ? " | mute" : "") + (c.solo ? " | solo" : "") + (c.bus ? " | bus" : "");
}
} // namespace

TEST_CASE("ws114c real: Canales on the real engine renames, colours, repatches, changes the buffer and locks with SHOW",
          "[ws114c][realengine]")
{
    const auto out = envOr("WS_114C_OUT");
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    view.showMode(Mode::Channels);
    REQUIRE(view.channelsVisible());
    auto& cv = *view.channelsView();
    const auto pump = [&] { rig.waitFor([] { return false; }, std::chrono::milliseconds(150)); };
    const auto show = [&](const std::string& title)
    {
        std::cout << "[08] --- " << title << " ---\n";
        for (const auto& c : rig.source.state().channels)
            std::cout << "[08]   " << toString(c.id) << ": " << describeChannel(c) << "\n";
        std::cout << "[08]   dispositivo: " << rig.source.state().io.deviceName << " | "
                  << rig.source.state().sampleRate << " Hz | buffer " << rig.source.state().bufferSize
                  << " | latencia informada " << rig.source.state().io.reportedLatencyMs << " ms | SHOW "
                  << (rig.source.state().showMode ? "si" : "no") << "\n";
    };
    pump();
    const auto id = rig.source.state().channels.at(0).id;
    REQUIRE(cv.selected() == id);
    const auto savedColour = channelOf(rig, id)->colourArgb;
    show("1. Canales con el motor real: la lista y la ficha del canal 1 (color de la sesion: personalizado)");
    CHECK(cv.customSwatch().isChosen());
    CHECK(cv.customSwatch().colour() == savedColour);
    CHECK(cv.rowCount() == static_cast<int>(rig.source.state().channels.size()));
    savePng(view, out, "c-08-01-lista-y-ficha-motor-real.png");

    // 2. Renombrar: el campo, el nombre nuevo y la respuesta del motor
    cv.renameButton().onClick();
    REQUIRE(cv.entryOpen());
    savePng(view, out, "c-08-02-renombrando-motor-real.png");
    cv.entryPanel().setName("Solista");
    REQUIRE(cv.entryPanel().submit());
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->name == "Solista"; }));
    pump();
    CHECK(cv.rowView(0)->row().name == "Solista");
    CHECK(rig.rawState()["channels"][toString(id)]["name"].get<std::string>() == "Solista");
    show("2. renombrado: el motor publica el nombre y la lista lo muestra");
    savePng(view, out, "c-08-03-renombrado-motor-real.png");

    // 3. Color: una muestra de la paleta
    const auto palette = channelPalette(cv.theme().mode());
    cv.swatch(8).activate();
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->colourArgb == (palette[8] | 0xFF000000u); }));
    pump();
    CHECK(cv.swatch(8).isChosen());
    CHECK_FALSE(cv.customSwatch().isVisible());
    CHECK(rig.rawState()["channels"][toString(id)]["color"].get<std::string>() == colourHex(palette[8]));
    show("3. color de la paleta: el motor lo guarda como #RRGGBB");
    savePng(view, out, "c-08-04-color-motor-real.png");

    // 4. Trim, mute y solo
    cv.trimUpButton().onClick();
    cv.trimUpButton().onClick();
    cv.trimUpButton().onClick();
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->gainDb == 1.5f; }));
    cv.muteButton().onClick();
    cv.soloButton().onClick();
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->mute && channelOf(rig, id)->solo; }));
    pump();
    CHECK(cv.rowView(0)->row().mute);
    CHECK(cv.rowView(0)->row().solo);
    show("4. trim +1,5 dB, mute y solo");
    savePng(view, out, "c-08-05-trim-mute-solo-motor-real.png");
    cv.muteButton().onClick();
    cv.soloButton().onClick();
    REQUIRE(rig.waitFor([&] { return !channelOf(rig, id)->mute && !channelOf(rig, id)->solo; }));

    // 5. Patch por menú (WS-144): la entrada 3 sustituye a la 1 y el par de salidas 1-2 completa la salida
    REQUIRE(cv.inputOptions().size() >= 4);
    REQUIRE(ws144::pickFromMenu(cv, true, "Ent 3").startsWith("Ent 3"));
    REQUIRE(ws144::pickFromMenu(cv, false, "Sal 1-2").startsWith("Sal 1-2"));
    REQUIRE(rig.waitFor(
        [&] { return portsText(channelOf(rig, id)->in) == "3" && portsText(channelOf(rig, id)->out) == "1-2"; }));
    pump();
    CHECK(cv.rowView(0)->row().patchText == "Ent 3 \xC2\xB7 Sal 1-2");
    CHECK(cv.inputSelect().text() == "Ent 3");
    CHECK(cv.outputSelect().text() == "Sal 1-2");
    CHECK(rig.rawState()["channels"][toString(id)]["in"].dump() == "[3]");
    CHECK(rig.rawState()["channels"][toString(id)]["out"].dump() == "[1,2]");
    show("5. patch por menu: entrada 3 y par de salidas 1-2 en el canal 1");
    savePng(view, out, "c-08-06-patch-motor-real.png");

    // 5b. Orden (channel.move de WS-135): bajar el canal 1 y volver a subirlo
    REQUIRE(rig.source.supportsChannelMove());
    CHECK(cv.moveDownButton().getAlpha() == 1.0f);
    const auto secondBefore = rig.source.state().channels.at(1).id;
    cv.moveDownButton().onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.at(1).id == id; }));
    pump();
    CHECK(rig.source.state().channels.at(0).id == secondBefore);
    CHECK(cv.rowView(1)->isSelected());
    CHECK(cv.cardTitle().startsWith("Canal 2"));
    CHECK(rig.rawState()["channelOrder"][1].get<std::string>() == toString(id));
    show("5b. Bajar: channel.move lleva el canal al segundo sitio y la ficha lo sigue");
    savePng(view, out, "c-08-06b-orden-motor-real.png");
    cv.moveUpButton().onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.at(0).id == id; }));
    pump();

    // 6. Dispositivo: cambiar el búfer y ver la latencia nueva
    cv.tabButton(ChannelsTab::Device).onClick();
    REQUIRE(cv.deviceView() != nullptr);
    pump();
    const auto bufferBefore = rig.source.state().bufferSize;
    const auto latencyBefore = rig.source.state().io.reportedLatencyMs;
    savePng(view, out, "c-08-07-dispositivo-motor-real.png");
    const int target = bufferBefore == 256 ? 128 : 256;
    REQUIRE(view.runAction("io:buffer:" + juce::String(target)) == "ok");
    REQUIRE(rig.waitFor([&] { return rig.source.state().bufferSize == target && rig.running(); }));
    pump();
    std::cout << "[08] buffer " << bufferBefore << " -> " << target << " muestras ("
              << bufferText(target, rig.source.state().sampleRate) << "); latencia informada " << latencyBefore
              << " ms -> " << rig.source.state().io.reportedLatencyMs << " ms\n";
    CHECK(rig.rawState()["engine"]["audio"]["bufferSize"].get<int>() == target);
    show("6. Dispositivo: el buffer cambia y el motor vuelve a En marcha");
    savePng(view, out, "c-08-08-dispositivo-buffer-motor-real.png");
    // y se deja como estaba
    REQUIRE(view.runAction("io:buffer:" + juce::String(bufferBefore)) == "ok");
    REQUIRE(rig.waitFor([&] { return rig.source.state().bufferSize == bufferBefore && rig.running(); }));
    cv.tabButton(ChannelsTab::Channels).onClick();

    // 7. Añadir un canal y un bus, y quitarlos con confirmación
    const auto before = rig.source.state().channels.size();
    cv.addChannelButton().onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 1; }));
    pump();
    CHECK(cv.selected() == rig.source.state().channels.back().id);
    show("7. + Canal: el motor crea el canal y la ficha lo elige");
    savePng(view, out, "c-08-09-canal-anadido-motor-real.png");
    cv.addBusButton().onClick();
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 2; }));
    pump();
    cv.removeButton().onClick();
    REQUIRE(cv.confirmOpen());
    savePng(view, out, "c-08-10-quitar-confirmacion-motor-real.png");
    REQUIRE(cv.confirmRemove(true));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 1; }));
    cv.selectChannel(rig.source.state().channels.back().id);
    cv.removeButton().onClick();
    REQUIRE(cv.confirmRemove(true));
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before; }));
    pump();
    show("8. quitados el bus y el canal: vuelve la lista original");

    // 8. SHOW: todo se ve; patch y estructura los bloquea el motor; nombre, color y trim siguen
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    pump();
    cv.selectChannel(id);
    CHECK(cv.showLocked());
    const auto inBefore = channelOf(rig, id)->in;
    CHECK(ws144::readMenu(cv, true).empty()); // con SHOW el menú de patch no se abre
    cv.setPatch(true, {5});                   // y la orden directa tampoco sale hacia el motor
    cv.addChannelButton().onClick();
    pump();
    CHECK(channelOf(rig, id)->in == inBefore);
    CHECK(rig.source.state().channels.size() == before);
    savePng(view, out, "c-08-11-show-bloqueado-motor-real.png");
    ChannelSet lockedPatch;
    lockedPatch.channelId = id;
    lockedPatch.in = std::vector<int>{1, 2, 3, 4};
    (void)rig.rawState();
    const auto lockedId = rig.client.sendCommand(lockedPatch);
    bool gotLocked = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (!gotLocked && std::chrono::steady_clock::now() < deadline)
    {
        rig.pumpOnce();
        while (auto message = rig.client.receive(std::chrono::milliseconds(0)))
            if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == lockedId)
            {
                CHECK_FALSE(result->ok);
                REQUIRE(result->error.has_value());
                CHECK(result->error->code == ErrorCode::ShowLocked);
                std::cout << "[08] channel.set {in} con SHOW: show.locked\n";
                gotLocked = true;
            }
    }
    CHECK(gotLocked);
    cv.renameButton().onClick();
    cv.entryPanel().setName("En directo");
    REQUIRE(cv.entryPanel().submit());
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->name == "En directo"; }));
    cv.swatch(2).activate();
    cv.trimDownButton().onClick();
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->gainDb == 1.0f; }));
    pump();
    show("9. SHOW: patch y estructura bloqueados por el motor; nombre, color y trim siguen");
    savePng(view, out, "c-08-12-show-nombre-color-trim-motor-real.png");
    cv.tabButton(ChannelsTab::Device).onClick();
    pump();
    savePng(view, out, "c-08-13-show-dispositivo-motor-real.png");
    CHECK(cv.deviceView()->showLocked());
    REQUIRE(rig.source.setShowMode(false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.source.state().showMode; }));
}

// WS-148: el desplegable de patch contra el motor real. Se registra cada entrada publicada: del patch viejo al nuevo
// de una vez, sin pasar por la union (antes: «Ent 1» -> «Ent 1-2» -> «Ent 2»).
TEST_CASE("ws148 real: the patch dropdown changes the patch in one published step on the real engine",
          "[ws114c][ws148][realengine]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    RackViewOptions options;
    options.animate = false;
    RackView view(rig.source, options);
    view.setSize(1366, 768);
    view.showMode(Mode::Channels);
    REQUIRE(view.channelsVisible());
    auto& cv = *view.channelsView();
    const auto pump = [&] { rig.waitFor([] { return false; }, std::chrono::milliseconds(200)); };
    pump();
    const auto id = rig.source.state().channels.at(0).id;
    REQUIRE(cv.selected() == id);

    std::vector<std::string> published;
    const auto record = [&]
    {
        const auto text = portsText(channelOf(rig, id)->in) + " | out " + portsText(channelOf(rig, id)->out);
        if (published.empty() || published.back() != text)
            published.push_back(text);
    };
    record();
    const auto sequence = [&]
    {
        std::string s;
        for (const auto& p : published)
            s += (s.empty() ? "" : "  ->  ") + p;
        return s;
    };
    const auto step = [&](bool input, const juce::String& prefix, const std::string& want)
    {
        const auto chosen = ws144::pickFromMenu(cv, input, prefix);
        REQUIRE(chosen.startsWith(prefix));
        REQUIRE(rig.waitFor(
            [&]
            {
                record();
                return portsText(input ? channelOf(rig, id)->in : channelOf(rig, id)->out) == want;
            }));
        pump();
        record();
        std::cout << "[08] desplegable " << (input ? "entrada" : "salida") << " -> " << chosen.toStdString()
                  << " | estados publicados: " << sequence()
                  << " | texto del desplegable: " << (input ? cv.inputSelect() : cv.outputSelect()).text().toStdString()
                  << "\n";
    };
    std::cout << "[08] inicio: " << sequence() << "\n";
    step(true, "Ent 2", "2");
    step(true, "Ent 3-4", "3-4");
    step(false, "Sal 1-2", "1-2");
    step(true, "Sin entrada", "");
    for (const auto& p : published)
    {
        // nunca una lista con la entrada vieja y la nueva juntas
        CHECK(p.find("1-2 | out") == std::string::npos);
        CHECK(p.find("2-4 | out") == std::string::npos);
        CHECK(p.find("2, 3") == std::string::npos);
    }
    CHECK(published.front() == "1 | out 1");
    CHECK(published.back() == " | out 1-2");
    std::cout << "[08] secuencia completa de estados publicados: " << sequence() << "\n";
}
