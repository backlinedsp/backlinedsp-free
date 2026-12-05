#pragma once

// Cola de salida acotada de un cliente (WS-017, ADR-0003): la escribe main y la vacía el hilo escritor del cliente.
// Si se llena, los deltas y medidores se descartan (los mensajes fiables como `result` o `state.full` nunca) y se pide
// un `state.full` nuevo para ese cliente. No es API pública: vive en core/src.

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace backlinedsp
{
/// Cola de salida de un cliente, con mutex interno. @thread push*: main; pop/markSent: hilo escritor del cliente; el
/// resto: cualquiera @owner el servidor del protocolo (una por cliente) @blocking pop: sí (espera con tiempo máximo);
/// el resto no (mutex de duración mínima)
class ClientOutbox
{
public:
    struct Item
    {
        std::string text;
        bool droppable = false;  ///< delta o medidores: se pueden descartar si la cola se llena
        bool closeAfter = false; ///< cerrar la conexión tras enviarlo (o solo cerrar, si `text` está vacío)
    };

    explicit ClientOutbox(std::size_t capacity) : capacity_(capacity)
    {
    }

    /// Encola un mensaje descartable. Devuelve false si se descartó. Si la cola está llena, vacía de ella todo lo
    /// descartable y marca la necesidad de un `state.full`. Mientras esa necesidad siga pendiente, los deltas nuevos se
    /// descartan: el `state.full` los cubre. @thread main
    bool pushDroppable(std::string text)
    {
        std::lock_guard lock(mutex_);
        if (closed_)
            return false;
        if (resyncPending_)
            return false;
        if (items_.size() >= capacity_)
        {
            std::erase_if(items_, [](const Item& item) { return item.droppable; });
            resyncPending_ = true;
            return false;
        }
        items_.push_back({std::move(text), true, false});
        wake_.notify_one();
        return true;
    }

    /// Encola un mensaje que no se puede perder. @thread main o network
    void pushReliable(std::string text, bool closeAfter = false)
    {
        std::lock_guard lock(mutex_);
        if (closed_)
            return;
        items_.push_back({std::move(text), false, closeAfter});
        wake_.notify_one();
    }

    /// ¿Hay que enviar un `state.full`? Lo consume: devuelve true una sola vez por desbordamiento. @thread main
    bool takeResyncRequest()
    {
        std::lock_guard lock(mutex_);
        return std::exchange(resyncPending_, false);
    }

    /// Espera el siguiente mensaje. false = cola cerrada y vacía, o tiempo agotado (`item` sin tocar).
    /// @thread escritor del cliente
    bool pop(Item& item, std::chrono::milliseconds wait)
    {
        std::unique_lock lock(mutex_);
        wake_.wait_for(lock, wait, [&] { return closed_ || (!paused_ && !items_.empty()); });
        if (paused_ || items_.empty())
            return false;
        item = std::move(items_.front());
        items_.pop_front();
        inFlight_ = true;
        return true;
    }

    /// El escritor terminó de enviar el último mensaje que le dio pop(). @thread escritor del cliente
    void markSent()
    {
        std::lock_guard lock(mutex_);
        inFlight_ = false;
    }

    /// Sin mensajes pendientes ni uno a medio enviar: lo usa stop() para vaciar las colas antes de cerrar.
    bool isIdle() const
    {
        std::lock_guard lock(mutex_);
        return items_.empty() && !inFlight_;
    }

    /// Para tests: el escritor no vacía la cola mientras esté en pausa (simula un cliente lento).
    void setPaused(bool paused)
    {
        {
            std::lock_guard lock(mutex_);
            paused_ = paused;
        }
        wake_.notify_all();
    }

    /// Despierta al escritor y no acepta más mensajes. @thread cualquiera
    void close()
    {
        {
            std::lock_guard lock(mutex_);
            closed_ = true;
        }
        wake_.notify_all();
    }

    bool isClosed() const
    {
        std::lock_guard lock(mutex_);
        return closed_;
    }

    std::size_t size() const
    {
        std::lock_guard lock(mutex_);
        return items_.size();
    }

    std::size_t capacity() const noexcept
    {
        return capacity_;
    }

    void setCapacity(std::size_t capacity)
    {
        std::lock_guard lock(mutex_);
        capacity_ = capacity;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Item> items_;
    std::size_t capacity_;
    bool resyncPending_ = false;
    bool closed_ = false;
    bool paused_ = false;
    bool inFlight_ = false;
};
} // namespace backlinedsp
