// WS-023: ancla de backlinedsp-juce. Las fuentes reales (los módulos de JUCE) las aporta la propia biblioteca al
// enlazar los módulos en PRIVATE; este archivo sólo evita una biblioteca sin fuentes propias. Ver
// cmake/BacklineDSPJuce.cmake.
namespace backlinedsp::detail
{
extern const int juceAnchor;
const int juceAnchor = 1;
} // namespace backlinedsp::detail
