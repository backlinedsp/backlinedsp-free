#pragma once

// Estado de los parámetros de una instancia compartido entre hilos (WS-012, ADR-0005 §4): valor normalizado y origen
// del último cambio en un único atómico de 64 bits por parámetro, gesto del plugin por parámetro y un mapa de bits de
// "sucio" que main vacía con take(). Escribir (publish, setPluginGesture) es apto para el hilo de audio: no asigna,
// no bloquea y es noexcept. Varios escritores a la vez sobre el mismo parámetro se resuelven con "gana el último".
// No es API pública.

#include "backlinedsp/params/ParamTypes.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace backlinedsp::plugins_detail
{
/// @thread ver métodos @owner la instancia de plugin @blocking ver métodos
class ParamStateTable
{
public:
    /// Reserva el estado de `count` parámetros, todos a 0 y sin cambios pendientes.
    /// @thread main @owner reserva la memoria @blocking no (asigna)
    explicit ParamStateTable(std::size_t count);

    ParamStateTable(const ParamStateTable&) = delete;
    ParamStateTable& operator=(const ParamStateTable&) = delete;

    /// Número de parámetros. @thread any @owner valor @blocking rt
    [[nodiscard]] std::size_t size() const noexcept
    {
        return count_;
    }

    /// Valor normalizado de la caché; 0 si `index` está fuera de rango. @thread any @owner valor @blocking rt
    [[nodiscard]] float value(std::size_t index) const noexcept;

    /// Guarda valor y origen y marca el parámetro como cambiado. Ignora índices fuera de rango.
    /// @thread any (audio incluido) @owner sin transferencia @blocking rt
    void publish(std::size_t index, float value, ChangeSource source) noexcept;

    /// Guarda el valor sin marcarlo como cambiado (valores iniciales). @thread main @owner sin transferencia
    /// @blocking rt
    void storeQuietly(std::size_t index, float value) noexcept;

    /// Gesto abierto o cerrado por el propio plugin; marca el parámetro como cambiado.
    /// @thread any (audio incluido) @owner sin transferencia @blocking rt
    void setPluginGesture(std::size_t index, bool active) noexcept;

    /// Gesto de un cliente (no llega al plugin); marca el parámetro como cambiado con `source`.
    /// @thread main @owner sin transferencia @blocking rt
    void setClientGesture(std::size_t index, bool active, ChangeSource source) noexcept;

    /// ¿Hay un gesto abierto, del plugin o de un cliente? @thread main @owner valor @blocking rt
    [[nodiscard]] bool gestureActive(std::size_t index) const noexcept;

    /// Vacía los cambios pendientes en `out`, uno por parámetro (el último valor gana). Si `out` se llena, lo que
    /// quede sigue pendiente para la próxima llamada. Devuelve cuántos escribió.
    /// @thread main (consumidor único) @owner escribe en el buffer del llamante @blocking rt
    std::size_t take(std::span<ParamUpdate> out) noexcept;

    /// ¿Hay algún cambio pendiente? (aproximado si otro hilo está escribiendo) @thread any @owner valor @blocking rt
    [[nodiscard]] bool hasPending() const noexcept;

private:
    static std::uint64_t pack(float value, ChangeSource source) noexcept;
    void markDirty(std::size_t index) noexcept;

    const std::size_t count_;
    const std::size_t words_;
    std::unique_ptr<std::atomic<std::uint64_t>[]> slots_; ///< bits 0-31: float; 32-39: ChangeSource
    std::unique_ptr<std::atomic<std::uint8_t>[]> pluginGesture_;
    std::unique_ptr<bool[]> clientGesture_; ///< sólo main
    std::unique_ptr<std::atomic<std::uint64_t>[]> dirty_;

    static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "el hilo de audio necesita atómicos sin lock");
};
} // namespace backlinedsp::plugins_detail
