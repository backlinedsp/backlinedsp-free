#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/i18n/I18n.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr const char* kEnDash = "\xE2\x80\x93"; // «–»

std::string rangeLabel(int first, int last, const char* separator)
{
    if (first == last)
        return std::to_string(first);
    return std::to_string(first) + separator + std::to_string(last);
}

std::string partLabel(const std::string& name, int part, int parts)
{
    if (parts <= 1)
        return name;
    const bool endsWithDigit = !name.empty() && name.back() >= '0' && name.back() <= '9';
    return name + (endsWithDigit ? " · " : " ") +
           std::to_string(part); // «Batería 14 · 1» si el nombre ya acaba en número
}

Bank blank(BankKind kind, int size)
{
    Bank b;
    b.kind = kind;
    b.slots.assign(static_cast<std::size_t>(size), ChannelId{});
    return b;
}
} // namespace

std::vector<ChannelId> Bank::channels() const
{
    std::vector<ChannelId> out;
    for (const auto slot : slots)
        if (slot.isValid())
            out.push_back(slot);
    return out;
}

std::vector<Bank> computeBanks(const std::vector<ChannelView>& channels, int size)
{
    size = std::max(size, 2);
    const int groupMembers = size - 1;
    std::vector<Bank> banks;
    const auto positionOf = [&](ChannelId id)
    {
        for (std::size_t i = 0; i < channels.size(); ++i)
            if (channels[i].id == id)
                return static_cast<int>(i) + 1;
        return 0;
    };
    const auto isGroup = [](const ChannelView& c) { return c.bus && c.busRole == BusRole::Group; };

    // 1) Numerados: los canales de entrada (los que no son bus) en su orden, de seis en seis.
    std::vector<const ChannelView*> inputs;
    for (const auto& c : channels)
        if (!c.bus)
            inputs.push_back(&c);
    for (std::size_t first = 0, n = 1; first < inputs.size(); first += static_cast<std::size_t>(size), ++n)
    {
        auto bank = blank(BankKind::Numbered, size);
        const std::size_t last = std::min(inputs.size(), first + static_cast<std::size_t>(size));
        for (std::size_t i = first; i < last; ++i)
            bank.slots[i - first] = inputs[i]->id;
        const int from = positionOf(inputs[first]->id);
        const int to = positionOf(inputs[last - 1]->id);
        bank.id = "num:" + std::to_string(n);
        bank.label = rangeLabel(from, to, kEnDash);
        bank.spoken = from == to ? i18n::tr("app.rack.bank.spoken", {{"label", std::to_string(from)}})
                                 : i18n::tr("app.rack.bank.spokenRange", {{"from", from}, {"to", to}});
        banks.push_back(std::move(bank));
    }

    // 2) Un banco por grupo con canales: sus miembros (`outBus` = el grupo), de cinco en cinco, y la tira del grupo al
    //    final de cada parte. Un grupo sin canales no tiene banco: su tira va a «Buses».
    std::vector<ChannelId> buses; // los buses de efecto y los grupos sin banco
    for (const auto& g : channels)
    {
        if (!g.bus)
            continue;
        if (!isGroup(g))
        {
            buses.push_back(g.id);
            continue;
        }
        std::vector<ChannelId> members;
        for (const auto& c : channels)
            if (c.id != g.id && c.outBus == g.id)
                members.push_back(c.id);
        if (members.empty())
        {
            buses.push_back(g.id);
            continue;
        }
        const std::string& groupName = g.name; // H2/H4: si choca con otro rótulo de la barra, lleva su número (abajo)
        const int parts = static_cast<int>((members.size() + static_cast<std::size_t>(groupMembers) - 1) /
                                           static_cast<std::size_t>(groupMembers));
        for (int part = 1; part <= parts; ++part)
        {
            auto bank = blank(BankKind::Group, size);
            const std::size_t first = static_cast<std::size_t>(part - 1) * static_cast<std::size_t>(groupMembers);
            const std::size_t last = std::min(members.size(), first + static_cast<std::size_t>(groupMembers));
            for (std::size_t i = first; i < last; ++i)
                bank.slots[i - first] = members[i];
            bank.groupSlot = size - 1;
            bank.slots[static_cast<std::size_t>(bank.groupSlot)] = g.id;
            bank.group = g.id;
            bank.part = part;
            bank.parts = parts;
            bank.id = "grp:" + std::to_string(g.id.value) + ":" + std::to_string(part);
            bank.label = partLabel(groupName, part, parts);
            bank.spoken = i18n::tr("app.rack.bank.spoken", {{"label", bank.label}});
            banks.push_back(std::move(bank));
        }
    }

    // 3) «Buses».
    const int busParts =
        static_cast<int>((buses.size() + static_cast<std::size_t>(size) - 1) / static_cast<std::size_t>(size));
    for (int part = 1; part <= busParts; ++part)
    {
        auto bank = blank(BankKind::Buses, size);
        const std::size_t first = static_cast<std::size_t>(part - 1) * static_cast<std::size_t>(size);
        const std::size_t last = std::min(buses.size(), first + static_cast<std::size_t>(size));
        for (std::size_t i = first; i < last; ++i)
            bank.slots[i - first] = buses[i];
        bank.part = part;
        bank.parts = busParts;
        bank.id = "buses:" + std::to_string(part);
        bank.label = partLabel(i18n::tr("app.rack.bank.buses"), part, busParts);
        bank.spoken = i18n::tr("app.rack.bank.spoken", {{"label", bank.label}});
        banks.push_back(std::move(bank));
    }

    // 4) «Todos».
    Bank all;
    all.kind = BankKind::All;
    all.id = "all";
    all.label = i18n::tr("app.rack.bank.all");
    all.spoken = i18n::tr("app.overview.button");
    banks.push_back(std::move(all));

    // H2/H4 de QA (WS-225): un rótulo de banco de grupo que choca con CUALQUIER otro de la barra (otro grupo con su
    // mismo nombre, un numerado como «1–6», «Buses» o «Todos») lleva el número del grupo («Batería 14», «Todos 14»),
    // para que ningún botón ni nombre accesible se repita. Primero se detectan los choques con los rótulos originales
    // (así los dos grupos de un par cambian) y después se renombra.
    std::vector<bool> clash(banks.size(), false);
    for (std::size_t i = 0; i < banks.size(); ++i)
        if (banks[i].kind == BankKind::Group)
            for (std::size_t j = 0; j < banks.size(); ++j)
                if (j != i && banks[j].label == banks[i].label)
                    clash[i] = true;
    for (std::size_t i = 0; i < banks.size(); ++i)
    {
        if (!clash[i])
            continue;
        auto& b = banks[i];
        const auto it =
            std::find_if(channels.begin(), channels.end(), [&](const ChannelView& c) { return c.id == b.group; });
        const std::string base =
            (it != channels.end() ? it->name : std::string{}) + " " + std::to_string(positionOf(b.group));
        b.label = partLabel(base, b.part, b.parts);
        b.spoken = i18n::tr("app.rack.bank.spoken", {{"label", b.label}});
    }
    return banks;
}

bool needsBankBar(const RackGrid& todayGrid) noexcept
{
    // Con cuatro canales o menos nunca hay barra, aunque la ventana sea tan estrecha que hoy partiría la fila (el dueño
    // pidió bancos para «más de 4»; con 4 las ventanas mínimas de WS-085 siguen como antes).
    return todayGrid.strips.size() > static_cast<std::size_t>(kBankBarMinChannels) &&
           (todayGrid.rows > 1 || todayGrid.scrollHorizontal || todayGrid.belowMinWidth);
}

bool bankBarViable(const LayoutMetrics& m, int areaWidth, int outputs, int size) noexcept
{
    return layoutBankGrid(m, areaWidth - bankBlockWidth(m), 1, outputs, size).stripWidth >= kBankMinStripWidth;
}

int bankTitleWidth(const LayoutMetrics& m, int stripWidth, int titleLeft) noexcept
{
    constexpr int kGap = 4;
    return std::max(0, stripWidth - m.stripPad - m.ctl - kGap - titleLeft);
}

int bankSizeFor(const LayoutMetrics& m, bool touch, int viewWidth, int outputs, int titleLeft) noexcept
{
    if (!touch)
        return kBankSize;
    const auto six = layoutBankGrid(m, viewWidth, 1, outputs, kBankSize);
    return bankTitleWidth(m, six.stripWidth, titleLeft) >= kBankMinTitleWidth ? kBankSize : kBankSizeTouchNarrow;
}

const Bank* findBank(const std::vector<Bank>& banks, const std::string& id) noexcept
{
    for (const auto& b : banks)
        if (b.id == id)
            return &b;
    return nullptr;
}

std::string resolveBankId(const std::vector<Bank>& banks, const std::string& wanted)
{
    if (findBank(banks, wanted) != nullptr)
        return wanted;
    return banks.empty() ? std::string{} : banks.front().id;
}

std::string bankIdOfChannel(const std::vector<Bank>& banks, ChannelId channel)
{
    for (const auto& b : banks)
        if (b.kind != BankKind::All && std::find(b.slots.begin(), b.slots.end(), channel) != b.slots.end())
            return b.id;
    return {};
}

BankActivity activityOf(float peakDb) noexcept
{
    if (!(peakDb == peakDb)) // NaN
        return BankActivity::Silent;
    if (peakDb >= kRedFromDb)
        return BankActivity::Clip;
    return peakDb > kBankSignalFromDb ? BankActivity::Signal : BankActivity::Silent;
}

float maxPeakDb(const std::vector<float>& peaks) noexcept
{
    float peak = kMinDb;
    for (const float p : peaks)
        if (p == p)
            peak = std::max(peak, p);
    return peak;
}

bool BankActivityHold::update(float peakDb, std::int64_t nowMs) noexcept
{
    const auto instant = activityOf(peakDb);
    if (instant == BankActivity::Clip)
        clipUntilMs_ = nowMs + kClipHoldMs;
    const auto next = nowMs < clipUntilMs_ ? BankActivity::Clip : instant;
    const bool changed = next != shown_;
    shown_ = next;
    return changed;
}

BankMarks marksOf(const Bank& bank, const std::vector<ChannelView>& channels)
{
    BankMarks marks;
    for (const auto id : bank.slots)
    {
        if (!id.isValid())
            continue;
        for (const auto& c : channels)
            if (c.id == id)
            {
                marks.mute = marks.mute || c.mute;
                marks.solo = marks.solo || c.solo;
            }
    }
    return marks;
}

std::string markGlyph(const BankMarks& marks)
{
    return marks.solo ? i18n::tr("app.rack.mark.solo") : (marks.mute ? i18n::tr("app.rack.mark.mute") : std::string());
}

std::string bankAccessibleName(const Bank& bank, BankActivity activity, const BankMarks& marks, bool selected)
{
    std::string name = bank.spoken;
    if (bank.kind != BankKind::All)
    {
        switch (activity)
        {
        case BankActivity::Silent:
            name = i18n::tr("app.rack.bank.state.silent", {{"name", name}});
            break;
        case BankActivity::Signal:
            name = i18n::tr("app.rack.bank.state.signal", {{"name", name}});
            break;
        case BankActivity::Clip:
            name = i18n::tr("app.rack.bank.state.clip", {{"name", name}});
            break;
        }
        if (marks.solo)
            name = i18n::tr("app.rack.bank.state.solo", {{"name", name}});
        if (marks.mute)
            name = i18n::tr("app.rack.bank.state.mute", {{"name", name}});
    }
    if (selected)
        name = i18n::tr("app.rack.selected", {{"name", name}});
    return name;
}

int bankBarWidth(const LayoutMetrics& m) noexcept
{
    return m.ctl >= 56 ? 96 : 88;
}

int bankBlockWidth(const LayoutMetrics& m) noexcept
{
    return m.margin + bankBarWidth(m);
}

BankGrid layoutBankGrid(const LayoutMetrics& m, int width, int height, int outputs, int size)
{
    size = std::max(size, 1);
    BankGrid grid;
    grid.outputWidth = outWidth(m, std::min(std::max(outputs, 1), 8));
    const int avail = std::max(0, height - 2 * m.gap);
    grid.rowHeight = avail;
    grid.clientHeight = avail + windowChrome(m);
    grid.contentHeight = std::max(height, 0);
    const int total = width - 2 * m.margin - size * m.gap - grid.outputWidth;
    grid.stripWidth = std::max(total / size, 1);
    int x = m.margin;
    for (int j = 0; j < size; ++j)
    {
        grid.strips.push_back({x, m.gap, grid.stripWidth, grid.rowHeight});
        x += grid.stripWidth + m.gap;
    }
    // La salida va pegada al margen derecho; los píxeles que sobran de repartir el ancho quedan en el hueco previo.
    grid.output = {std::max(x, width - m.margin - grid.outputWidth), m.gap, grid.outputWidth, grid.rowHeight};
    return grid;
}

BankBarLayout layoutBankBar(const LayoutMetrics& m, int width, int height, const std::vector<Bank>& banks)
{
    BankBarLayout layout;
    const int step = m.ctl + m.cardGap;
    const int allH = m.ctl;
    layout.listArea = {0, 0, width, std::max(0, height - allH - m.gap)};
    int y = 0;
    BankKind previous = BankKind::Numbered;
    bool first = true;
    for (const auto& b : banks)
    {
        if (b.kind == BankKind::All)
        {
            layout.buttons.push_back({0, std::max(0, height - allH), width, allH});
            continue;
        }
        if (!first && previous == BankKind::Numbered && b.kind != BankKind::Numbered)
            y += m.gap; // separación entre los numerados y los de grupo (como en la maqueta)
        layout.buttons.push_back({0, y, width, m.ctl});
        y += step;
        previous = b.kind;
        first = false;
    }
    layout.listContentHeight = std::max(0, y - m.cardGap);
    layout.scrolls = layout.listContentHeight > layout.listArea.h;
    return layout;
}
} // namespace backlinedsp::ui
