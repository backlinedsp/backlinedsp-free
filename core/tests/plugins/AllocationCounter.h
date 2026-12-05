#pragma once

// Contador de asignaciones para la sanity del hilo de audio (WS-012): el ejecutable de tests reemplaza operator
// new/delete globales (AllocationCounter.cpp) y cuenta las llamadas del hilo actual mientras hay un contador armado.
// Cubre el código del host enlazado en el ejecutable (backlinedsp-core, JUCE estático). No ve las asignaciones que un
// plugin hace dentro de su propio binario (su CRT y su heap): eso es cosa del plugin (plugin de tortura, WS-020).

#include <cstdint>

namespace backlinedsp::test
{
/// Arma el contador en el hilo que lo construye y lo desarma al destruirse. @thread el que lo crea
class ScopedAllocationCounter
{
public:
    ScopedAllocationCounter() noexcept;
    ~ScopedAllocationCounter();

    ScopedAllocationCounter(const ScopedAllocationCounter&) = delete;
    ScopedAllocationCounter& operator=(const ScopedAllocationCounter&) = delete;

    /// Llamadas a operator new / delete en este hilo desde que se armó.
    std::uint64_t allocations() const noexcept;
    std::uint64_t deallocations() const noexcept;

private:
    std::uint64_t allocationsAtStart_;
    std::uint64_t deallocationsAtStart_;
    bool previouslyArmed_;
};

/// WS-240: una asignación y su liberación (operator new / delete) que el optimizador no puede quitar, para comprobar
/// que el contador funciona. clang elimina un `new` cuyo resultado no se usa ([expr.new]/10: p. ej.
/// `auto probe = std::make_unique<int>(1);` sin leerlo) y la comprobación contaría 0; MSVC no lo hace.
/// @thread el que llama
void allocateProbe();
} // namespace backlinedsp::test
