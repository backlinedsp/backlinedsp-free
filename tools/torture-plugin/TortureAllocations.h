#pragma once

// Contador de asignaciones del propio plugin (WS-020). Este DLL reemplaza operator new/delete (TortureAllocations.cpp),
// así que ve las asignaciones de su código y de su copia de JUCE; el contador de los tests del host no las ve (otro
// módulo).

#include <cstdint>

namespace backlinedsp::torture
{
/// Cuenta las asignaciones del hilo que lo crea mientras vive. @thread el que lo crea (audio)
class ScopedProcessAllocationCount
{
public:
    ScopedProcessAllocationCount() noexcept;
    ~ScopedProcessAllocationCount();

    ScopedProcessAllocationCount(const ScopedProcessAllocationCount&) = delete;
    ScopedProcessAllocationCount& operator=(const ScopedProcessAllocationCount&) = delete;
};

/// Asignaciones acumuladas hechas dentro de ScopedProcessAllocationCount (todos los hilos). @thread any
std::uint64_t processAllocationTotal() noexcept;
} // namespace backlinedsp::torture
