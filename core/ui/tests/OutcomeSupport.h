#pragma once
// WS-316: apoyo común de los tests que comprueban la respuesta del motor a una orden.
//
// La lista `outcomes` que llena el listener de `ProtocolRackSource` mezcla respuestas a órdenes (`onResult`) y avisos
// del motor (`notice`, tipo "notice"), y la respuesta de una orden puede llegar DESPUÉS del delta de estado que ya
// refleja su efecto (hallazgo WS-307). Por eso un test no debe mirar `outcomes.back()` ni esperar a «un resultado
// cualquiera» (`outcomes.size() >= n`): espera a la respuesta de SU orden, por tipo y desde una marca tomada antes de
// emitirla, y comprueba su código de error. Si falla, vuelca todos los resultados recibidos.
//
// Los resultados se rellenan desde el hilo de la interfaz (`source.update` del `waitFor` del Rig), así que no hay
// carreras al leer `rig.outcomes` desde el test.

#include "backlinedsp/ui/rack/ProtocolRackSource.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::testing
{
/// Todos los resultados recibidos (índice, tipo, id de petición, resultado, código, mensaje), para diagnosticar un
/// fallo.
inline std::string describeOutcomes(const std::vector<ui::CommandOutcome>& outcomes)
{
    std::string text;
    for (std::size_t i = 0; i < outcomes.size(); ++i)
        text += "[" + std::to_string(i) + "] type=" + outcomes[i].type +
                " req=" + std::to_string(outcomes[i].requestId) +
                " result=" + std::to_string(static_cast<int>(outcomes[i].result)) + " code='" + outcomes[i].errorCode +
                "' msg='" + outcomes[i].message + "'\n";
    return text;
}

/// Cuántos resultados de ese tipo hay a partir de la posición `from`.
inline std::size_t countOutcomes(const std::vector<ui::CommandOutcome>& outcomes, std::string_view type,
                                 std::size_t from = 0)
{
    std::size_t n = 0;
    for (std::size_t i = from; i < outcomes.size(); ++i)
        if (outcomes[i].type == type)
            ++n;
    return n;
}

/// WS-318: cuántas RESPUESTAS A ÓRDENES hay a partir de la posición `from`, de cualquier tipo salvo los avisos del
/// motor. Lo que distingue un aviso de una respuesta es `type == "notice"` (lo fija `ProtocolRackSource::onNotice`, que
/// no rellena `requestId`; una respuesta siempre trae el tipo de su orden y el `requestId` de la petición).
inline std::size_t countResponses(const std::vector<ui::CommandOutcome>& outcomes, std::size_t from = 0)
{
    std::size_t n = 0;
    for (std::size_t i = from; i < outcomes.size(); ++i)
        if (outcomes[i].type != "notice")
            ++n;
    return n;
}

/// WS-318: comprueba que desde `from` llegaron EXACTAMENTE `expected` respuestas a órdenes (una más o una menos falla);
/// los avisos del motor no cuentan. Con `expected == 0` es «no salió ninguna orden». Si falla, vuelca todos los
/// resultados. Se cuenta en el momento de la llamada (no espera): el test ya esperó a sus respuestas.
template <typename Rig> void expectResponseCount(Rig& rig, std::size_t from, std::size_t expected)
{
    CAPTURE(describeOutcomes(rig.outcomes));
    INFO("respuestas a ordenes desde la marca " << from << ": se esperaban " << expected << ", llegaron "
                                                << countResponses(rig.outcomes, from));
    CHECK(countResponses(rig.outcomes, from) == expected);
}

/// El primer resultado de ese tipo a partir de `from`, o nullptr.
inline const ui::CommandOutcome* findOutcome(const std::vector<ui::CommandOutcome>& outcomes, std::string_view type,
                                             std::size_t from = 0)
{
    for (std::size_t i = from; i < outcomes.size(); ++i)
        if (outcomes[i].type == type)
            return &outcomes[i];
    return nullptr;
}

/// Espera (con el `waitFor` del Rig, que bombea la fuente) a que lleguen `count` respuestas de la orden `type` desde
/// `from`; al vencer el plazo da el fallo con el volcado de todos los resultados. Devuelve la primera de ellas.
template <typename Rig>
bool waitForOutcome(Rig& rig, std::string_view type, std::size_t from, std::size_t count = 1,
                    std::chrono::milliseconds timeout = std::chrono::milliseconds(15000))
{
    return rig.waitFor([&] { return countOutcomes(rig.outcomes, type, from) >= count; }, timeout);
}

/// Espera a la respuesta de SU orden (`type`, desde `from`) y comprueba que ninguna de las que llegaron trae error.
/// Comprueba también `result == Ok` (todos los usos esperan una orden aceptada). Devuelve una COPIA de la primera
/// respuesta de ese tipo (un puntero a `rig.outcomes` se invalidaría si el vector se reasigna; si no llegó, el REQUIRE
/// termina el caso).
template <typename Rig>
ui::CommandOutcome expectAnswer(Rig& rig, std::string_view type, std::size_t from, std::size_t count = 1,
                                std::chrono::milliseconds timeout = std::chrono::milliseconds(15000))
{
    const bool answered = waitForOutcome(rig, type, from, count, timeout);
    // CAPTURE copia el texto aquí (ya con lo recibido durante la espera), antes del REQUIRE.
    CAPTURE(describeOutcomes(rig.outcomes));
    INFO("se esperaban " << count << " respuesta(s) de " << std::string(type) << " durante " << timeout.count()
                         << " ms; llegaron " << countOutcomes(rig.outcomes, type, from));
    REQUIRE(answered);
    for (std::size_t i = from; i < rig.outcomes.size(); ++i)
        if (rig.outcomes[i].type == type)
        {
            CHECK(rig.outcomes[i].errorCode.empty());
            CHECK(rig.outcomes[i].result == ui::CommandResult::Ok);
        }
    return *findOutcome(rig.outcomes, type, from);
}
} // namespace backlinedsp::testing
