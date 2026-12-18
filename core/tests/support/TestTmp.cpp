// WS-250 (a): ver TestTmp.h.
#include "TestTmp.h"

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <cwctype>
#include <process.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace backlinedsp::testing
{
namespace
{
constexpr std::size_t maxRootLength = 120;

int currentPid()
{
#ifdef _WIN32
    return _getpid();
#else
    return static_cast<int>(getpid());
#endif
}

void setEnv(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

fs::path defaultRoot()
{
    return fs::path(BACKLINEDSP_TEST_TMP_ROOT);
}

fs::path normalized(const fs::path& p)
{
    std::error_code ec;
    auto canonical = fs::weakly_canonical(p, ec);
    if (ec)
        canonical = p;
    return canonical.lexically_normal();
}

bool sameComponent(const fs::path& a, const fs::path& b)
{
#ifdef _WIN32
    const auto& x = a.native();
    const auto& y = b.native();
    if (x.size() != y.size())
        return false;
    for (std::size_t i = 0; i < x.size(); ++i)
        if (std::towlower(x[i]) != std::towlower(y[i]))
            return false;
    return true;
#else
    return a == b;
#endif
}

/// La inicialización estática: corre antes de `main` y deja el entorno del proceso (y el de sus hijos) apuntando a
/// `sys`.
struct Redirect
{
    Redirect()
    {
        const auto sys = testTmpSys();
        std::error_code ec;
        fs::create_directories(sys, ec);
        const auto text = sys.string();
        for (const char* name : {"TMP", "TEMP", "TMPDIR", "TEMPDIR"})
            setEnv(name, text);
    }
};

#ifndef BACKLINEDSP_TEST_TMP_NO_REDIRECT // sólo para la mutación de la evidencia de WS-250
const Redirect redirect;
#endif
} // namespace

bool isInside(const fs::path& path, const fs::path& root)
{
    const auto p = normalized(path);
    const auto r = normalized(root);
    auto pi = p.begin();
    for (auto ri = r.begin(); ri != r.end(); ++ri, ++pi)
    {
        if (ri->empty()) // «a/b/» termina en un componente vacío
            break;
        if (pi == p.end() || !sameComponent(*pi, *ri))
            return false;
    }
    return true;
}

fs::path testTmpRoot()
{
    const char* requested = std::getenv("BACKLINEDSP_TEST_TMP");
    fs::path root = defaultRoot();
    if (requested != nullptr && *requested != '\0')
    {
        if (isInside(fs::path(requested), fs::path(BACKLINEDSP_SOURCE_ROOT)))
            root = fs::path(requested);
        else
            std::fprintf(stderr, "AVISO [WS-250]: BACKLINEDSP_TEST_TMP=%s esta fuera del repositorio; se usa %s\n",
                         requested, root.string().c_str());
    }
    if (root.string().size() > maxRootLength)
        std::fprintf(stderr, "AVISO [WS-250]: la raiz de temporales de test mide mas de %zu caracteres: %s\n",
                     maxRootLength, root.string().c_str());
    return root;
}

fs::path testTmpSys()
{
    return testTmpRoot() / "sys";
}

bool isValidScratchTag(std::string_view tag)
{
    if (tag.empty() || tag.size() > 64)
        return false;
    bool onlyDots = true;
    for (const char c : tag)
    {
        const bool ok = std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '_' || c == '-';
        if (!ok)
            return false;
        if (c != '.')
            onlyDots = false;
    }
    return !onlyDots;
}

bool removeInsideRoot(const fs::path& folder, const fs::path& root)
{
    if (folder.empty() || root.empty())
        return false;
    for (const auto& part : folder)
        if (part == "..")
            return false;
    const auto resolvedFolder = normalized(folder);
    const auto resolvedRoot = normalized(root);
    // Dentro de la raíz y distinta de ella (si la raíz también cabe dentro de la carpeta, son la misma).
    if (!isInside(resolvedFolder, resolvedRoot) || isInside(resolvedRoot, resolvedFolder))
        return false;
    std::error_code ec;
    fs::remove_all(folder, ec); // no sigue enlaces: si «folder» es un enlace, borra el enlace
    return !ec;
}

namespace
{
constexpr int kPortSlots = 36;
constexpr int kPortWindow = 500;
constexpr int kFirstWindowPort = 31000;

/// Intenta bloquear `file` en exclusiva hasta que muera el proceso. El descriptor/handle se deja abierto a propósito.
bool lockForLifetime(const fs::path& file)
{
#ifdef _WIN32
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0 /* sin compartir */, nullptr, OPEN_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle != INVALID_HANDLE_VALUE;
#else
    const int fd = ::open(file.c_str(), O_CREAT | O_RDWR, 0644);
    if (fd < 0)
        return false;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0)
    {
        ::close(fd);
        return false;
    }
    return true;
#endif
}

fs::path gSlotLockFile; ///< archivo de bloqueo de la ventana de este proceso (WS-366)

int claimPortSlot()
{
    // build/<preset>/t -> build/port-slots (compartida por los presets: Free y Pro pueden correr a la vez).
    const auto root = testTmpRoot();
    const auto dir = root.parent_path().parent_path() / "port-slots";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const int start = currentPid() % kPortSlots; // repartir: el hueco recién liberado puede tener puertos en TIME_WAIT
    for (int i = 0; i < kPortSlots; ++i)
    {
        const int slot = (start + i) % kPortSlots;
        const auto file = dir / ("slot-" + std::to_string(slot) + ".lock");
        if (lockForLifetime(file))
        {
            gSlotLockFile = file;
            return slot;
        }
    }
    std::fprintf(stderr,
                 "AVISO [WS-366]: los %d huecos de puertos de test estan ocupados; se usa uno derivado del pid\n",
                 kPortSlots);
    return start;
}
} // namespace

std::uint16_t testPortWindowBase()
{
    static const int slot = claimPortSlot();
    return static_cast<std::uint16_t>(kFirstWindowPort + kPortWindow * slot);
}

bool testPortWindowIsExclusive()
{
    (void)testPortWindowBase();
    if (gSlotLockFile.empty()) // hueco de respaldo por pid: no hay bloqueo que comprobar
        return false;
    // Pedir de nuevo el mismo bloqueo desde este mismo proceso debe fallar mientras el nuestro siga vivo.
    return !lockForLifetime(gSlotLockFile);
}

ScratchDir::ScratchDir(std::string_view tag)
{
    if (!isValidScratchTag(tag))
        throw std::invalid_argument("ScratchDir: etiqueta no valida (sin separadores, '..' ni rutas): " +
                                    std::string(tag));
    static std::atomic<unsigned> counter{0};
    root_ = testTmpRoot();
    std::error_code ec;
    fs::create_directories(root_, ec);
    for (;;)
    {
        const auto name = std::string(tag) + "-" + std::to_string(currentPid()) + "-" + std::to_string(counter++);
        auto candidate = root_ / name;
        if (fs::create_directory(candidate, ec)) // false si ya existe (PID reutilizado tras un aborto)
        {
            path_ = candidate;
            return;
        }
        if (ec) // error real (permisos, disco): no se reintenta sin fin ni se queda con una ruta que no creó
            throw std::runtime_error("ScratchDir: no se pudo crear " + candidate.string() + ": " + ec.message());
    }
}

ScratchDir::~ScratchDir()
{
    if (!path_.empty())
        removeInsideRoot(path_, root_);
}

fs::path ScratchDir::folder(std::string_view name) const
{
    const fs::path relative{std::string(name)};
    if (name.empty() || relative.is_absolute() || relative.has_root_name() || relative.has_root_directory())
        throw std::invalid_argument("ScratchDir::folder: la subcarpeta debe ser relativa: " + std::string(name));
    for (const auto& part : relative)
        if (part == "..")
            throw std::invalid_argument("ScratchDir::folder: la subcarpeta no puede llevar '..': " + std::string(name));
    auto sub = path_ / relative;
    std::error_code ec;
    fs::create_directories(sub, ec);
    return sub;
}
} // namespace backlinedsp::testing
