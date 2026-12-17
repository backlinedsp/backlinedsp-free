// WS-292: guardas de codificación sobre las fuentes. (1) Ningún `setTitle("…")`, `setText("…")`, `setButtonText("…")`,
// `setTooltip("…")` ni `setName("…")` recibe un literal con tilde sin pasar por `ws(...)`/`u(...)`/`fromUTF8`: JUCE
// interpreta `const char*` como ASCII y deja «Ã±» donde iba «ñ». (2) Ninguna fuente de tests con texto UTF-8 doblemente
// codificado dentro de una cadena (el síntoma de «BaterÃ­a»). Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include <catch2/catch_test_macros.hpp>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

bool hasNonAscii(const std::string& s)
{
    for (const unsigned char c : s)
        if (c >= 0x80)
            return true;
    return false;
}

std::vector<fs::path> sourcesUnder(const fs::path& dir)
{
    std::vector<fs::path> out;
    if (!fs::exists(dir))
        return out;
    for (const auto& entry : fs::recursive_directory_iterator(dir))
        if (entry.is_regular_file() && (entry.path().extension() == ".cpp" || entry.path().extension() == ".h"))
            out.push_back(entry.path());
    return out;
}
} // namespace

namespace
{
/// Quita comentarios `//` y `/* */` respetando las cadenas, y devuelve el texto con los mismos saltos de línea.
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

bool isWrapper(const std::string& name)
{
    // Conversiones que interpretan el texto como UTF-8 (o que reciben otro tipo, no un literal).
    static const char* const ok[] = {"ws",
                                     "u",
                                     "utf8",
                                     "fromStd",
                                     "fromUTF8",
                                     "text",
                                     "std::string",
                                     "std::string_view",
                                     "juce::CharPointer_UTF8",
                                     "CharPointer_UTF8"};
    for (const char* o : ok)
        if (name == o)
            return true;
    return false;
}

bool isSetter(const std::string& name)
{
    static const char* const set[] = {"setTitle", "setText", "setButtonText", "setTooltip", "setName", "setHelpText"};
    for (const char* o : set)
        if (name == o)
            return true;
    return false;
}

/// Último componente del identificador cualificado que termina justo antes de `pos`.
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
    return sep == std::string::npos ? full : full.substr(sep + 2); // `juce::String::fromUTF8` -> `fromUTF8`
}

/// Líneas (1-based) donde un literal con no-ASCII cae dentro de un setter de texto de JUCE sin pasar por un
/// convertidor UTF-8 en ninguno de los paréntesis que lo rodean hasta el setter. Cubre `setTitle("Ñ")`,
/// `setTitle("Ñ" + x)`, `setTitle(a ? "Ñ" : "b")` y llamadas partidas en varias líneas.
std::vector<int> rawLiteralLines(const std::string& source)
{
    const std::string s = stripComments(source);
    std::vector<int> lines;
    std::vector<std::size_t> open; // posiciones de los «(» abiertos
    int line = 1;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c == '\n')
            ++line;
        else if (c == '(')
            open.push_back(i);
        else if (c == ')')
        {
            if (!open.empty())
                open.pop_back();
        }
        else if (c == '"' || c == '\'')
        {
            const std::size_t start = i;
            const int startLine = line;
            for (++i; i < s.size() && s[i] != c; ++i)
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
            if (c == '\'' || !hasNonAscii(s.substr(start, i - start)))
                continue;
            // De dentro hacia fuera: si algún paréntesis es un convertidor, vale; si llegamos a un setter, es culpable.
            for (auto it = open.rbegin(); it != open.rend(); ++it)
            {
                const auto name = identBefore(s, *it);
                if (isWrapper(name))
                    break;
                if (isSetter(name))
                {
                    lines.push_back(startLine);
                    break;
                }
            }
        }
    }
    return lines;
}
} // namespace

TEST_CASE("ws292 lint: the scanner catches the shapes of the raw accented literal", "[ws292][lint]")
{
    const auto n = [](const char* code) { return rawLiteralLines(code).size(); };
    CHECK(n("x.setTitle(\"A\xC3\xB1\" \"adir\");") == 1);
    CHECK(n("x.setTitle(\"A\xC3\xB1\" + fromStd(t));") == 1);
    CHECK(n("x.setTitle(\n  c ? \"A\xC3\xB1\" : \"b\");") == 1);
    CHECK(n("x.setTitle(u(\"A\xC3\xB1\") + fromStd(t));") == 0);
    CHECK(n("x.setTitle(ws(c ? \"A\xC3\xB1\" : \"b\"));") == 0);
    CHECK(n("x.setTitle(\"Anadir\");") == 0);
    CHECK(n("x.setTitle(f(\"A\xC3\xB1\"));") == 1); // una llamada desconocida no cuenta como convertidor
}

TEST_CASE("ws292 lint: no raw accented literal goes into a JUCE text setter", "[ws292][lint]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    int offenders = 0;
    for (const auto& dir : {root / "core" / "ui" / "src", root / "core" / "src", root / "free"})
        for (const auto& file : sourcesUnder(dir))
            for (const int n : rawLiteralLines(readAll(file)))
            {
                ++offenders;
                UNSCOPED_INFO(file.string() << ":" << n);
            }
    CHECK(offenders == 0);
}

TEST_CASE("ws292 lint: test sources carry no double-encoded UTF-8 inside string literals", "[ws292][lint]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    // «Ã» (C3 83) seguida de un segundo carácter de la misma familia (C2 xx) es UTF-8 leído como Latin-1 y vuelto a
    // codificar. Se ignoran las líneas de comentario, que lo citan para explicar el síntoma.
    const std::regex doubled("\"[^\"\\n]*\xC3[\x82\x83][\xC2\xC3][\x80-\xBF][^\"\\n]*\"");
    int offenders = 0;
    for (const auto& file : sourcesUnder(root / "core" / "ui" / "tests"))
    {
        std::istringstream lines(readAll(file));
        std::string line;
        int n = 0;
        while (std::getline(lines, line))
        {
            ++n;
            const auto comment = line.find("//");
            const auto code = comment == std::string::npos ? line : line.substr(0, comment);
            if (hasNonAscii(code) && std::regex_search(code, doubled))
            {
                ++offenders;
                UNSCOPED_INFO(file.string() << ":" << n);
            }
        }
    }
    CHECK(offenders == 0);
}
