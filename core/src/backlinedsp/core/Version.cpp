#include "backlinedsp/core/Version.h"

namespace backlinedsp::core
{
std::string_view versionString() noexcept
{
    return BACKLINEDSP_VERSION_STRING;
}
} // namespace backlinedsp::core
