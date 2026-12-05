// Reemplazo de operator new/delete globales del ejecutable de tests (WS-012). Siempre delega en malloc/free (o en la
// versión alineada); sólo cuenta cuando el hilo actual tiene un ScopedAllocationCounter armado. El estado por hilo es
// POD inicializado en constante: leerlo dentro de operator new no reentra ni asigna.

#include "AllocationCounter.h"

#include <cstdlib>
#include <new>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace
{
struct ThreadAllocationState
{
    bool armed;
    std::uint64_t allocations;
    std::uint64_t deallocations;
};

thread_local ThreadAllocationState tState{false, 0, 0};

void countAllocation() noexcept
{
    if (tState.armed)
        ++tState.allocations;
}

void countDeallocation(void* pointer) noexcept
{
    if (pointer != nullptr && tState.armed)
        ++tState.deallocations;
}

void* allocate(std::size_t size) noexcept
{
    countAllocation();
    return std::malloc(size == 0 ? 1 : size);
}

void* allocateAligned(std::size_t size, std::align_val_t alignment) noexcept
{
    countAllocation();
    const auto align = static_cast<std::size_t>(alignment);
#if defined(_MSC_VER)
    return _aligned_malloc(size == 0 ? 1 : size, align);
#else
    const auto rounded = ((size == 0 ? 1 : size) + align - 1) / align * align;
    return std::aligned_alloc(align, rounded);
#endif
}

void freeAligned(void* pointer) noexcept
{
    countDeallocation(pointer);
#if defined(_MSC_VER)
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}
} // namespace

namespace backlinedsp::test
{
ScopedAllocationCounter::ScopedAllocationCounter() noexcept
    : allocationsAtStart_(tState.allocations), deallocationsAtStart_(tState.deallocations),
      previouslyArmed_(tState.armed)
{
    tState.armed = true;
}

ScopedAllocationCounter::~ScopedAllocationCounter()
{
    tState.armed = previouslyArmed_;
}

std::uint64_t ScopedAllocationCounter::allocations() const noexcept
{
    return tState.allocations - allocationsAtStart_;
}

std::uint64_t ScopedAllocationCounter::deallocations() const noexcept
{
    return tState.deallocations - deallocationsAtStart_;
}

void allocateProbe()
{
    int* volatile probe = new int(1); // el puntero escapa por el volatile: el new no se puede eliminar
    delete probe;
}
} // namespace backlinedsp::test

// --- Reemplazos globales ---------------------------------------------------------------------------------------------
void* operator new(std::size_t size)
{
    if (auto* pointer = allocate(size))
        return pointer;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size)
{
    if (auto* pointer = allocate(size))
        return pointer;
    throw std::bad_alloc();
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    return allocate(size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return allocate(size);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    if (auto* pointer = allocateAligned(size, alignment))
        return pointer;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    if (auto* pointer = allocateAligned(size, alignment))
        return pointer;
    throw std::bad_alloc();
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return allocateAligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return allocateAligned(size, alignment);
}

void operator delete(void* pointer) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete[](void* pointer) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete[](void* pointer, std::size_t) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete(void* pointer, const std::nothrow_t&) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t&) noexcept
{
    countDeallocation(pointer);
    std::free(pointer);
}

void operator delete(void* pointer, std::align_val_t) noexcept
{
    freeAligned(pointer);
}

void operator delete[](void* pointer, std::align_val_t) noexcept
{
    freeAligned(pointer);
}

void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept
{
    freeAligned(pointer);
}

void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept
{
    freeAligned(pointer);
}

void operator delete(void* pointer, std::align_val_t, const std::nothrow_t&) noexcept
{
    freeAligned(pointer);
}

void operator delete[](void* pointer, std::align_val_t, const std::nothrow_t&) noexcept
{
    freeAligned(pointer);
}
