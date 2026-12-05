// WS-123 (UI): fuera de Windows no hay ventanas owned de otro proceso que soltar (macOS: `addChildWindow:`, WS-042).

#include "backlinedsp/ui/OwnedWindows.h"

namespace backlinedsp::ui
{
namespace
{
class NoOwnedWindows final : public OwnedWindows
{
public:
    int release(void*) override
    {
        return 0;
    }
    Recovery recover(void*) override
    {
        return {};
    }
    [[nodiscard]] int held() const override
    {
        return 0;
    }
    void forget() override
    {
    }
    [[nodiscard]] std::vector<std::uint64_t> heldHandles() const override
    {
        return {};
    }
};
} // namespace

std::shared_ptr<OwnedWindows> OwnedWindows::createNative(Scope)
{
    return std::make_shared<NoOwnedWindows>();
}
} // namespace backlinedsp::ui
