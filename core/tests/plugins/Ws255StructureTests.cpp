// WS-255 (C2) · Test estructural: lee los fuentes de los tests (y los scripts de tools/soak) y falla si algún archivo
// que apunta a las carpetas de plugins reales no pasa por la lista de plugins gratuitos
// (core/tests/support/RealPluginAllowList.h), o si nombra el archivo .vst3/.clap de un plugin que no está en ella.
//
// Reglas, sobre las líneas de código (se ignoran los comentarios):
//  1. Un archivo que menciona una carpeta de plugins reales («Common Files», WS_PLUGIN_TESTS_VST3_DIR/_CLAP_DIR) debe
//     usar `real_plugins` (allowed, allowedVst3, onlyAllowed, rejection...).
//  2. En ese mismo archivo, todo literal «<nombre>.vst3» / «<nombre>.clap» tiene un nombre permitido.
//  3. En tools/soak/*.py ningún plugin de pago (FabFilter, Auburn Sounds, NeuralAmpModeler) fuera de comentarios.
// Excepciones documentadas: tools/spike-host (no es un test: se compila sólo con BACKLINEDSP_BUILD_SPIKES=ON y recibe
// el nombre por la línea de órdenes; hallazgo H2 de la QA de WS-255; no se escanea) y este archivo y
// Ws255AllowListTests.cpp (llevan los controles negativos). Sin plugins, sin ventanas.

#include "../support/RealPluginAllowList.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace real = backlinedsp::test::real_plugins;

namespace
{
std::string trimmed(const std::string& line)
{
    const auto first = line.find_first_not_of(" \t");
    return first == std::string::npos ? std::string() : line.substr(first);
}

/// Líneas de código: sin comentarios completos (// /// * /* #) ni la cola « // …».
std::vector<std::pair<int, std::string>> codeLines(const std::string& text, bool python)
{
    std::vector<std::pair<int, std::string>> lines;
    std::istringstream stream(text);
    std::string line;
    int number = 0;
    while (std::getline(stream, line))
    {
        ++number;
        const auto t = trimmed(line);
        if (t.empty() || t.rfind("//", 0) == 0 || t.rfind("*", 0) == 0 || t.rfind("/*", 0) == 0 ||
            (python && t.rfind("#", 0) == 0))
            continue;
        const auto tail = line.find(python ? "  # " : " // ");
        if (tail != std::string::npos)
            line.resize(tail);
        lines.emplace_back(number, line);
    }
    return lines;
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

/// Plugins que fabrica el propio repositorio para los tests (no son plugins de terceros).
bool isOwnTestPlugin(const std::string& stem)
{
    for (const char* own : {"ws-test", "WS TestPlugin", "WS Thumbnail Probe", "juce"})
        if (stem == own)
            return true;
    return false;
}

/// Violaciones de un archivo, como «archivo:línea: motivo». Función pura (los controles negativos la llaman con texto).
std::vector<std::string> violationsIn(const std::string& name, const std::string& text)
{
    std::vector<std::string> found;
    const bool python = name.size() > 3 && name.compare(name.size() - 3, 3, ".py") == 0;
    const auto lines = codeLines(text, python);
    const auto where = [&](int line) { return name + ":" + std::to_string(line) + ": "; };

    if (python)
    {
        for (const auto& [number, line] : lines)
            for (const char* paid : {"FabFilter", "Auburn", "NeuralAmp", "Renegate"})
                if (contains(line, paid))
                    found.push_back(where(number) + "plugin de pago en un script de soak: " + paid);
        return found;
    }

    bool realFolder = false;
    bool usesList = false;
    int firstFolderLine = 0;
    for (const auto& [number, line] : lines)
    {
        if (contains(line, "Common Files") || contains(line, "WS_PLUGIN_TESTS_VST3_DIR") ||
            contains(line, "WS_PLUGIN_TESTS_CLAP_DIR"))
        {
            realFolder = true;
            if (firstFolderLine == 0)
                firstFolderLine = number;
        }
        if (contains(line, "real_plugins"))
            usesList = true;
    }
    if (!realFolder)
        return found;
    if (!usesList)
        found.push_back(where(firstFolderLine) + "apunta a una carpeta de plugins reales sin pasar por real_plugins");

    for (const auto& [number, line] : lines)
        for (const char* extension : {".vst3", ".clap"})
        {
            const std::string ext = extension;
            for (auto at = line.find(ext); at != std::string::npos; at = line.find(ext, at + 1))
            {
                if (at + ext.size() >= line.size() || line[at + ext.size()] != '"')
                    continue; // no es el final de un literal
                const auto begin = at == 0 ? std::string::npos : line.find_last_of("\"/\\", at - 1);
                const auto from = begin == std::string::npos ? 0 : begin + 1;
                const auto stem = line.substr(from, at - from);
                if (stem.empty())
                    continue; // «name + ".vst3"»: el nombre se comprueba donde se arma
                const auto format = ext == ".clap" ? real::Format::Clap : real::Format::Vst3;
                if (isOwnTestPlugin(stem))
                    continue;
                if (!real::allowed(stem, format))
                    found.push_back(where(number) + "archivo de plugin real fuera de la lista: " + stem + ext);
            }
        }
    return found;
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
} // namespace

TEST_CASE("ws255 structure: no test source loads a real plugin outside the allow list", "[ws255][structure]")
{
    const fs::path root = fs::path(BACKLINEDSP_TEST_FIXTURES_DIR).parent_path().parent_path().parent_path();
    REQUIRE(fs::exists(root / "core" / "tests"));
    std::vector<std::string> violations;
    int scanned = 0;
    for (const char* folder : {"core/tests", "core/ui/tests", "free", "pro", "tools/soak"})
    {
        const auto dir = root / folder;
        if (!fs::exists(dir))
            continue; // no todas las carpetas existen en todos los árboles (p. ej. el público)
        for (const auto& entry : fs::recursive_directory_iterator(dir))
        {
            if (!entry.is_regular_file())
                continue;
            const auto extension = entry.path().extension().string();
            if (extension != ".cpp" && extension != ".h" && extension != ".mm" && extension != ".py")
                continue;
            if (entry.path().filename() == "Ws255StructureTests.cpp" ||
                entry.path().filename() == "Ws255AllowListTests.cpp")
                continue; // llevan los controles negativos (nombres de pago a propósito)
            ++scanned;
            const auto relative = fs::relative(entry.path(), root).generic_string();
            for (const auto& violation : violationsIn(relative, readAll(entry.path())))
                violations.push_back(violation);
        }
    }
    CHECK(scanned > 200); // se leyeron los fuentes de verdad
    for (const auto& violation : violations)
        FAIL_CHECK(violation);
    CHECK(violations.empty());
}

TEST_CASE("ws255 structure: negative control, the scanner flags what it must and ignores what it should",
          "[ws255][structure]")
{
    // Un plugin de pago por ruta real: debe saltar.
    const std::string paid =
        "const auto f = fs::path(\"C:/Program Files/Common Files/VST3\") / \"FabFilter Pro-Q 4.vst3\";\n"
        "format->describeFile(f); real_plugins::allowed(\"x\");\n";
    const auto paidFound = violationsIn("x.cpp", paid);
    REQUIRE(paidFound.size() == 1);
    CHECK(contains(paidFound[0], "FabFilter Pro-Q 4.vst3"));

    // Una carpeta real sin pasar por la lista: debe saltar.
    const auto noList = violationsIn("y.cpp", "const auto d = envOr(\"WS_PLUGIN_TESTS_VST3_DIR\", \"C:/x\");\n"
                                              "format->describeFile(d / \"TDR Nova.vst3\");\n");
    REQUIRE(noList.size() == 1);
    CHECK(contains(noList[0], "real_plugins"));

    // Un CLAP real: ninguno está permitido.
    CHECK(
        violationsIn("z.cpp", "x = \"C:/Program Files/Common Files/CLAP/Something.clap\"; real_plugins::allowed(x);\n")
            .size() == 1);

    // Un script de soak con un plugin de pago.
    CHECK(violationsIn("soak.py", "REAL_POOL = [(\"CLAP\", \"com.FabFilter.Pro-Q.4\")]\n").size() == 1);

    // Lo permitido y los comentarios no saltan.
    CHECK(violationsIn("ok.cpp",
                       "const auto f = fs::path(\"C:/Program Files/Common Files/VST3\") / \"TDR Nova.vst3\";\n"
                       "if (!real_plugins::allowed(f.string())) return;\n"
                       "// \"FabFilter Pro-Q 4.vst3\" y Common Files, sólo en un comentario\n"
                       "x = 1; // \"FabFilter Pro-Q 4.vst3\"\n")
              .empty());
    CHECK(violationsIn("fake.cpp", "const auto f = \"Pro-Q 3.vst3\"; // un nombre falso, sin carpeta real\n").empty());
    CHECK(violationsIn("soak.py", "# FabFilter sólo en un comentario\nREAL_POOL = [(\"VST3\", \"AB\")]\n").empty());
}
