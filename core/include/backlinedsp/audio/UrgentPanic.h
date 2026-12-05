#pragma once

// WS-179 (c): pánico urgente («PÁNICO funciona siempre»). Las órdenes de pánico llegan por el hilo de red (`panic.set`
// con `on: true`) o por el hilo *midi* (el pedal); si esperasen a main, una operación larga de main (cargar un plugin
// en frío: 1,1 s en WS-107) retrasaría el pánico lo mismo. Con UrgentPanic el hilo que recibe la orden lo pide aquí
// antes de encolarla y el hilo de audio lo lee una vez por bloque: mientras haya peticiones sin confirmar, el grafo
// suena como con el pánico activo (AudioGraph::setPanic(true), misma rampa). Invariante «contado ⇒ aplicado»: main
// confirma cada petición sólo después de haber aplicado y publicado el pánico activo que pidió (setPanic(true)), sea
// cual sea el estado del mapa MIDI o de la conexión en ese momento; desde ahí manda su propio estado. Sólo puede forzar
// el pánico, nunca quitarlo: salir del pánico es siempre una orden explícita de apagar que aplica main. Sin JUCE, sin
// asignaciones y sin candados.

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace backlinedsp
{
/// Peticiones de pánico pendientes de main: dos contadores que sólo crecen. `request()` lo llama quien recibe la orden
/// (antes de encolarla) y `acknowledge()` main cuando ya aplicó el pánico activo que pidió; forced() = hay más
/// peticiones que confirmaciones. Cada request() se empareja con un único acknowledge(). Las confirmaciones nunca pasan
/// de las peticiones, así que un exceso no oculta una petición futura; sí podría adelantar la salida de una pendiente,
/// por eso nadie confirma sin haber aplicado (ADR-0005, enmienda de WS-179).
/// @thread request(): any (red, *midi*, tests); acknowledge()/setApplied(): main; forced()/applied(): any (el audio,
/// una vez por bloque) @owner compartido (shared_ptr) entre el motor, el grafo, el servidor del protocolo y la bandeja
/// MIDI
/// @blocking rt
class UrgentPanic
{
public:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "el hilo de audio no puede esperar un candado");
    static_assert(std::atomic<bool>::is_always_lock_free, "el hilo de audio no puede esperar un candado");

    /// Pide el pánico ya. @thread any @owner sin transferencia @blocking rt
    void request() noexcept
    {
        requested_.fetch_add(1, std::memory_order_seq_cst);
    }

    /// `count` peticiones cuyo pánico activo main ya aplicó. Main fija antes su estado en el grafo
    /// (AudioGraph::setPanic(true)): el audio lee primero las confirmaciones, así que nunca ve un bloque entre
    /// «forzado» y «aplicado». Nunca deja las confirmaciones por encima de las peticiones. @thread main @owner sin
    /// transferencia
    /// @blocking rt
    void acknowledge(std::uint64_t count = 1) noexcept
    {
        auto acknowledged = acknowledged_.load(std::memory_order_seq_cst);
        while (true)
        {
            const auto target = std::min(acknowledged + count, requested_.load(std::memory_order_seq_cst));
            if (target <= acknowledged ||
                acknowledged_.compare_exchange_weak(acknowledged, target, std::memory_order_seq_cst))
                return;
        }
    }

    /// ¿Hay peticiones sin confirmar? Lee primero las confirmaciones: una petición hecha antes de la llamada nunca se
    /// pierde y, si una se confirma justo entre las dos lecturas, sale true un bloque de más (inofensivo).
    /// @thread any @owner valor @blocking rt
    [[nodiscard]] bool forced() const noexcept
    {
        const auto acknowledged = acknowledged_.load(std::memory_order_seq_cst);
        return requested_.load(std::memory_order_seq_cst) > acknowledged;
    }

    /// Estado del pánico que main ya aplicó (lo fija el motor al cambiarlo). Lo lee el pedal MIDI que alterna (Program
    /// Change) para saber si pulsar es activar. @thread main escribe; any lee @owner valor @blocking rt
    void setApplied(bool on) noexcept
    {
        applied_.store(on, std::memory_order_seq_cst);
    }
    /// El último setApplied(). @thread any @owner valor @blocking rt
    [[nodiscard]] bool applied() const noexcept
    {
        return applied_.load(std::memory_order_seq_cst);
    }

    /// Contadores desde que se creó (diagnóstico y tests). @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint64_t requested() const noexcept
    {
        return requested_.load(std::memory_order_seq_cst);
    }
    /// Confirmaciones desde que se creó (diagnóstico y tests). @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint64_t acknowledged() const noexcept
    {
        return acknowledged_.load(std::memory_order_seq_cst);
    }

private:
    std::atomic<std::uint64_t> requested_{0};
    std::atomic<std::uint64_t> acknowledged_{0};
    std::atomic<bool> applied_{false};
};
} // namespace backlinedsp
