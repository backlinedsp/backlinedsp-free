#pragma once

// Proyección en claro de los parámetros de una instancia para `plugins[].params` de la sesión (ADR-0004 §5, WS-015):
// id estable, nombre, valor normalizado y texto. El blob de estado manda; la proyección sirve para diff, sustitución
// y recall selectivo. Independiente del formato: sólo usa ParameterModel. No es API pública.

#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/session/SessionModel.h"

#include <cstddef>
#include <string>
#include <vector>

namespace backlinedsp::plugins_detail
{
/// WS-264 (a): textos que el plugin no supo dar al proyectar (lanzó en valueToText): cuántos y el texto de la primera
/// excepción. @thread main @owner valor @blocking no
struct ProjectionTextFailures
{
    std::size_t count = 0;
    std::string firstError;
};

/// Parámetros que entran en la proyección: automatizables y que no son salidas del plugin (ReadOnly) ni su bypass
/// propio (el host guarda su bypass aparte). Llama al plugin para el texto de cada uno; WS-264 (a): si lanza, ese
/// parámetro lleva el texto de reserva ("%.3f" del valor normalizado) y, con `failures`, se cuenta ahí. Nunca deja
/// salir una excepción de valueToText. @thread main @owner devuelve una copia @blocking sí (valueToText llama al
/// plugin)
std::vector<ParamProjection> projectParameters(const ParameterModel& model, ProjectionTextFailures* failures = nullptr);
} // namespace backlinedsp::plugins_detail
