#pragma once

// WS-255 · REGLA DEL PROYECTO (2026-11-24): las pruebas con plugins reales usan SÓLO plugins gratuitos.
//
// En el portátil Windows de desarrollo hay plugins que el equipo no tiene comprados o con el trial caducado (FabFilter
// Pro-Q 4 entre ellos). Ningún test protegido por WS_PLUGIN_TESTS carga un plugin real que no esté en esta lista:
// prohibido cualquier FabFilter, los Valhalla de pago (ValhallaDelay, ValhallaPlate, ValhallaVintageVerb,
// ValhallaFutureVerb), Sonnox, Universal Audio (`uaudio_*`), Melda, Cymatics, Auburn Sounds, Splice, Softube, etc.
//
// Ésta es la ÚNICA lista de plugins reales permitidos en los tests (core/tests y core/ui/tests). Todo test que cargue
// un plugin real (describeFile, instantiate o la copia para el escáner real) pasa antes por `allowed()`; un nombre que
// llegue por una variable de entorno (WS_PLUGIN_TESTS_EDITORS, WS086_VST3, WS_PLUGIN_TESTS_CLAP...) y no esté aquí se
// omite con `rejection()`. Añadir un plugin exige confirmar que es gratuito (anotarlo en WS-255).
// Sin JUCE ni Catch2: la usan los dos binarios de tests.

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::test::real_plugins
{
/// TDR Nova (Tokyo Dawn Records), ecualizador dinámico gratuito. Mono y estéreo; editor fijo de 830x598 (no escala lo
/// que pinta: el host lo recorta, WS-126) que tarda 236-290 ms en crearse la primera vez (WS-115).
inline constexpr std::string_view kNova = "TDR Nova";
/// Valhalla Supermassive (Valhalla DSP), reverb y delay gratuito (los demás Valhalla son de pago). Sólo estéreo (2
/// entradas y 2 salidas, como Pro-Q 4); editor de 820x436 (WS-003).
inline constexpr std::string_view kSupermassive = "ValhallaSupermassive";

/// Archivos VST3 permitidos (nombre sin carpeta ni extensión).
inline constexpr std::array<std::string_view, 2> kAllowedVst3{kNova, kSupermassive};
/// Archivos CLAP permitidos: ninguno. Los CLAP instalados en el portátil son de FabFilter y Auburn Sounds (prohibidos);
/// los tests CLAP con plugins reales hacen SKIP en Windows y el formato lo cubre `ws-test.clap`, nuestro CLAP de
/// prueba.
inline constexpr std::array<std::string_view, 0> kAllowedClap{};

enum class Format
{
    Vst3,
    Clap
};

/// Nombre de archivo sin carpeta y sin la extensión `.vst3`/`.clap` (sin distinguir mayúsculas).
inline std::string stem(std::string_view nameOrPath)
{
    const auto slash = nameOrPath.find_last_of("/\\");
    std::string name(slash == std::string_view::npos ? nameOrPath : nameOrPath.substr(slash + 1));
    for (const std::string_view extension : {std::string_view(".vst3"), std::string_view(".clap")})
        if (name.size() > extension.size())
        {
            const auto tail = name.substr(name.size() - extension.size());
            if (std::equal(tail.begin(), tail.end(), extension.begin(), extension.end(),
                           [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; }))
                name.resize(name.size() - extension.size());
        }
    return name;
}

/// ¿Puede un test cargar este plugin? `nameOrPath`: «TDR Nova», «TDR Nova.vst3» o la ruta completa.
inline bool allowed(std::string_view nameOrPath, Format format = Format::Vst3)
{
    const auto name = stem(nameOrPath);
    const auto same = [&](std::string_view candidate)
    {
        return std::equal(
            name.begin(), name.end(), candidate.begin(), candidate.end(), [](char a, char b)
            { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
    };
    if (format == Format::Clap)
        return std::any_of(kAllowedClap.begin(), kAllowedClap.end(), same);
    return std::any_of(kAllowedVst3.begin(), kAllowedVst3.end(), same);
}

/// Motivo para el SKIP o el registro de un plugin que no está en la lista.
inline std::string rejection(std::string_view nameOrPath)
{
    return "WS-255: \"" + stem(nameOrPath) +
           "\" no está en la lista de plugins gratuitos permitidos (core/tests/support/RealPluginAllowList.h): no se "
           "carga";
}

/// Los de `names` que están en la lista (en su orden); los demás van a `rejected` si no es nulo.
inline std::vector<std::string> onlyAllowed(const std::vector<std::string>& names, Format format = Format::Vst3,
                                            std::vector<std::string>* rejected = nullptr)
{
    std::vector<std::string> kept;
    for (const auto& name : names)
        if (allowed(name, format))
            kept.push_back(name);
        else if (rejected != nullptr)
            rejected->push_back(name);
    return kept;
}

/// Los VST3 permitidos como `std::string` (para las listas por defecto de los tests).
inline std::vector<std::string> allowedVst3()
{
    return std::vector<std::string>(kAllowedVst3.begin(), kAllowedVst3.end());
}
} // namespace backlinedsp::test::real_plugins
