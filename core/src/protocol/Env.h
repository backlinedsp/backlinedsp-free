#pragma once

// Variables de entorno sin los avisos de getenv/putenv de MSVC (WS-017). No es API pública: vive en core/src.

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Valor de una variable de entorno ("" si no existe). @thread any @owner devuelve una copia @blocking no
inline std::string getEnv(const char* name)
{
#if defined(_WIN32)
    char* value = nullptr;
    std::size_t size = 0;
    std::string result;
    if (_dupenv_s(&value, &size, name) == 0 && value != nullptr)
        result = value;
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}

/// Fija una variable de entorno del proceso. @thread main @owner el proceso @blocking no
inline void setEnv(const char* name, const std::string& value)
{
#if defined(_WIN32)
    _putenv_s(name, value.c_str());
#else
    ::setenv(name, value.c_str(), 1);
#endif
}

/// Borra una variable de entorno del proceso. @thread main @owner el proceso @blocking no
inline void unsetEnv(const char* name)
{
#if defined(_WIN32)
    _putenv_s(name, ""); // en Windows, un valor vacío borra la variable
#else
    ::unsetenv(name);
#endif
}

/// WS-278: variable cuyo valor es una RUTA, leída sin pérdida: en Windows en UTF-16 (`getEnv` es ANSI y cambia por «?»
/// lo que no está en la página de códigos); en POSIX los bytes tal cual. Los nombres de variable son ASCII. @thread any
/// @owner copia @blocking no
inline std::filesystem::path getEnvPath(const char* name)
{
#if defined(_WIN32)
    const std::wstring wideName(name, name + std::char_traits<char>::length(name));
    wchar_t* value = nullptr;
    std::size_t size = 0;
    std::filesystem::path result;
    if (_wdupenv_s(&value, &size, wideName.c_str()) == 0 && value != nullptr)
        result = std::filesystem::path(std::wstring(value));
    std::free(value);
    return result;
#else
    return std::filesystem::path(getEnv(name));
#endif
}

/// WS-278: fija una variable cuyo valor es una ruta sin pérdida (UTF-16 en Windows). @thread main @owner el proceso
/// @blocking no
inline void setEnvPath(const char* name, const std::filesystem::path& value)
{
#if defined(_WIN32)
    const std::wstring wideName(name, name + std::char_traits<char>::length(name));
    _wputenv_s(wideName.c_str(), value.c_str());
#else
    ::setenv(name, value.c_str(), 1);
#endif
}

/// WS-230 (b): nombre antiguo (`WORKSTAGE_X`) de una variable de ejecución nueva (`BACKLINEDSP_X`); "" si `name` no
/// empieza por `BACKLINEDSP_`. @thread any @owner devuelve una copia @blocking no
inline std::string legacyEnvName(std::string_view name)
{
    constexpr std::string_view kNew = "BACKLINEDSP_";
    if (name.substr(0, kNew.size()) != kNew)
        return {};
    return "WORKSTAGE_" + std::string(name.substr(kNew.size()));
}

/// WS-230 (b): lee una variable de ejecución con su nombre nuevo (`BACKLINEDSP_X`) y, si no está definida o está
/// vacía, con el alias antiguo (`WORKSTAGE_X`). Si están las dos manda la nueva. Es el ÚNICO camino de lectura de las
/// variables de ejecución del producto. @thread any @owner devuelve una copia @blocking no
inline std::string getAppEnv(const char* name)
{
    if (auto value = getEnv(name); !value.empty())
        return value;
    const auto legacy = legacyEnvName(name);
    return legacy.empty() ? std::string() : getEnv(legacy.c_str());
}

/// WS-278: como `getAppEnv` pero para variables cuyo valor es una ruta (nombre nuevo y, si falta, el alias
/// `WORKSTAGE_X`), sin pérdida de caracteres en Windows. Vacía si no está definida. @thread any @owner copia @blocking
/// no
inline std::filesystem::path getAppEnvPath(const char* name)
{
    if (auto value = getEnvPath(name); !value.empty())
        return value;
    const auto legacy = legacyEnvName(name);
    return legacy.empty() ? std::filesystem::path() : getEnvPath(legacy.c_str());
}

/// WS-230 (b): borra la variable de ejecución con su nombre nuevo y con el antiguo (la llave del motor no puede
/// quedarse en el entorno por ninguno de los dos). @thread main @owner el proceso @blocking no
inline void unsetAppEnv(const char* name)
{
    unsetEnv(name);
    if (const auto legacy = legacyEnvName(name); !legacy.empty())
        unsetEnv(legacy.c_str());
}
} // namespace backlinedsp
