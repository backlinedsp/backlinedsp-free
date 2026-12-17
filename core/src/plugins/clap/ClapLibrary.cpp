// Carga de binarios CLAP (WS-014): ver ClapLibrary.h.

#include "plugins/clap/ClapLibrary.h"
#include "protocol/EngineTexts.h"

#include <clap/entry.h>
#include <clap/factory/plugin-factory.h>
#include <clap/version.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#else
#include <dlfcn.h>
#endif

namespace backlinedsp::plugins_detail
{
namespace
{
namespace fs = std::filesystem;

/// Registro de binarios cargados: ruta normalizada -> biblioteca viva. El mutex sólo protege el mapa (main y, en los
/// tests, hilos que destruyen instancias); nunca se toma en el hilo de audio.
struct Registry
{
    std::mutex mutex;
    std::map<std::string, std::weak_ptr<ClapLibrary>> loaded;
};

Registry& registry()
{
    static Registry instance;
    return instance;
}

std::string utf8Of(const fs::path& path)
{
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

std::string keyOf(const fs::path& file)
{
    std::error_code ec;
    auto canonical = fs::weakly_canonical(file, ec);
    if (ec)
        canonical = file.lexically_normal();
    auto key = utf8Of(canonical);
    std::replace(key.begin(), key.end(), '\\', '/');
#if defined(_WIN32)
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return key;
}

#if defined(_WIN32)
std::string lastErrorText()
{
    return "error " + std::to_string(static_cast<unsigned long>(GetLastError()));
}
#endif
} // namespace

std::shared_ptr<ClapLibrary> ClapLibrary::open(const fs::path& file, std::string& error, bool* notAPlugin)
{
    if (notAPlugin != nullptr)
        *notAPlugin = false;
    auto& reg = registry();
    const auto key = keyOf(file);
    {
        const std::lock_guard lock(reg.mutex);
        if (const auto it = reg.loaded.find(key); it != reg.loaded.end())
            if (auto alive = it->second.lock())
                return alive;
    }
    // La carga va fuera del mutex: si falla, el destructor de `library` lo toma para limpiar el registro.

    std::shared_ptr<ClapLibrary> library(new ClapLibrary());
    library->path_ = file;
    library->key_ = key;

#if defined(_WIN32)
    // Sin cuadros de diálogo del sistema si falta una DLL dependiente: el error vuelve como texto.
    DWORD previousMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previousMode);
    auto* module = LoadLibraryW(file.wstring().c_str());
    SetThreadErrorMode(previousMode, nullptr);
    if (module == nullptr)
    {
        error = engine_texts::loaderClapBinary(lastErrorText());
        return nullptr;
    }
    library->handle_ = module;
    library->entry_ = reinterpret_cast<const clap_plugin_entry*>(GetProcAddress(module, "clap_entry"));
#elif defined(__APPLE__)
    // Revisado, sin compilar ni probar en macOS (WS-014 a): el .clap es un bundle con `clap_entry` como dato exportado.
    const auto utf8 = utf8Of(file);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault, reinterpret_cast<const UInt8*>(utf8.data()), static_cast<CFIndex>(utf8.size()), true);
    CFBundleRef bundle = url != nullptr ? CFBundleCreate(kCFAllocatorDefault, url) : nullptr;
    if (url != nullptr)
        CFRelease(url);
    if (bundle == nullptr || !CFBundleLoadExecutable(bundle))
    {
        if (bundle != nullptr)
            CFRelease(bundle);
        error = engine_texts::loaderClapBundle();
        return nullptr;
    }
    library->handle_ = bundle;
    library->entry_ = static_cast<const clap_plugin_entry*>(CFBundleGetDataPointerForName(bundle, CFSTR("clap_entry")));
#else
    auto* handle = dlopen(utf8Of(file).c_str(), RTLD_LOCAL | RTLD_NOW);
    if (handle == nullptr)
    {
        const char* message = dlerror();
        error = engine_texts::loaderClapBinary(message != nullptr ? message : "?");
        return nullptr;
    }
    library->handle_ = handle;
    library->entry_ = static_cast<const clap_plugin_entry*>(dlsym(handle, "clap_entry"));
#endif

    if (library->entry_ == nullptr)
    {
        if (notAPlugin != nullptr)
            *notAPlugin = true;
        error = engine_texts::loaderClapNoEntry();
        return nullptr; // el destructor descarga el binario
    }
    if (!clap_version_is_compatible(library->entry_->clap_version))
    {
        error = engine_texts::loaderClapVersion(std::to_string(library->entry_->clap_version.major) + "." +
                                                std::to_string(library->entry_->clap_version.minor));
        return nullptr;
    }
    if (library->entry_->init == nullptr || !library->entry_->init(utf8Of(file).c_str()))
    {
        error = engine_texts::loaderClapEntryInit();
        return nullptr;
    }
    library->initialized_ = true;
    if (library->entry_->get_factory != nullptr)
        library->factory_ =
            static_cast<const clap_plugin_factory*>(library->entry_->get_factory(CLAP_PLUGIN_FACTORY_ID));
    const std::lock_guard lock(reg.mutex);
    if (const auto it = reg.loaded.find(key); it != reg.loaded.end())
        if (auto alive = it->second.lock())
            return alive; // otro open() simultáneo ganó; `library` se descarga al salir (init/deinit emparejados)
    reg.loaded[key] = library;
    return library;
}

std::size_t ClapLibrary::openCount()
{
    auto& reg = registry();
    const std::lock_guard lock(reg.mutex);
    return static_cast<std::size_t>(
        std::count_if(reg.loaded.begin(), reg.loaded.end(), [](const auto& entry) { return !entry.second.expired(); }));
}

ClapLibrary::~ClapLibrary()
{
    {
        auto& reg = registry();
        const std::lock_guard lock(reg.mutex);
        if (const auto it = reg.loaded.find(key_); it != reg.loaded.end() && it->second.expired())
            reg.loaded.erase(it);
    }
    unload();
}

void ClapLibrary::unload() noexcept
{
    if (initialized_ && entry_ != nullptr && entry_->deinit != nullptr)
        entry_->deinit();
    initialized_ = false;
    factory_ = nullptr;
    entry_ = nullptr;
    if (handle_ == nullptr)
        return;
#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(handle_));
#elif defined(__APPLE__)
    // CFBundleUnloadExecutable no es fiable con código Objective-C dentro del plugin: se suelta el bundle sin forzar
    // la descarga (lo habitual en los hosts de macOS).
    CFRelease(static_cast<CFBundleRef>(handle_));
#else
    dlclose(handle_);
#endif
    handle_ = nullptr;
}
} // namespace backlinedsp::plugins_detail
