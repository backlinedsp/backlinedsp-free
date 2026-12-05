// Proceso hijo de prueba del escáner (WS-013): habla el mismo protocolo que `--scan-worker` pero describe archivos
// sintéticos, sin cargar plugins. Su comportamiento se dirige con la variable de entorno WS_SCAN_FAKE, una lista
// separada por ';' de reglas "acción:nombre-de-archivo":
//
//   crash:<archivo>      std::abort() al describirlo (simula un plugin que tira el proceso)
//   hang:<archivo>       se queda dormido para siempre (simula un cuelgue)
//   error:<archivo>      lanza una excepción (LoadError)
//   notplugin:<archivo>  lista vacía (NotAPlugin)
//   noise:<archivo>      escribe basura en stdout antes de describirlo
//   badmsg:<archivo>:<n> (WS-193) emite antes un mensaje del protocolo con un campo de tipo incorrecto: 1 failure
//                        numérico, 2 lista, 3 objeto, 4 descriptions no es lista, 5 failure nulo
//   slow:<archivo>:<ms>  tarda <ms> milisegundos
//   startfail            termina con código 3 sin llegar a escribir `ready`
//
// Los archivos sin regla se describen con un plugin sintético: formato de la lista, nombre = nombre del archivo sin
// extensión, uid derivado del nombre, fabricante "FakeVendor". Un nombre "Nombre@Fabricante@Version.vst3" fija esos
// tres campos.

#include "backlinedsp/plugins/ScanWorker.h"
#include "protocol/Env.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <crtdbg.h>
#include <stdlib.h>
#endif

namespace
{
namespace fs = std::filesystem;
using namespace backlinedsp;

int g_describeCalls = 0; ///< cuántos archivos ha descrito ya este proceso (= índice del siguiente en la lista)

struct Rule
{
    std::string action;
    std::string file;
    int argument = 0;
};

std::vector<Rule> parseRules(const std::string& text)
{
    std::vector<Rule> rules;
    std::size_t start = 0;
    while (start <= text.size())
    {
        auto end = text.find(';', start);
        if (end == std::string::npos)
            end = text.size();
        const auto item = text.substr(start, end - start);
        start = end + 1;
        if (item.empty())
            continue;
        Rule rule;
        const auto first = item.find(':');
        rule.action = item.substr(0, first);
        if (first != std::string::npos)
        {
            const auto rest = item.substr(first + 1);
            const auto second = rest.find(':');
            rule.file = rest.substr(0, second);
            if (second != std::string::npos)
                rule.argument = std::atoi(rest.c_str() + second + 1);
        }
        rules.push_back(std::move(rule));
    }
    return rules;
}

std::vector<std::string> split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;)
    {
        const auto end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos)
            return parts;
        start = end + 1;
    }
}

std::string uidFor(const std::string& name, PluginFormatId format)
{
    // 32 dígitos hexadecimales estables: el hash del nombre repetido con dos semillas.
    char buffer[40];
    const auto a = std::hash<std::string>{}(name + std::string(toString(format)));
    const auto b = std::hash<std::string>{}(std::string(toString(format)) + "#" + name);
    std::snprintf(buffer, sizeof(buffer), "%016llX%016llX", static_cast<unsigned long long>(a),
                  static_cast<unsigned long long>(b));
    return buffer;
}

std::vector<PluginDescription> describeFake(const std::vector<Rule>& rules, PluginFormatId format, const fs::path& file)
{
    const auto fileName = file.filename().string();
    const int callIndex = g_describeCalls++; // índice del archivo en la lista (el hijo los describe en orden)
    for (const auto& rule : rules)
    {
        if (rule.file != fileName)
            continue;
        if (rule.action == "crash")
        {
#if defined(_WIN32)
            _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
            std::abort();
        }
        if (rule.action == "hang")
            for (;;)
                std::this_thread::sleep_for(std::chrono::seconds(1));
        if (rule.action == "error")
            throw std::runtime_error("error simulado");
        if (rule.action == "notplugin")
            return {};
        if (rule.action == "noise")
            std::cout << "basura de un plugin sin salto de linea" << std::flush;
        if (rule.action == "badmsg")
        {
            // WS-193: antes del resultado real emite un mensaje del protocolo para este archivo con un campo de tipo
            // incorrecto; el resultado real que llega después se ignora (el archivo ya está resuelto).
            static const char* const kBodies[] = {
                R"({"file":%d,"failure":42})",          // 1: failure numérico
                R"({"file":%d,"failure":["crashed"]})", // 2: failure lista
                R"({"file":%d,"failure":{"a":1}})",     // 3: failure objeto
                R"({"file":%d,"descriptions":5})",      // 4: descriptions no es lista
                R"({"file":%d,"failure":null})",        // 5: failure nulo
            };
            if (rule.argument >= 1 && rule.argument <= 5)
            {
                char body[96];
                std::snprintf(body, sizeof(body), kBodies[rule.argument - 1], callIndex);
                std::cout << "WSSCAN " << body << '\n' << std::flush;
            }
        }
        if (rule.action == "slow")
            std::this_thread::sleep_for(std::chrono::milliseconds(rule.argument));
    }

    const auto stem = file.stem().string();
    const auto parts = split(stem, '@');
    PluginDescription description;
    description.ref.format = format;
    description.ref.name = parts[0];
    description.ref.vendor = parts.size() > 1 ? parts[1] : "FakeVendor";
    description.ref.version = parts.size() > 2 ? parts[2] : "1.0.0";
    description.ref.uid = uidFor(stem, format);
    description.category = "Fx";
    description.numInputs = 2;
    description.numOutputs = 2;
    description.hasEditor = true;
    description.acceptsMidi = false;
    return {description};
}
} // namespace

int main(int argc, char** argv)
{
    fs::path list;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg.rfind("--scan-list=", 0) == 0)
            list = fs::path(std::u8string(arg.begin() + 12, arg.end()));
    }

    const auto env = backlinedsp::getEnv("WS_SCAN_FAKE");
    const auto rules = parseRules(env);
    for (const auto& rule : rules)
        if (rule.action == "startfail")
            return 3;

    return runScanWorkerWith(list, std::cout, [&](PluginFormatId format, const fs::path& file)
                             { return describeFake(rules, format, file); });
}
