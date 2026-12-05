// WS-092: en Linux no se coloca nada (Windows y macOS -WS-242- tienen su archivo). Ver EditorWindowSync.h.

#include "backlinedsp/ui/EditorWindowSync.h"

namespace backlinedsp::ui
{
namespace
{
class NullEditorWindowSync final : public EditorWindowSync
{
public:
    bool placeBelow(std::int64_t, void*) override
    {
        return false;
    }
};
} // namespace

std::shared_ptr<EditorWindowSync> EditorWindowSync::createNative()
{
    return std::make_shared<NullEditorWindowSync>();
}
} // namespace backlinedsp::ui
