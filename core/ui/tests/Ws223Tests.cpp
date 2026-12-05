// WS-223 (a), adaptado en WS-253 (a): lógica pura del reparto de un texto de aviso en líneas (con «…» al final si se
// pide un máximo). La geometría de las cajas flotantes y la cola con persistentes desaparecieron con ellas (WS-253 a):
// la lista de avisos y la línea de motivo tienen sus pruebas en Ws253aTests y Ws253aWidgetTests. Sin JUCE: la regla de
// medir es fija (8 px por carácter), así que las cifras no dependen de la fuente. Nombres de TEST_CASE sólo ASCII
// (ctest/Windows).

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/NoticeLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace backlinedsp::ui;

namespace
{
/// 8 px por carácter (un carácter UTF-8 = un punto de código).
int eightPerChar(const std::string& s)
{
    int n = 0;
    for (const char c : s)
        n += (static_cast<unsigned char>(c) & 0xC0) == 0x80 ? 0 : 1;
    return 8 * n;
}

std::string joined(const WrappedNotice& w)
{
    std::string out;
    for (const auto& l : w.lines)
        out += (out.empty() ? "" : " ") + l;
    return out;
}

std::string words(int count) // «p01 p02 …»: palabras de tres caracteres
{
    std::string out;
    for (int i = 1; i <= count; ++i)
    {
        out += (out.empty() ? "" : " ");
        out += "p" + std::string(i < 10 ? "0" : "") + std::to_string(i);
    }
    return out;
}
} // namespace

TEST_CASE("ws223 wrap: one, two and three lines fit untouched and keep every word", "[ws223][wrap]")
{
    // 10 caracteres por línea = 80 px; «p01 p02 p03» son 11 caracteres: dos palabras por línea.
    const int width = 80;
    for (const int n : {2, 4, 6})
    {
        const auto text = words(n);
        const auto w = wrapNoticeText(text, width, 3, eightPerChar);
        INFO("palabras " << n);
        CHECK(w.lines.size() == static_cast<std::size_t>(n / 2));
        CHECK_FALSE(w.truncated);
        CHECK(joined(w) == text); // nada se pierde ni se acorta
        for (const auto& l : w.lines)
            CHECK(eightPerChar(l) <= width);
    }
}

TEST_CASE("ws223 wrap: four or more lines cut the third with an ellipsis that still fits", "[ws223][wrap]")
{
    const int width = 80;
    const auto w = wrapNoticeText(words(8), width, 3, eightPerChar); // cuatro líneas de dos palabras
    REQUIRE(w.lines.size() == 3);
    CHECK(w.truncated);
    const std::string ellipsis = "\xE2\x80\xA6";
    CHECK(w.lines[2].size() >= ellipsis.size());
    CHECK(w.lines[2].substr(w.lines[2].size() - ellipsis.size()) == ellipsis);
    for (const auto& l : w.lines)
        CHECK(eightPerChar(l) <= width);
    // Las dos primeras líneas son las de siempre, sin tocar.
    CHECK(w.lines[0] == "p01 p02");
    CHECK(w.lines[1] == "p03 p04");
}

TEST_CASE("ws223 wrap: exactly three full lines are not truncated", "[ws223][wrap]")
{
    const auto w = wrapNoticeText(words(6), 80, 3, eightPerChar);
    CHECK(w.lines.size() == 3);
    CHECK_FALSE(w.truncated);
}

TEST_CASE("ws223 wrap: a word wider than the line is split by characters, never inside a UTF-8 character",
          "[ws223][wrap]")
{
    const std::string long_word = "ab\xC3\xA1\xC3\xA9\xC3\xAD\xC3\xB3\xC3\xBA"
                                  "cdefghijklmnopqrstuvwxyz"; // «abáéíóúcdef…»
    const auto w = wrapNoticeText(long_word, 80, 3, eightPerChar);
    for (const auto& l : w.lines)
    {
        CHECK(eightPerChar(l) <= 80);
        // Una cadena UTF-8 válida: ningún byte de continuación suelto al principio.
        REQUIRE_FALSE(l.empty());
        CHECK((static_cast<unsigned char>(l[0]) & 0xC0) != 0x80);
    }
    // 31 caracteres en tres líneas de 10: la tercera se corta con «…».
    CHECK(w.truncated);
    // Con sitio de sobra se conserva entera.
    const auto wide = wrapNoticeText(long_word, 400, 3, eightPerChar);
    REQUIRE(wide.lines.size() == 1);
    CHECK(wide.lines[0] == long_word);
}

TEST_CASE("ws223 wrap: empty text is one empty line and line breaks count as spaces", "[ws223][wrap]")
{
    const auto empty = wrapNoticeText("", 80, 3, eightPerChar);
    REQUIRE(empty.lines.size() == 1);
    CHECK(empty.lines[0].empty());
    const auto w = wrapNoticeText("uno\ndos  tres", 400, 3, eightPerChar);
    REQUIRE(w.lines.size() == 1);
    CHECK(w.lines[0] == "uno dos tres");
}

TEST_CASE("ws223 wrap: a 2000 character text costs a handful of measurements, not one per character", "[ws223][wrap]")
{
    std::string text;
    while (text.size() < 2000)
        text += "palabra ";
    int calls = 0;
    long long measured = 0;
    const auto counting = [&](const std::string& s)
    {
        ++calls;
        measured += static_cast<long long>(s.size());
        return eightPerChar(s);
    };
    const auto w = wrapNoticeText(text, 456, 3, counting);
    REQUIRE(w.lines.size() == 3);
    CHECK(w.truncated);
    CHECK(eightPerChar(w.lines[2]) <= 456);
    CHECK(calls <= 150); // antes: unas 1800 mediciones de cadenas de unos 1900 caracteres
    CHECK(measured < 20000);
    // Un solo bloque sin espacios de 2000 caracteres tampoco se dispara.
    calls = 0;
    measured = 0;
    const auto blob = wrapNoticeText(std::string(2000, 'x'), 456, 3, counting);
    CHECK(blob.truncated);
    CHECK(calls <= 200);
    CHECK(measured < 40000);
}
