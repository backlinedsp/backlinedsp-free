// Reemplazo de operator new/delete del DLL del plugin de tortura (WS-020). Delega en malloc/free (o en la versión
// alineada) y sólo cuenta cuando el hilo tiene un ScopedProcessAllocationCount vivo. El estado por hilo es POD
// inicializado en constante: leerlo dentro de operator new no reentra ni asigna.

#include "TortureAllocations.h"

#include <atomic>
#include <cstdlib>
#include <new>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace
{
thread_local bool tCounting = false;
std::atomic<std::uint64_t> gTotal{0};

void count() noexcept
{
    if (tCounting)
        gTotal.fetch_add(1, std::memory_order_relaxed);
}

void* allocate(std::size_t size)
{
    count();
    if (void* pointer = std::malloc(size == 0 ? 1 : size))
        return pointer;
    throw std::bad_alloc();
}

void* allocateAligned(std::size_t size, std::align_val_t alignment)
{
    count();
    const auto align = static_cast<std::size_t>(alignment);
#if defined(_MSC_VER)
    if (void* pointer = _aligned_malloc(size == 0 ? 1 : size, align))
        return pointer;
#else
    const auto rounded = ((size == 0 ? 1 : size) + align - 1) / align * align;
    if (void* pointer = std::aligned_alloc(align, rounded))
        return pointer;
#endif
    throw std::bad_alloc();
}

void freeAligned(void* pointer) noexcept
{
#if defined(_MSC_VER)
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}
} // namespace

namespace backlinedsp::torture
{
ScopedProcessAllocationCount::ScopedProcessAllocationCount() noexcept
{
    tCounting = true;
}

ScopedProcessAllocationCount::~ScopedProcessAllocationCount()
{
    tCounting = false;
}

std::uint64_t processAllocationTotal() noexcept
{
    return gTotal.load(std::memory_order_relaxed);
}
} // namespace backlinedsp::torture

void* operator new(std::size_t size)
{
    return allocate(size);
}

void* operator new[](std::size_t size)
{
    return allocate(size);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    return allocateAligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return allocateAligned(size, alignment);
}

void operator delete(void* pointer) noexcept
{
    std::free(pointer);
}

void operator delete[](void* pointer) noexcept
{
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept
{
    std::free(pointer);
}

void operator delete[](void* pointer, std::size_t) noexcept
{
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
