// WS-159 (fase a): fuente de procesos del sistema. Windows: una sola llamada a NtQuerySystemInformation
// (SystemProcessInformation) devuelve todos los procesos con su nombre de ejecutable, tiempos de CPU y memoria de
// trabajo, sin abrir ningún proceso ajeno ni pedir permisos (no hace falta elevar; no hay línea de órdenes ni ruta en
// esa estructura). El tiempo total de la máquina sale de GetSystemTimes. Otros sistemas: «no disponible».
// Sólo lee: no abre handles de otros procesos y nunca termina, suspende ni cambia la prioridad de ninguno.

#include "system/ProcessSampler.h"

#include <algorithm>

#if defined(_WIN32)
#include "system/WindowsProcessInfo.h"
#endif

namespace backlinedsp::procmon
{
#if defined(_WIN32)
namespace
{
constexpr ULONG kSystemProcessInformationClass = 5;
constexpr LONG kInfoLengthMismatch = static_cast<LONG>(0xC0000004);

using NtQuerySystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);

std::uint64_t ticks(const FILETIME& t)
{
    return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

std::string toUtf8(const wchar_t* text, int length)
{
    if (length <= 0)
        return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, length, out.data(), bytes, nullptr, nullptr);
    return out;
}

class WindowsProcessSource final : public ProcessSource
{
public:
    WindowsProcessSource()
    {
        if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
            query_ = reinterpret_cast<NtQuerySystemInformationFn>(
                reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQuerySystemInformation")));
    }

    bool supported() const override
    {
        return query_ != nullptr;
    }

    bool read(RawSample& out) override
    {
        if (!query_)
            return false;
        FILETIME idle{}, kernel{}, user{};
        if (!GetSystemTimes(&idle, &kernel, &user))
            return false;
        ULONG needed = 0;
        LONG status = kInfoLengthMismatch;
        for (int attempt = 0; attempt < 4 && status == kInfoLengthMismatch; ++attempt)
        {
            if (buffer_.size() < needed + 65536u) // margen: aparecen procesos entre las dos llamadas
                buffer_.resize(std::max<std::size_t>(buffer_.size(), needed + 65536u));
            status =
                query_(kSystemProcessInformationClass, buffer_.data(), static_cast<ULONG>(buffer_.size()), &needed);
        }
        if (status < 0)
            return false;
        out.processes.clear();
        out.selfPid = GetCurrentProcessId();
        out.totalTicks = ticks(kernel) + ticks(user); // el tiempo de núcleo ya incluye el de reposo
        out.idleTicks = ticks(idle);
        // Sólo se fía de lo que devolvió el sistema, y nunca de más que el tamaño del búfer.
        const std::size_t valid = needed > 0 && needed <= buffer_.size() ? needed : buffer_.size();
        parseSystemProcessInformation(buffer_.data(), valid, out);
        return true;
    }

private:
    NtQuerySystemInformationFn query_ = nullptr;
    std::vector<unsigned char> buffer_; ///< se reutiliza entre lecturas
};
} // namespace

std::size_t parseSystemProcessInformation(const unsigned char* data, std::size_t size, RawSample& out)
{
    std::size_t entries = 0;
    std::size_t offset = 0;
    const auto* end = data + size;
    while (offset + sizeof(SystemProcessInformation) <= size)
    {
        const auto* info = reinterpret_cast<const SystemProcessInformation*>(data + offset);
        ++entries;
        const auto pid = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(info->uniqueProcessId));
        if (pid != 0) // pid 0 = «System Idle Process»: es el reposo, ya contado en idleTicks
        {
            RawProcess p;
            p.pid = pid;
            // El nombre vive en el mismo búfer: si el puntero o la longitud se salen, el nombre queda vacío.
            const auto* name = reinterpret_cast<const unsigned char*>(info->imageName.buffer);
            if (name >= data && name <= end && static_cast<std::size_t>(end - name) >= info->imageName.length)
                p.name = toUtf8(info->imageName.buffer, info->imageName.length / 2);
            if (p.name.empty())
                p.name = "System";
            p.createTime = static_cast<std::uint64_t>(info->createTime.QuadPart);
            p.cpuTicks = static_cast<std::uint64_t>(info->userTime.QuadPart + info->kernelTime.QuadPart);
            p.workingSetBytes = info->workingSetSize;
            out.processes.push_back(std::move(p));
        }
        if (info->nextEntryOffset == 0 || info->nextEntryOffset > size - offset)
            break; // última entrada, o un desplazamiento que sale del búfer
        offset += info->nextEntryOffset;
    }
    return entries;
}

std::unique_ptr<ProcessSource> createPlatformProcessSource()
{
    return std::make_unique<WindowsProcessSource>();
}
#else
namespace
{
/// macOS y demás: sin implementación todavía. El protocolo responde `supported: false`.
class UnsupportedProcessSource final : public ProcessSource
{
public:
    bool supported() const override
    {
        return false;
    }
    bool read(RawSample&) override
    {
        return false;
    }
};
} // namespace

std::unique_ptr<ProcessSource> createPlatformProcessSource()
{
    return std::make_unique<UnsupportedProcessSource>();
}
#endif
} // namespace backlinedsp::procmon
