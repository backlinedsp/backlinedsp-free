#pragma once

// Cola SPSC lock-free de capacidad fija (ADR-0005 §4): un productor (audio) y un consumidor (main). La memoria se
// reserva en el constructor, en main; tryPush()/tryPop() no asignan, no bloquean y son noexcept. No es API pública.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>

namespace backlinedsp::audio_detail
{
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // relleno por alignas: es justo lo que se busca (head y tail en líneas distintas)
#endif

/// Cola de valores trivialmente copiables. Índices crecientes sin envolver (64 bits) y máscara de potencia de dos.
/// @thread tryPush: productor único (audio); tryPop: consumidor único (main) @owner dueño del buffer @blocking rt
template <typename T> class SpscQueue
{
    static_assert(std::is_trivially_copyable_v<T>, "SpscQueue sólo transporta valores trivialmente copiables");

public:
    /// Reserva al menos `minCapacity` huecos (se redondea a potencia de dos, mínimo 2).
    /// @thread main @owner reserva la memoria @blocking no (asigna)
    explicit SpscQueue(std::size_t minCapacity)
        : capacity_(roundUpToPowerOfTwo(minCapacity)), mask_(capacity_ - 1), slots_(std::make_unique<T[]>(capacity_))
    {
    }

    SpscQueue(const SpscQueue&) = delete;
    SpscQueue& operator=(const SpscQueue&) = delete;

    /// Huecos totales. @thread any @blocking rt
    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return capacity_;
    }

    /// Encola una copia de `value`; false si está llena (el valor se descarta). @thread productor @blocking rt
    bool tryPush(const T& value) noexcept
    {
        const auto tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) >= capacity_)
            return false;
        slots_[tail & mask_] = value;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    /// Desencola en `out`; false si está vacía. @thread consumidor @blocking rt
    bool tryPop(T& out) noexcept
    {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire))
            return false;
        out = slots_[head & mask_];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    /// Elementos pendientes (aproximado si el otro hilo está operando). @thread any @blocking rt
    [[nodiscard]] std::size_t sizeApprox() const noexcept
    {
        return static_cast<std::size_t>(tail_.load(std::memory_order_acquire) - head_.load(std::memory_order_acquire));
    }

private:
    static std::size_t roundUpToPowerOfTwo(std::size_t value) noexcept
    {
        std::size_t result = 2;
        while (result < value)
            result <<= 1;
        return result;
    }

    const std::size_t capacity_;
    const std::size_t mask_;
    std::unique_ptr<T[]> slots_;
    alignas(64) std::atomic<std::uint64_t> head_{0}; ///< lo escribe sólo el consumidor
    alignas(64) std::atomic<std::uint64_t> tail_{0}; ///< lo escribe sólo el productor
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
} // namespace backlinedsp::audio_detail
