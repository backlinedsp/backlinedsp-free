#pragma once

// WS-159: disposición de SYSTEM_PROCESS_INFORMATION (ntdll) y su lectura acotada. Sólo Windows. Se separa para poder
// probar el recorrido del búfer con datos sintéticos. No es API pública.

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "system/ProcessSampler.h"

#include <cstddef>

namespace backlinedsp::procmon
{
// Disposición documentada hasta WorkingSetSize; el sistema añade campos después, por eso se avanza con NextEntryOffset
// y no con sizeof.
struct UnicodeString
{
    USHORT length;
    USHORT maximumLength;
    PWSTR buffer;
};

struct SystemProcessInformation
{
    ULONG nextEntryOffset;
    ULONG numberOfThreads;
    LARGE_INTEGER workingSetPrivateSize;
    ULONG hardFaultCount;
    ULONG numberOfThreadsHighWatermark;
    ULONGLONG cycleTime;
    LARGE_INTEGER createTime;
    LARGE_INTEGER userTime;
    LARGE_INTEGER kernelTime;
    UnicodeString imageName;
    LONG basePriority;
    HANDLE uniqueProcessId;
    HANDLE inheritedFromUniqueProcessId;
    ULONG handleCount;
    ULONG sessionId;
    ULONG_PTR uniqueProcessKey;
    SIZE_T peakVirtualSize;
    SIZE_T virtualSize;
    ULONG pageFaultCount;
    SIZE_T peakWorkingSetSize;
    SIZE_T workingSetSize;
};

/// Recorre `size` bytes de SystemProcessInformation y añade los procesos a `out.processes`. Nunca lee fuera de
/// `[data, data + size)`: una entrada truncada, un desplazamiento fuera de rango o un nombre cuyo puntero cae fuera
/// del búfer cortan el recorrido (o dejan el nombre vacío) sin fallar. Devuelve cuántas entradas leyó.
/// @thread any @blocking no
std::size_t parseSystemProcessInformation(const unsigned char* data, std::size_t size, RawSample& out);
} // namespace backlinedsp::procmon
#endif
