#include "backlinedsp/ui/rack/ProcessesModel.h"

namespace backlinedsp::ui::procs
{
// WS-261: lo único que queda en core de la lógica de «Procesos» es la cadena del protocolo; la presentación (textos,
// orden estable, coincidencias con los cortes) es de la edición de pago.
const char* sortKey(ProcessSort sort) noexcept
{
    return sort == ProcessSort::Memory ? "memory" : "cpu";
}
} // namespace backlinedsp::ui::procs
