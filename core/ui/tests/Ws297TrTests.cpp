// WS-297 (c5): `ui::tr` entrega a JUCE el texto UTF-8 de la biblioteca sin estropear las tildes. Nombres de TEST_CASE
// sólo ASCII.
#include "TestTmp.h"
#include "backlinedsp/ui/Tr.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

namespace i18n = backlinedsp::i18n;

TEST_CASE("ws297 c5 ui tr entrega una clave con tilde intacta a un juce String", "[ws297][i18n]")
{
    backlinedsp::testing::ScratchDir tmp("ws297-tr");
    std::filesystem::create_directories(tmp.path() / "app");
    std::ofstream(tmp.path() / "app" / "es.json", std::ios::binary) << "{\"app.rack.channel.remove\":\"A\xC3\xB1"
                                                                       "adir canci\xC3\xB3n \xCE\xA9\"}";
    i18n::setUserDirectory(tmp.path());

    const juce::String text = backlinedsp::ui::tr("app.rack.channel.remove");
    CHECK(text == juce::String(juce::CharPointer_UTF8("A\xC3\xB1"
                                                      "adir canci\xC3\xB3n \xCE\xA9")));
    CHECK(text.length() == 16); // «Añadir canción Ω»: 16 caracteres, no 19 bytes mal leidos como ASCII
    CHECK(text.contains(juce::String::charToString(0x00F1)));
    // Es el mismo texto que la lógica pura, convertido: no hay «Ã±».
    CHECK(text.toStdString() == i18n::tr("app.rack.channel.remove"));
}

TEST_CASE("ws297 c5 ui tr devuelve el texto de es de una clave existente", "[ws297][i18n]")
{
    const juce::String text = backlinedsp::ui::tr("app.rack.channel.remove");
    CHECK(text == "Quitar canal");
}
