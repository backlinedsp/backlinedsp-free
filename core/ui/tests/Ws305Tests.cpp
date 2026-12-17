// WS-305 (k1): extracción de los textos de la pantalla de plugin a claves `app.plugin.*`. Lógica pura. Comprueba que
// (1) toda clave que el código del grupo pide existe en `es` y en `en` (inglés provisional del agente); (2) los textos
// en español no cambian, variante por variante (plurales, plantillas con marcadores, cada rama), carácter a carácter;
// (3) con `qps-ploc` los textos de la lógica del grupo salen entre ⟦ ⟧ y ninguno se queda en español. Cada test fija el
// idioma él mismo y lo devuelve a `es` al terminar. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/ModuleLogic.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/PluginScreenV2Logic.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"

#include <catch2/catch_test_macros.hpp>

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
/// Devuelve la biblioteca al español al salir del caso, pase lo que pase.
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

constexpr const char* kOpen = "\xE2\x9F\xA6";  // «⟦»
constexpr const char* kClose = "\xE2\x9F\xA7"; // «⟧»

bool wrapped(const std::string& text)
{
    return text.rfind(kOpen, 0) == 0 && text.size() >= 3 && text.compare(text.size() - 3, 3, kClose) == 0;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Las claves `app.plugin.*` que piden los archivos del grupo (cabeceras y fuentes).
std::set<std::string> groupKeys(int& files)
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex literal(R"re("(app\.plugin\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    files = 0;
    for (const char* name :
         {"PluginScreen",       "PanelSideColumns", "PanelSideLogic",  "PluginScreenLogic", "PluginScreenV2Logic",
          "PluginCard",         "PluginCardView",   "CardZone",        "CardLogic",         "MiniPanel",
          "MiniPanelView",      "MoreCard",         "FloatingEditors", "ListenLogic",       "ListenLevelBar",
          "EyeLogic",           "StageGainLogic",   "ModuleLogic",     "EditPanelLogic",    "ThumbnailLogic",
          "OwnerCouplingLogic", "RackBars",         "RackView"})
        for (const auto& dir : {root / "core/ui/src", root / "core/ui/src/rack",
                                root / "core/ui/include/backlinedsp/ui", root / "core/ui/include/backlinedsp/ui/rack"})
            for (const char* ext : {".cpp", ".h"})
            {
                const auto file = dir / (std::string(name) + ext);
                if (!fs::exists(file))
                    continue;
                ++files;
                const auto text = readAll(file);
                for (std::sregex_iterator it(text.begin(), text.end(), literal), end; it != end; ++it)
                    keys.insert((*it)[1].str());
            }
    return keys;
}

ListenInfo designated(std::vector<int> outputs)
{
    ListenInfo info;
    info.known = true;
    info.designated = true;
    info.outputs = std::move(outputs);
    info.available = true;
    info.reason = "ok";
    info.freeOutputs = {3, 4, 5, 6};
    return info;
}

RackState stateWith(ListenInfo info)
{
    RackState state;
    for (int i = 1; i <= 4; ++i)
    {
        ChannelView c;
        c.id = ChannelId{static_cast<std::uint32_t>(i)};
        c.name = i == 1 ? "Voz"
                        : (i == 2 ? "Bajo"
                                  : (i == 3 ? "Bater\xC3\xAD"
                                              "a"
                                            : ""));
        state.channels.push_back(c);
    }
    state.io.outputNames = {"1", "2", "3", "4", "5", "6"};
    state.listen = std::move(info);
    return state;
}

std::string labelOf(const ModuleLook& look)
{
    return look.label;
}
} // namespace

TEST_CASE("ws305 k1 toda clave del grupo que el codigo pide existe en es y en en", "[ws305][i18n]")
{
    LanguageGuard guard;
    int files = 0;
    const auto keys = groupKeys(files);
    CHECK(files >= 28);
    CHECK(keys.size() > 200); // lee de verdad las fuentes

    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const auto en = readAll(root / "i18n/app/en.json");
    const auto es = readAll(root / "i18n/app/es.json");
    const auto declared = [](const std::string& json, const std::string& key)
    {
        for (const char* suffix : {"", "_one", "_other"})
            if (json.find("\"" + key + suffix + "\":") != std::string::npos)
                return true;
        return false;
    };
    for (const auto& key : keys)
    {
        INFO(key);
        CHECK(i18n::has(key));
        CHECK(declared(es, key));
        CHECK(declared(en, key)); // X13: el inglés viene con la extracción
    }
}

TEST_CASE("ws305 k1 es no cambia: editor, A/B, tarjetas, ojo, ganancia y modulo", "[ws305][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));

    // Editor no disponible: sin editor, motivo que ya es una frase y motivo suelto
    CHECK(editorUnavailableText(false, "") ==
          "Este plugin no tiene editor propio (por ejemplo, un CLAP sin interfaz gr\xC3\xA1"
          "fica): usa la interfaz gen\xC3\xA9rica.");
    CHECK(editorUnavailableText(true, "").empty());
    CHECK(editorUnavailableText(true, "No se pudo abrir.") ==
          "No se pudo abrir. Sigue disponible la interfaz gen\xC3\xA9rica.");
    CHECK(editorUnavailableText(true, "El plugin no respondi\xC3\xB3 ") ==
          "El plugin no respondi\xC3\xB3. Sigue disponible la interfaz gen\xC3\xA9rica.");
    CHECK(editorUnavailableText(true, "sin memoria") ==
          "El motor no pudo abrir el editor: sin memoria. Sigue disponible la interfaz gen\xC3\xA9rica.");

    // A/B
    CHECK(abDifferenceText(0) == "Iguales");
    CHECK(abDifferenceText(1) == "1 difiere");
    CHECK(abDifferenceText(2) == "2 difieren");
    CHECK(abDifferenceText(14) == "14 difieren");

    // Tarjeta: motivos
    SlotView slot;
    slot.missing = true;
    CHECK(cardReasonOf(slot) == "Falta el plugin");
    slot.missing = false;
    slot.instance = SlotInstance::NotInCatalog;
    CHECK(cardReasonOf(slot) == "No est\xC3\xA1 en el cat\xC3\xA1logo");
    slot.instance = SlotInstance::LoadFailed;
    CHECK(cardReasonOf(slot) == "No se pudo cargar");
    slot.instance = SlotInstance::LayoutUnsupported;
    CHECK(cardReasonOf(slot) == "No admite este ancho de canal");
    slot.instance = SlotInstance::FormatUnavailable;
    CHECK(cardReasonOf(slot) == "Formato no disponible aqu\xC3\xAD");
    slot.instance = SlotInstance::Ready;
    CHECK(cardReasonOf(slot).empty());

    // Ojo
    CHECK(eyeAccessibleName(EyeStatus::Open, "Pro-Q") == "Cerrar la ventana flotante de Pro-Q");
    CHECK(eyeAccessibleName(EyeStatus::NoEditor, "Pro-Q") == "Ver Pro-Q (sin editor propio)");
    CHECK(eyeAccessibleName(EyeStatus::Unavailable, "Pro-Q") == "Ver Pro-Q (no disponible)");
    CHECK(eyeAccessibleName(EyeStatus::PanicOver, "Pro-Q") ==
          "Apartar la ventana de Pro-Q (est\xC3\xA1 sobre P\xC3\x81NICO, SHOW o los cues)");
    CHECK(eyeAccessibleName(EyeStatus::PanicHidden, "Pro-Q") ==
          "Recolocar y mostrar la ventana de Pro-Q (se ocult\xC3\xB3 por tapar P\xC3\x81NICO)");
    CHECK(eyeAccessibleName(EyeStatus::Closed, "Pro-Q") == "Ver Pro-Q en una ventana flotante");
    CHECK(eyeAccessibleName(EyeStatus::Hidden, "Pro-Q") == "Ver Pro-Q en una ventana flotante");

    // Ayuda de la ganancia de entrada (con el signo menos tipográfico)
    CHECK(stageGainEntryHelp() == "Escribe una ganancia entre \xE2\x88\x92"
                                  "24 y +12 dB (por ejemplo +6 o \xE2\x88\x92"
                                  "2,5)");

    // Módulo: el texto de la celda de bypass de cada estado
    CHECK(labelOf(moduleLookFor(CardState::Active, false)) == "ON");
    CHECK(labelOf(moduleLookFor(CardState::Sanitized, false)) == "ON");
    CHECK(labelOf(moduleLookFor(CardState::Bypass, false)) == "BYP");
    CHECK(labelOf(moduleLookFor(CardState::Loading, false)) == "CARGA");
    CHECK(labelOf(moduleLookFor(CardState::Failed, true)) == "FALTA");
    CHECK(labelOf(moduleLookFor(CardState::Failed, false)) == "FALLO");
    CHECK(labelOf(moduleLookFor(CardState::Inactive, false)) == "L\xC3\x8DM.");
    CHECK(ModuleLook{}.label == "ON");

    // Tope de ventanas, ajuste del editor y título de la pestaña (cada combinación)
    CHECK(floatingLimitText(8) == "Hay 8 ventanas flotantes: cierra alguna para abrir otra");
    CHECK(floatingLimitText(1) == "Hay 1 ventanas flotantes: cierra alguna para abrir otra");
    CHECK(fitCaption(1.0, true) == "desplazable");
    CHECK(fitCaption(0.85, false) == "al 85 %");
    CHECK(fitCaption(1.0, false).empty());
    CHECK(activeTabTitle("Comp", "", 1.0, false) == "Comp");
    CHECK(activeTabTitle("Comp", "VST3", 1.0, false) == "Comp \xC2\xB7 VST3");
    CHECK(activeTabTitle("Comp", "", 0.85, false) == "Comp \xC2\xB7 al 85 %");
    CHECK(activeTabTitle("Comp", "VST3", 1.0, true) == "Comp \xC2\xB7 VST3 \xC2\xB7 desplazable");
}

TEST_CASE("ws305 k1 es no cambia: la escucha, cada frase y cada variante", "[ws305][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    using namespace backlinedsp::ui::listen;

    // Rótulos y unión de salidas
    CHECK(outputsLabel({3}) == "Sal 3");
    CHECK(outputsLabel({4, 3}) == "Sal 3-4");
    CHECK(outputsLabel({3, 5}) == "Sal 3 y 5");
    CHECK(headingText() == "Escucha (auriculares)");
    CHECK(outputCaption() == "Sale por");
    CHECK(pointCaption() == "Punto");
    CHECK(levelCaption() == "Nivel");
    CHECK(outputRowTag() == "Escucha");
    CHECK(pointText(true) == "AFL");
    CHECK(pointText(false) == "PFL");
    CHECK(pointExplanation(true) == "AFL: oyes el canal despu\xC3\xA9s de su fader y su mute.");
    CHECK(pointExplanation(false) == "PFL: oyes el canal antes de su fader, aunque est\xC3\xA9 bajado.");
    CHECK(outputLockedText() ==
          "Modo SHOW: la salida de escucha no se puede cambiar. El nivel, el punto y los solos s\xC3\xAD.");
    CHECK(noFreeOutputsText() == "Sin salidas libres: todas las usa alg\xC3\xBAn canal");
    CHECK(actionOpenDeviceText() == "Canales \xE2\x80\xBA Dispositivo");

    // Opciones del desplegable
    const auto options = outputOptions(designated({3, 4}));
    REQUIRE(options.size() == 7);
    CHECK(options[0].text == "Sin escucha");
    CHECK(options[1].text == "Sal 3-4");
    CHECK(options[3].text == "Sal 3 (mono)");
    CHECK(selectedText(ListenInfo{}) == "Sin escucha");

    // Frases de estado, una por disponibilidad
    CHECK(statusLine(stateWith(ListenInfo{})).text.empty());
    ListenInfo none;
    none.known = true;
    CHECK(statusLine(stateWith(none)).text == "Sin escucha: los solos suenan en la PA y la barra lo avisa en rojo.");
    CHECK_FALSE(statusLine(stateWith(none)).warning);
    auto ok = designated({3, 4});
    ok.afl = true;
    ok.levelDb = -10.0f;
    CHECK(statusLine(stateWith(ok)).text == "Los solos suenan por Sal 3-4 (AFL, \xE2\x88\x92"
                                            "10,0 dB).");
    ok.afl = false;
    CHECK(statusLine(stateWith(ok)).text == "Los solos suenan por Sal 3-4 (PFL, \xE2\x88\x92"
                                            "10,0 dB).");
    auto opening = designated({3, 4});
    opening.available = false;
    opening.reason = "missingChannels";
    opening.missing = {3, 4};
    CHECK(statusLine(stateWith(opening)).text ==
          "Abriendo Sal 3-4: el audio se interrumpe unos segundos mientras el dispositivo las abre.");
    auto missing = designated({7, 8});
    missing.available = false;
    missing.reason = "missingChannels";
    missing.missing = {7, 8};
    CHECK(statusLine(stateWith(missing)).text == "El dispositivo no tiene Sal 7-8. Los solos suenan en la PA.");
    CHECK(statusLine(stateWith(missing)).warning);
    auto overlap = designated({3, 4});
    overlap.available = false;
    overlap.reason = "overlap";
    overlap.overlapping = {ChannelId{1}};
    CHECK(statusLine(stateWith(overlap)).text ==
          "Usa esas salidas: Voz. Los solos suenan en la PA hasta que las cambies.");
    overlap.overlapping = {ChannelId{1}, ChannelId{2}};
    CHECK(statusLine(stateWith(overlap)).text ==
          "Usa esas salidas: Voz y Bajo. Los solos suenan en la PA hasta que las cambies.");
    overlap.overlapping = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    CHECK(statusLine(stateWith(overlap)).text == "Usa esas salidas: Voz, Bajo y Bater\xC3\xAD"
                                                 "a. Los solos suenan en la PA hasta que las cambies.");
    overlap.overlapping = {ChannelId{4}}; // canal sin nombre
    CHECK(statusLine(stateWith(overlap)).text ==
          "Usa esas salidas: canal. Los solos suenan en la PA hasta que las cambies.");
    auto noDevice = designated({3, 4});
    noDevice.available = false;
    noDevice.reason = "noDevice";
    CHECK(statusLine(stateWith(noDevice)).text == "No hay dispositivo de audio abierto. Los solos suenan en la PA.");
    auto invalid = designated({3, 4});
    invalid.available = false;
    invalid.reason = "invalid";
    CHECK(statusLine(stateWith(invalid)).text == "La escucha guardada no es v\xC3\xA1lida. Los solos suenan en la PA.");

    // Indicador de solo: cada forma, con su nombre accesible
    auto info = designated({3, 4});
    info.soloOnListen = true;
    info.soloActive = {ChannelId{2}};
    auto chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "ESCUCHA \xC2\xB7 Bajo");
    CHECK(chip.accessibleName == "Escucha: el solo de Bajo suena por Sal 3-4. Tocar para quitar todos los solos");
    info.soloActive = {ChannelId{1}, ChannelId{2}};
    chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "ESCUCHA \xC2\xB7 2 canales");
    CHECK(chip.accessibleName ==
          "Escucha: los solos de 2 canales suena por Sal 3-4. Tocar para quitar todos los solos");
    info.soloOnListen = false;
    info.soloActive = {ChannelId{2}};
    chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "SOLO EN LA PA \xC2\xB7 Bajo");
    CHECK(chip.accessibleName == "Atenci\xC3\xB3n, solo en la PA: el solo de Bajo lo oye el p\xC3\xBA"
                                 "blico. Tocar para quitar todos los solos");
    info.soloActive = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    chip = soloChipOf(stateWith(info));
    CHECK(chip.text == "SOLO EN LA PA \xC2\xB7 3 canales");
    CHECK(chip.accessibleName == "Atenci\xC3\xB3n, solo en la PA: los solos de 3 canales lo oye el p\xC3\xBA"
                                 "blico. Tocar para quitar todos los solos");

    // La sonda de la barra superior mide el texto real del indicador (WS-305)
    CHECK(chipText(true, 1, "WWWWWWWWWWWWWW") == "ESCUCHA \xC2\xB7 WWWWWWWWWWWWWW");
    CHECK(chipText(false, 1, "WWWWWWWWWWWWWW") == "SOLO EN LA PA \xC2\xB7 WWWWWWWWWWWWWW");
    CHECK(chipText(true, 120, "") == "ESCUCHA \xC2\xB7 99+ canales");
    CHECK(chipText(false, 120, "") == "SOLO EN LA PA \xC2\xB7 99+ canales");
    CHECK(chipText(true, 99, "") == "ESCUCHA \xC2\xB7 99 canales");

    // Avisos
    CHECK(soloClearedText() ==
          "Se han quitado los solos: ha cambiado por d\xC3\xB3nde suenan (la salida de escucha o el dispositivo).");
    CHECK(soloClearedText("listenOutputsChanged") ==
          "Se han quitado los solos: la salida de escucha cambi\xC3\xB3 o se quit\xC3\xB3.");
    CHECK(soloClearedText("deviceChanged") ==
          "Se han quitado los solos: el dispositivo de audio cambi\xC3\xB3 o dej\xC3\xB3 de estar disponible.");
}

TEST_CASE("ws305 k1 qps-ploc: la logica de la pantalla de plugin sale entre marcas", "[ws305][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    using namespace backlinedsp::ui::listen;

    const auto check = [](const std::string& text)
    {
        INFO(text);
        CHECK(wrapped(text));
    };
    check(editorUnavailableText(false, ""));
    check(editorUnavailableText(true, "sin memoria"));
    check(editorUnavailableText(true, "No se pudo abrir."));
    check(abDifferenceText(0));
    check(abDifferenceText(1));
    check(abDifferenceText(3));
    SlotView slot;
    slot.missing = true;
    check(cardReasonOf(slot));
    for (const auto instance : {SlotInstance::NotInCatalog, SlotInstance::LoadFailed, SlotInstance::LayoutUnsupported,
                                SlotInstance::FormatUnavailable})
    {
        slot.missing = false;
        slot.instance = instance;
        check(cardReasonOf(slot));
    }
    for (const auto status : {EyeStatus::Open, EyeStatus::NoEditor, EyeStatus::Unavailable, EyeStatus::PanicOver,
                              EyeStatus::PanicHidden, EyeStatus::Closed})
        check(eyeAccessibleName(status, "Comp"));
    check(stageGainEntryHelp());
    for (const auto state :
         {CardState::Active, CardState::Bypass, CardState::Loading, CardState::Failed, CardState::Inactive})
        check(moduleLookFor(state, false).label);
    check(moduleLookFor(CardState::Failed, true).label);
    check(floatingLimitText(8));
    check(fitCaption(1.0, true));
    check(fitCaption(0.85, false));
    check(activeTabTitle("Comp", "VST3", 0.85, false));

    // Escucha
    for (const auto& text : {headingText(),
                             outputCaption(),
                             pointCaption(),
                             levelCaption(),
                             noFreeOutputsText(),
                             outputLockedText(),
                             pointText(true),
                             pointText(false),
                             pointExplanation(true),
                             pointExplanation(false),
                             outputRowTag(),
                             selectedText(ListenInfo{}),
                             actionOpenDeviceText(),
                             soloClearedText(),
                             soloClearedText("listenOutputsChanged"),
                             soloClearedText("deviceChanged"),
                             outputsLabel({3}),
                             outputsLabel({3, 4}),
                             outputsLabel({3, 5}),
                             chipText(true, 1, "Voz"),
                             chipText(false, 2, ""),
                             chipText(true, 120, "")})
        check(text);
    for (const auto& option : outputOptions(designated({3, 4})))
        check(option.text);
    auto overlap = designated({3, 4});
    overlap.available = false;
    overlap.reason = "overlap";
    overlap.overlapping = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    check(statusLine(stateWith(overlap)).text);
    ListenInfo none;
    none.known = true;
    check(statusLine(stateWith(none)).text);
    check(statusLine(stateWith(designated({3, 4}))).text);
    auto noDevice = designated({3, 4});
    noDevice.available = false;
    noDevice.reason = "noDevice";
    check(statusLine(stateWith(noDevice)).text);
    auto info = designated({3, 4});
    info.soloOnListen = true;
    info.soloActive = {ChannelId{1}};
    auto chip = soloChipOf(stateWith(info));
    check(chip.text);
    check(chip.accessibleName);
    info.soloActive = {ChannelId{1}, ChannelId{2}};
    chip = soloChipOf(stateWith(info));
    check(chip.text);
    check(chip.accessibleName);
    info.soloOnListen = false;
    chip = soloChipOf(stateWith(info));
    check(chip.text);
    check(chip.accessibleName);
}

TEST_CASE("ws305 k1 en: el ingles de la logica sale completo y distinto del espanol", "[ws305][i18n]")
{
    LanguageGuard guard;
    using namespace backlinedsp::ui::listen;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(abDifferenceText(0) == "Identical");
    CHECK(abDifferenceText(1) == "1 differs");
    CHECK(abDifferenceText(3) == "3 differ");
    CHECK(floatingLimitText(8) == "There are 8 floating windows: close one to open another");
    CHECK(outputsLabel({3, 4}) == "Out 3-4");
    CHECK(outputsLabel({3, 5}) == "Out 3 and 5");
    CHECK(headingText() == "Listen (headphones)");
    CHECK(eyeAccessibleName(EyeStatus::Closed, "Comp") == "Show Comp in a floating window");
    CHECK(moduleLookFor(CardState::Bypass, false).label == "BYP");
    CHECK(chipText(true, 1, "Voz") == "LISTEN \xC2\xB7 Voz");
    CHECK(chipText(false, 120, "") == "SOLO IN PLACE \xC2\xB7 99+ channels");
    auto overlap = designated({3, 4});
    overlap.available = false;
    overlap.reason = "overlap";
    overlap.overlapping = {ChannelId{1}, ChannelId{2}, ChannelId{3}};
    CHECK(statusLine(stateWith(overlap)).text == "Those outputs are used by: Voz, Bajo and Bater\xC3\xAD"
                                                 "a. Solos play on the PA until you change them.");
}
