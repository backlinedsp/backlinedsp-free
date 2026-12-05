#pragma once

// Líneas de retardo del PDC y del bypass (ADR-0006 §4 y §5, anexo I). Las posee AudioGraph (en pools con clave estable
// y retiro por generación) para que su contenido sobreviva a las recompilaciones; los CompiledGraph sólo guardan
// punteros prestados. No es API pública.

#include "backlinedsp/graph/Rack.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace backlinedsp::graph_detail
{
/// Anillo planar de capacidad potencia de dos (ADR-0006 anexo F y anexo I). La memoria se reserva en el constructor,
/// en main; process(), write() y read() no asignan.
/// @thread construida y destruida en main; process(), write() y read() en audio @owner DelayLinePool
/// @blocking rt (process, write, read)
class DelayLine
{
public:
    /// Reserva `lanes` anillos de al menos `minCapacity` muestras (redondeado a potencia de dos).
    /// @thread main @owner reserva la memoria @blocking no (asigna)
    DelayLine(int lanes, int minCapacity);

    DelayLine(const DelayLine&) = delete;
    DelayLine& operator=(const DelayLine&) = delete;

    /// Escribe `numSamples` muestras de `src` y deja en `dst` las mismas muestras retrasadas `delay`. Requiere
    /// delay + numSamples <= capacity(); `src` y `dst` no se solapan. Equivale a write() seguido de read().
    /// @thread audio @owner sin transferencia @blocking rt
    void process(const float* const* src, float* const* dst, int numSamples, int delay) noexcept;

    /// Escribe `numSamples` muestras de `src` y avanza. @thread audio @owner sin transferencia @blocking rt
    void write(const float* const* src, int numSamples) noexcept;

    /// Deja en `dst` el último bloque escrito (de `numSamples` muestras) retrasado `delay` muestras. Requiere
    /// delay + numSamples <= capacity(). @thread audio @owner sin transferencia @blocking rt
    void read(float* const* dst, int numSamples, int delay) const noexcept;

    /// Pone el anillo a cero (re-prepare con el callback parado). @thread main @owner sin transferencia @blocking rt
    void clear() noexcept;

    /// Copia en este anillo las últimas min(capacidades) muestras escritas en `other` y sigue escribiendo donde iba
    /// `other`: una línea de toma que creció conserva su contenido (WS-011 c). Las `rampSamples` muestras más viejas de
    /// lo copiado suben de 0 a 1: una lectura más larga que el historial copiado pasa del silencio al contenido con
    /// fundido. Ninguna lectura de hasta capacidad(other) − rampSamples muestras toca esa rampa. Las lanes que sólo
    /// tiene una de las dos quedan como estaban. O(capacidad), sin asignar; el audio la llama una vez, al acabar el
    /// fundido de salida, cuando `other` ya no se escribe y esta aún no.
    /// @thread audio @owner sin transferencia @blocking rt
    void copyHistoryFrom(const DelayLine& other, int rampSamples) noexcept;

    [[nodiscard]] int lanes() const noexcept
    {
        return lanes_;
    }

    [[nodiscard]] int capacity() const noexcept
    {
        return capacity_;
    }

    /// Bytes reservados (medidas del anexo F). @thread any @blocking rt
    [[nodiscard]] std::size_t memoryBytes() const noexcept
    {
        return data_.size() * sizeof(float);
    }

private:
    int lanes_;
    int capacity_;
    std::uint32_t mask_;
    std::uint32_t writePos_ = 0;
    std::vector<float> data_; ///< lanes_ * capacity_
};

/// Clave estable de una línea: la conexión (origen, destino, puerto) y su identidad de contenido (identidad local de
/// los dos extremos, ADR-0006 anexo I). Misma clave en dos generaciones = misma línea y su contenido sigue; si cambia
/// lo que entra en la conexión, cambia la clave y la línea nueva empieza vacía (sin restos de la señal vieja).
/// @thread any @owner valor @blocking rt
struct DelayKey
{
    NodeId from;
    NodeId to;
    InputPort port = InputPort::Main;
    std::uint64_t content = 0;

    friend constexpr auto operator<=>(const DelayKey&, const DelayKey&) noexcept = default;
};

/// Quien proporciona las líneas al compilador: DelayLinePool, con retiro por generación.
/// @thread main @owner AudioGraph @blocking no
class DelayLineProvider
{
public:
    virtual ~DelayLineProvider() = default;

    /// Línea para `key` con `lanes` lanes y al menos `minCapacity` muestras. Si la usa el último grafo publicado (o ya
    /// se pidió en esta compilación) y cabe, devuelve la misma: su contenido sigue. Si no, crea otra vacía y deja la
    /// anterior viva para el grafo que aún la use.
    /// @thread main @owner puntero prestado, válido mientras viva el proveedor @blocking no (asigna)
    virtual DelayLine* acquireDelayLine(const DelayKey& key, int lanes, int minCapacity) = 0;
};

/// Pool de líneas por clave con retiro por generación (ADR-0006 §5, T29). Tras publicar la generación G,
/// markPublished(G) retira las líneas que G no usa y las sustituidas por falta de capacidad. Una línea retirada ya no
/// se reutiliza (un grafo dejó de escribirla y su contenido es viejo) y collect() la destruye cuando
/// liveGeneration() >= G y la cola de grafos retirados está vacía (ADR-0005 §6).
/// @thread main @owner AudioGraph @blocking no
class DelayLinePool final : public DelayLineProvider
{
public:
    DelayLine* acquireDelayLine(const DelayKey& key, int lanes, int minCapacity) override;

    /// Se publicó la generación `generation` con las líneas pedidas desde la publicación anterior. Las demás y las
    /// sustituidas quedan retiradas en `generation`. @thread main @owner sin transferencia @blocking no (asigna)
    void markPublished(std::uint64_t generation);

    /// Destruye las líneas retiradas en una generación <= `liveGeneration`. El llamante leyó liveGeneration() y
    /// después vació la cola de grafos retirados. Devuelve cuántas destruyó.
    /// @thread main @owner destruye @blocking no
    std::size_t collect(std::uint64_t liveGeneration);

    /// Destruye todas las líneas. Sólo sin grafos que las referencien (callback parado y sin grafos publicados).
    /// @thread main @owner destruye @blocking no
    void clear();

    /// Pone a cero todas las líneas sin destruirlas (re-prepare). @thread main, callback parado @blocking no
    void silence() noexcept;

    /// Ninguna línea vigente se reutiliza en la próxima compilación: pasan a sustituidas y se retiran en la próxima
    /// publicación. Re-prepare con el callback parado (ADR-0006 anexo B: "vaciar delayPool y bypassPool"): no hay
    /// audio que conservar y así las líneas nuevas tienen la capacidad del tamaño de bloque nuevo.
    /// @thread main, callback parado @owner sin transferencia @blocking no (asigna)
    void retireAll();

    /// Líneas vigentes (una por clave). @thread main @blocking no
    [[nodiscard]] std::size_t lineCount() const noexcept
    {
        return lines_.size();
    }

    /// Líneas sustituidas o retiradas que aún no se han destruido. @thread main @blocking no
    [[nodiscard]] std::size_t retiringCount() const noexcept
    {
        return replaced_.size() + retiring_.size();
    }

    /// Bytes de las líneas vigentes, sustituidas y retiradas. @thread main @blocking no
    [[nodiscard]] std::size_t memoryBytes() const noexcept;

    /// Línea vigente de `key` o nullptr. @thread main @owner puntero prestado @blocking no
    [[nodiscard]] DelayLine* find(const DelayKey& key) const noexcept;

    /// Línea vigente de la conexión (from, to, port) con cualquier identidad de contenido, o nullptr (tests, T29).
    /// @thread main @owner puntero prestado @blocking no
    [[nodiscard]] DelayLine* findConnection(NodeId from, NodeId to, InputPort port) const noexcept;

    /// ¿`line` sigue viva (vigente, sustituida o retirada sin destruir)? Para los tests de retiro (T29).
    /// @thread main @blocking no
    [[nodiscard]] bool owns(const DelayLine* line) const noexcept;

private:
    struct Entry
    {
        std::unique_ptr<DelayLine> line;
        bool used = false; ///< pedida desde la última publicación
    };
    struct Retired
    {
        std::uint64_t generation = 0;
        std::unique_ptr<DelayLine> line;
    };

    std::map<DelayKey, Entry> lines_;
    std::vector<std::unique_ptr<DelayLine>> replaced_; ///< sustituidas desde la última publicación
    std::vector<Retired> retiring_;
};

/// Menor potencia de dos >= value (mínimo 1). @thread any @blocking rt
[[nodiscard]] constexpr std::uint32_t nextPowerOfTwo(std::uint32_t value) noexcept
{
    std::uint32_t result = 1;
    while (result < value)
        result <<= 1;
    return result;
}
} // namespace backlinedsp::graph_detail
