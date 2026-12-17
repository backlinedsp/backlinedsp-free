// WS-297 (c): números por idioma (separador decimal y espacio antes de «%»), número escrito con coma o punto, hora y
// fecha sin idioma y la guarda de `i18n::tr(` hacia JUCE. Lógica pura. Cada test fija el idioma él mismo (carpeta de
// usuario con un catálogo mínimo por idioma, dentro del repositorio) y el listener de Catch2 lo restaura a `es`:
// ninguno depende del idioma del equipo. Nombres de TEST_CASE sólo ASCII.
#include "TestTmp.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace backlinedsp::ui;

namespace
{
void writeText(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

/// Carpeta de usuario con un catálogo mínimo por idioma y fija `language`.
void useLanguage(const fs::path& dir, const char* language)
{
    for (const char* l : {"en", "de", "fr", "pt-BR", "it"})
        writeText(dir / "app" / (std::string(l) + ".json"), R"({"app.rack.channel.remove":"x"})");
    i18n::setUserDirectory(dir);
    REQUIRE(i18n::setLanguage(language));
}

std::string numbersLine()
{
    return formatDbUnitText(-3.04) + "|" + formatDbUnitText(1.5) + "|" + formatHzText(3100) + "|" +
           formatMsValueText(2.7) + "|" + formatPercentText(0.5) + "|" + formatSampleRateText(44100) + "|" +
           formatSampleRateText(48000) + "|" + formatNumberTrimText(44.10, 2);
}
} // namespace

TEST_CASE("ws297 c1 es no cambia: coma y espacio antes de porcentaje", "[ws297][i18n]")
{
    REQUIRE(i18n::language() == "es");
    CHECK(numbersLine() == "\xe2\x88\x92"
                           "3,0 dB|+1,5 dB|3,10 kHz|2,7 ms|50 %|44,1 kHz|48 kHz|44,1");
}

TEST_CASE("ws297 c2 en usa punto y 50%", "[ws297][i18n]")
{
    backlinedsp::testing::ScratchDir tmp("ws297-en");
    useLanguage(tmp.path(), "en");
    CHECK(numbersLine() == "\xe2\x88\x92"
                           "3.0 dB|+1.5 dB|3.10 kHz|2.7 ms|50%|44.1 kHz|48 kHz|44.1");
    CHECK(formatNumberText(-0.04) == "0.0"); // nunca un cero negativo
    CHECK(formatDbUnitText(-60) == "\xe2\x88\x92\xe2\x88\x9e dB");
}

TEST_CASE("ws297 c2 de y fr usan coma y espacio antes de porcentaje", "[ws297][i18n]")
{
    for (const char* language : {"de", "fr"})
    {
        backlinedsp::testing::ScratchDir tmp(std::string("ws297-") + language);
        useLanguage(tmp.path(), language);
        CHECK(numbersLine() == "\xe2\x88\x92"
                               "3,0 dB|+1,5 dB|3,10 kHz|2,7 ms|50 %|44,1 kHz|48 kHz|44,1");
    }
}

TEST_CASE("ws297 c2 pt-BR e it usan coma y porcentaje pegado", "[ws297][i18n]")
{
    for (const char* language : {"pt-BR", "it"})
    {
        backlinedsp::testing::ScratchDir tmp(std::string("ws297-") + language);
        useLanguage(tmp.path(), language);
        CHECK(numbersLine() == "\xe2\x88\x92"
                               "3,0 dB|+1,5 dB|3,10 kHz|2,7 ms|50%|44,1 kHz|48 kHz|44,1");
    }
}

TEST_CASE("ws297 c3 un numero con coma o con punto se acepta en cualquier idioma", "[ws297][i18n]")
{
    const auto check = []
    {
        CHECK(parseNumberText("-3,5") == -3.5);
        CHECK(parseNumberText("-3.5") == -3.5);
        CHECK(parseNumberText("+1,25") == 1.25);
        CHECK(parseNumberText("\xe2\x88\x92"
                              "3,5 dB") == -3.5); // el menos tipografico que escribe la propia app
        CHECK(parseNumberText(" 50 %") == 50.0);
        CHECK(parseNumberText("44.1 kHz") == 44.1);
        CHECK(parseNumberText("12") == 12.0);
        CHECK_FALSE(parseNumberText("").has_value());
        CHECK_FALSE(parseNumberText("abc").has_value());
        CHECK_FALSE(parseNumberText("1,2,3").has_value());
        CHECK_FALSE(parseNumberText("\xe2\x88\x92\xe2\x88\x9e").has_value()); // «−∞» no es un numero
    };
    check(); // es
    backlinedsp::testing::ScratchDir tmp("ws297-parse");
    for (const char* language : {"en", "de", "pt-BR"})
    {
        useLanguage(tmp.path(), language);
        check();
    }
}

TEST_CASE("ws297 c3 lo que formatea cada idioma lo lee parseNumberText", "[ws297][i18n]")
{
    backlinedsp::testing::ScratchDir tmp("ws297-ida-vuelta");
    for (const char* language : {"en", "de", "it"})
    {
        useLanguage(tmp.path(), language);
        CHECK(parseNumberText(formatDbUnitText(-3.5)) == -3.5);
        CHECK(parseNumberText(formatHzText(3100)) == 3.1);
    }
}

TEST_CASE("ws297 c4 hora de 24 h y fecha ISO no dependen del idioma", "[ws297][i18n]")
{
    const std::regex iso(R"(\d{4}-\d{2}-\d{2} ([01]\d|2[0-3]):[0-5]\d)");
    CHECK(std::regex_match(currentDateTimeText(), iso));
    backlinedsp::testing::ScratchDir tmp("ws297-fecha");
    for (const char* language : {"en", "de", "fr", "pt-BR", "it"})
    {
        useLanguage(tmp.path(), language);
        CHECK(std::regex_match(currentDateTimeText(), iso));
    }
}

// --- c6: guarda de `i18n::tr(` hacia JUCE ---------------------------------------------------------------------------

namespace
{
std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

/// Quita comentarios `//` y `/* */` respetando las cadenas (mismos saltos de línea).
std::string stripComments(const std::string& in)
{
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        const char c = in[i];
        if (c == '"' || c == '\'')
        {
            out += c;
            for (++i; i < in.size() && in[i] != c; ++i)
            {
                out += in[i];
                if (in[i] == '\\' && i + 1 < in.size())
                    out += in[++i];
            }
            if (i < in.size())
                out += c;
        }
        else if (c == '/' && i + 1 < in.size() && in[i + 1] == '/')
        {
            while (i < in.size() && in[i] != '\n')
                ++i;
            out += '\n';
        }
        else if (c == '/' && i + 1 < in.size() && in[i + 1] == '*')
        {
            for (i += 2; i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/'); ++i)
                if (in[i] == '\n')
                    out += '\n';
            ++i;
        }
        else
            out += c;
    }
    return out;
}

std::string identBefore(const std::string& s, std::size_t pos)
{
    std::size_t end = pos;
    while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1])))
        --end;
    std::size_t begin = end;
    while (begin > 0 &&
           (std::isalnum(static_cast<unsigned char>(s[begin - 1])) || s[begin - 1] == '_' || s[begin - 1] == ':'))
        --begin;
    const auto full = s.substr(begin, end - begin);
    const auto sep = full.rfind("::");
    return sep == std::string::npos ? full : full.substr(sep + 2);
}

bool isUtf8Converter(const std::string& name)
{
    // `ui::tr` ya convierte; `juce::String(...)` NO (es el fallo de WS-292: interpreta std::string como ASCII).
    for (const char* ok : {"ws", "u", "utf8", "fromStd", "fromUTF8", "CharPointer_UTF8", "tr"})
        if (name == ok)
            return true;
    return false;
}

bool isSetter(const std::string& name)
{
    for (const char* set : {"setTitle", "setText", "setButtonText", "setTooltip", "setName", "setHelpText"})
        if (name == set)
            return true;
    return false;
}

/// Líneas (1-based) donde un `i18n::tr(` cae dentro de un setter de texto de JUCE sin un convertidor UTF-8 en ninguno
/// de los paréntesis que lo rodean. Límite conocido: no sigue un `std::string` guardado en una variable antes del
/// setter.
std::vector<int> rawTrLines(const std::string& source)
{
    const std::string s = stripComments(source);
    std::vector<int> lines;
    std::vector<std::size_t> open;
    int line = 1;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c == '\n')
            ++line;
        else if (c == '"' || c == '\'')
        {
            for (++i; i < s.size() && s[i] != c; ++i)
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
        }
        else if (c == ')')
        {
            if (!open.empty())
                open.pop_back();
        }
        else if (c == '(')
        {
            // Una llamada `i18n::tr(` (no `ui::tr(`, no `tr(` suelto): se mira desde sus paréntesis hacia fuera.
            if (identBefore(s, i) == "tr")
            {
                const auto nameEnd = s.rfind("tr", i);
                if (nameEnd >= 6 && s.compare(nameEnd - 6, 6, "i18n::") == 0)
                {
                    for (auto it = open.rbegin(); it != open.rend(); ++it)
                    {
                        const auto name = identBefore(s, *it);
                        if (isUtf8Converter(name))
                            break;
                        if (isSetter(name))
                        {
                            lines.push_back(line);
                            break;
                        }
                    }
                }
            }
            open.push_back(i);
        }
    }
    return lines;
}
} // namespace

TEST_CASE("ws297 c6 la guarda detecta i18n tr sin convertidor en un setter de JUCE", "[ws297][lint]")
{
    const auto n = [](const char* code) { return rawTrLines(code).size(); };
    // Caso malo (fixture en texto): el que la guarda debe cazar.
    CHECK(n("x.setText(backlinedsp::i18n::tr(\"app.x\"));") == 1);
    CHECK(n("x.setTitle(juce::String(i18n::tr(\"app.x\")));") == 1);
    CHECK(n("x.setTooltip(\n  c ? i18n::tr(\"a\") : i18n::tr(\"b\"));") == 2);
    CHECK(n("x.setButtonText(juce::String(i18n::tr(\"app.x\", {{\"n\", 3}})) + y);") == 1);
    CHECK(n("x.setName(i18n::tr(\"k\"));\nx.setHelpText(i18n::tr(\"k\"));") == 2);
    // Casos buenos.
    CHECK(n("x.setText(juce::String::fromUTF8(i18n::tr(\"app.x\").c_str()));") == 0);
    CHECK(n("x.setText(ui::tr(\"app.x\"));") == 0);
    CHECK(n("x.setText(ws(i18n::tr(\"app.x\")));") == 0);
    CHECK(n("x.setText(fromStd(i18n::tr(\"app.x\")));") == 0);
    CHECK(n("const auto t = i18n::tr(\"app.x\"); use(t);") == 0);
    CHECK(n("x.setText(\"i18n::tr(\\\"literal\\\")\");") == 0);
    CHECK(n("// x.setText(i18n::tr(\"k\"));") == 0);
}

TEST_CASE("ws297 c6 ningun i18n tr llega a un setter de JUCE sin convertir", "[ws297][lint]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    int offenders = 0;
    int files = 0;
    for (const auto& dir :
         {root / "core" / "ui" / "src", root / "core" / "ui" / "include", root / "free", root / "pro"})
    {
        if (!fs::exists(dir))
            continue;
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            const auto ext = entry.path().extension();
            if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h"))
                continue;
            ++files;
            for (const int n : rawTrLines(readAll(entry.path())))
            {
                ++offenders;
                UNSCOPED_INFO(entry.path().string() << ":" << n);
            }
        }
    }
    CHECK(files > 50); // la guarda lee de verdad las fuentes
    CHECK(offenders == 0);
}
