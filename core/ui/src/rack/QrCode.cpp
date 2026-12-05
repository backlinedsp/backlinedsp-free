#include "backlinedsp/ui/rack/QrCode.h"

#include <algorithm>
#include <array>
#include <cstdlib>

// Codificación según ISO/IEC 18004 (modo byte, nivel M, versiones 1 a 10). La estructura sigue la del código de
// referencia público de Nayuki (dominio público en sus notas), reescrita para este proyecto con las tablas del nivel M.

namespace backlinedsp::ui
{
namespace
{
constexpr int kMinVersion = 1;
constexpr int kMaxVersion = 10;

// Nivel M, versiones 1..10 (índice 0 sin uso).
constexpr std::array<int, 11> kEccPerBlock{-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
constexpr std::array<int, 11> kBlocks{-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};

constexpr int kFormatBitsM = 0; // bits de nivel de corrección de errores M en la palabra de formato

bool validVersion(int version) noexcept
{
    return version >= kMinVersion && version <= kMaxVersion;
}

/// Módulos de datos y corrección (todo lo que no es patrón de función) de una versión.
int rawDataModules(int version) noexcept
{
    int result = (16 * version + 128) * version + 64;
    if (version >= 2)
    {
        const int numAlign = version / 7 + 2;
        result -= (25 * numAlign - 10) * numAlign - 55;
        if (version >= 7)
            result -= 36;
    }
    return result;
}

int dataCodewords(int version) noexcept
{
    return rawDataModules(version) / 8 -
           kEccPerBlock[static_cast<std::size_t>(version)] * kBlocks[static_cast<std::size_t>(version)];
}

bool bitOf(std::uint32_t value, int index) noexcept
{
    return ((value >> index) & 1U) != 0;
}

// ---- Reed-Solomon sobre GF(2^8) con el polinomio 0x11D
// ----------------------------------------------------------------

std::uint8_t gfMultiply(std::uint8_t x, std::uint8_t y) noexcept
{
    unsigned z = 0;
    for (int i = 7; i >= 0; --i)
    {
        z = (z << 1) ^ ((z >> 7) * 0x11DU);
        z ^= ((static_cast<unsigned>(y) >> i) & 1U) * x;
    }
    return static_cast<std::uint8_t>(z);
}

std::vector<std::uint8_t> rsDivisor(int degree)
{
    std::vector<std::uint8_t> result(static_cast<std::size_t>(degree), 0);
    result.back() = 1;
    std::uint8_t root = 1;
    for (int i = 0; i < degree; ++i)
    {
        for (std::size_t j = 0; j < result.size(); ++j)
        {
            result[j] = gfMultiply(result[j], root);
            if (j + 1 < result.size())
                result[j] ^= result[j + 1];
        }
        root = gfMultiply(root, 0x02);
    }
    return result;
}

std::vector<std::uint8_t> rsRemainder(const std::vector<std::uint8_t>& data, const std::vector<std::uint8_t>& divisor)
{
    std::vector<std::uint8_t> result(divisor.size(), 0);
    for (const std::uint8_t b : data)
    {
        const std::uint8_t factor = static_cast<std::uint8_t>(b ^ result.front());
        result.erase(result.begin());
        result.push_back(0);
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] ^= gfMultiply(divisor[i], factor);
    }
    return result;
}

// ---- Matriz
// ------------------------------------------------------------------------------------------------------------

class Builder
{
public:
    Builder(int version, const std::vector<std::uint8_t>& dataWords)
        : version_(version), size_(17 + 4 * version), modules_(static_cast<std::size_t>(size_ * size_), 0),
          function_(modules_.size(), 0)
    {
        drawFunctionPatterns();
        drawCodewords(addEccAndInterleave(dataWords));

        int bestMask = 0;
        int bestPenalty = 0;
        for (int mask = 0; mask < 8; ++mask)
        {
            applyMask(mask);
            drawFormatBits(mask);
            const int score = penalty();
            if (mask == 0 || score < bestPenalty)
            {
                bestMask = mask;
                bestPenalty = score;
            }
            applyMask(mask); // la máscara es una involución: aplicarla de nuevo la quita
        }
        mask_ = bestMask;
        applyMask(mask_);
        drawFormatBits(mask_);
    }

    QrMatrix take()
    {
        QrMatrix out;
        out.version = version_;
        out.size = size_;
        out.mask = mask_;
        out.modules = std::move(modules_);
        return out;
    }

private:
    bool get(int x, int y) const
    {
        return modules_[static_cast<std::size_t>(y * size_ + x)] != 0;
    }

    void set(int x, int y, bool dark)
    {
        modules_[static_cast<std::size_t>(y * size_ + x)] = dark ? 1 : 0;
    }

    void setFunction(int x, int y, bool dark)
    {
        set(x, y, dark);
        function_[static_cast<std::size_t>(y * size_ + x)] = 1;
    }

    bool isFunction(int x, int y) const
    {
        return function_[static_cast<std::size_t>(y * size_ + x)] != 0;
    }

    void drawFunctionPatterns()
    {
        for (int i = 0; i < size_; ++i) // patrones de sincronía
        {
            setFunction(6, i, i % 2 == 0);
            setFunction(i, 6, i % 2 == 0);
        }
        drawFinder(3, 3);
        drawFinder(size_ - 4, 3);
        drawFinder(3, size_ - 4);

        const auto positions = alignmentPositions();
        const int n = static_cast<int>(positions.size());
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
            {
                if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))
                    continue; // esquinas ocupadas por los patrones de búsqueda
                drawAlignment(positions[static_cast<std::size_t>(i)], positions[static_cast<std::size_t>(j)]);
            }
        drawFormatBits(0); // reserva el sitio; el valor real se escribe al elegir la máscara
        drawVersion();
    }

    void drawFinder(int cx, int cy)
    {
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx)
            {
                const int dist = std::max(std::abs(dx), std::abs(dy));
                const int x = cx + dx;
                const int y = cy + dy;
                if (x >= 0 && x < size_ && y >= 0 && y < size_)
                    setFunction(x, y, dist != 2 && dist != 4);
            }
    }

    void drawAlignment(int cx, int cy)
    {
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                setFunction(cx + dx, cy + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
    }

    std::vector<int> alignmentPositions() const
    {
        if (version_ == 1)
            return {};
        const int numAlign = version_ / 7 + 2;
        const int step = (version_ * 8 + numAlign * 3 + 5) / (numAlign * 4 - 4) * 2;
        std::vector<int> result(static_cast<std::size_t>(numAlign));
        result[0] = 6;
        for (int i = numAlign - 1, pos = size_ - 7; i >= 1; --i, pos -= step)
            result[static_cast<std::size_t>(i)] = pos;
        return result;
    }

    void drawFormatBits(int mask)
    {
        const std::uint32_t data = (static_cast<std::uint32_t>(kFormatBitsM) << 3) | static_cast<std::uint32_t>(mask);
        std::uint32_t rem = data;
        for (int i = 0; i < 10; ++i)
            rem = (rem << 1) ^ ((rem >> 9) * 0x537U);
        const std::uint32_t bits = ((data << 10) | rem) ^ 0x5412U;

        for (int i = 0; i <= 5; ++i)
            setFunction(8, i, bitOf(bits, i));
        setFunction(8, 7, bitOf(bits, 6));
        setFunction(8, 8, bitOf(bits, 7));
        setFunction(7, 8, bitOf(bits, 8));
        for (int i = 9; i < 15; ++i)
            setFunction(14 - i, 8, bitOf(bits, i));

        for (int i = 0; i < 8; ++i)
            setFunction(size_ - 1 - i, 8, bitOf(bits, i));
        for (int i = 8; i < 15; ++i)
            setFunction(8, size_ - 15 + i, bitOf(bits, i));
        setFunction(8, size_ - 8, true); // módulo oscuro fijo
    }

    void drawVersion()
    {
        if (version_ < 7)
            return;
        std::uint32_t rem = static_cast<std::uint32_t>(version_);
        for (int i = 0; i < 12; ++i)
            rem = (rem << 1) ^ ((rem >> 11) * 0x1F25U);
        const std::uint32_t bits = (static_cast<std::uint32_t>(version_) << 12) | rem;
        for (int i = 0; i < 18; ++i)
        {
            const bool bit = bitOf(bits, i);
            const int a = size_ - 11 + i % 3;
            const int b = i / 3;
            setFunction(a, b, bit);
            setFunction(b, a, bit);
        }
    }

    std::vector<std::uint8_t> addEccAndInterleave(const std::vector<std::uint8_t>& data) const
    {
        const int numBlocks = kBlocks[static_cast<std::size_t>(version_)];
        const int blockEcc = kEccPerBlock[static_cast<std::size_t>(version_)];
        const int rawCodewords = rawDataModules(version_) / 8;
        const int numShort = numBlocks - rawCodewords % numBlocks;
        const int shortLen = rawCodewords / numBlocks;

        std::vector<std::vector<std::uint8_t>> blocks;
        const auto divisor = rsDivisor(blockEcc);
        std::size_t offset = 0;
        for (int i = 0; i < numBlocks; ++i)
        {
            const std::size_t len = static_cast<std::size_t>(shortLen - blockEcc + (i < numShort ? 0 : 1));
            std::vector<std::uint8_t> block(data.begin() + static_cast<std::ptrdiff_t>(offset),
                                            data.begin() + static_cast<std::ptrdiff_t>(offset + len));
            offset += len;
            const auto ecc = rsRemainder(block, divisor);
            if (i < numShort)
                block.push_back(0); // relleno: todos los bloques quedan igual de largos; se salta al intercalar
            block.insert(block.end(), ecc.begin(), ecc.end());
            blocks.push_back(std::move(block));
        }

        std::vector<std::uint8_t> out;
        for (std::size_t i = 0; i < blocks.front().size(); ++i)
            for (std::size_t j = 0; j < blocks.size(); ++j)
                if (i != static_cast<std::size_t>(shortLen - blockEcc) || j >= static_cast<std::size_t>(numShort))
                    out.push_back(blocks[j][i]);
        return out;
    }

    void drawCodewords(const std::vector<std::uint8_t>& data)
    {
        std::size_t bit = 0;
        for (int right = size_ - 1; right >= 1; right -= 2)
        {
            if (right == 6)
                right = 5; // la columna 6 es de sincronía: se salta
            for (int vert = 0; vert < size_; ++vert)
                for (int j = 0; j < 2; ++j)
                {
                    const int x = right - j;
                    const bool upward = ((right + 1) & 2) == 0;
                    const int y = upward ? size_ - 1 - vert : vert;
                    if (!isFunction(x, y) && bit < data.size() * 8)
                    {
                        set(x, y, bitOf(data[bit >> 3], 7 - static_cast<int>(bit & 7)));
                        ++bit;
                    }
                    // Los módulos sobrantes (restos de la versión) quedan claros, como pide el estándar.
                }
        }
    }

    void applyMask(int mask)
    {
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x)
            {
                bool invert = false;
                switch (mask)
                {
                case 0:
                    invert = (x + y) % 2 == 0;
                    break;
                case 1:
                    invert = y % 2 == 0;
                    break;
                case 2:
                    invert = x % 3 == 0;
                    break;
                case 3:
                    invert = (x + y) % 3 == 0;
                    break;
                case 4:
                    invert = (x / 3 + y / 2) % 2 == 0;
                    break;
                case 5:
                    invert = x * y % 2 + x * y % 3 == 0;
                    break;
                case 6:
                    invert = (x * y % 2 + x * y % 3) % 2 == 0;
                    break;
                default:
                    invert = ((x + y) % 2 + x * y % 3) % 2 == 0;
                    break;
                }
                if (invert && !isFunction(x, y))
                    set(x, y, !get(x, y));
            }
    }

    /// Penalización de las cuatro reglas del estándar (rachas, bloques 2x2, patrones tipo buscador y equilibrio).
    int penalty() const
    {
        int result = 0;
        // Reglas 1 y 3 por filas y por columnas.
        for (int axis = 0; axis < 2; ++axis)
            for (int a = 0; a < size_; ++a)
            {
                const auto at = [&](int b) { return axis == 0 ? get(b, a) : get(a, b); };
                int run = 1;
                for (int b = 1; b < size_; ++b)
                {
                    if (at(b) == at(b - 1))
                    {
                        ++run;
                        if (run == 5)
                            result += 3;
                        else if (run > 5)
                            result += 1;
                    }
                    else
                    {
                        run = 1;
                    }
                }
                static constexpr std::array<bool, 11> patternA{true, false, true,  true,  true, false,
                                                               true, false, false, false, false};
                static constexpr std::array<bool, 11> patternB{false, false, false, false, true, false,
                                                               true,  true,  true,  false, true};
                for (int b = 0; b + 11 <= size_; ++b)
                {
                    bool matchA = true;
                    bool matchB = true;
                    for (int k = 0; k < 11; ++k)
                    {
                        matchA = matchA && at(b + k) == patternA[static_cast<std::size_t>(k)];
                        matchB = matchB && at(b + k) == patternB[static_cast<std::size_t>(k)];
                    }
                    result += (matchA ? 40 : 0) + (matchB ? 40 : 0);
                }
            }
        // Regla 2: bloques de 2x2 del mismo color.
        for (int y = 0; y + 1 < size_; ++y)
            for (int x = 0; x + 1 < size_; ++x)
            {
                const bool c = get(x, y);
                if (c == get(x + 1, y) && c == get(x, y + 1) && c == get(x + 1, y + 1))
                    result += 3;
            }
        // Regla 4: equilibrio entre oscuros y claros.
        int dark = 0;
        for (const auto m : modules_)
            dark += m != 0 ? 1 : 0;
        const int total = size_ * size_;
        const int k = (std::abs(dark * 20 - total * 10) + total - 1) / total - 1;
        result += std::max(0, k) * 10;
        return result;
    }

    int version_;
    int size_;
    int mask_ = 0;
    std::vector<std::uint8_t> modules_;
    std::vector<std::uint8_t> function_;
};

/// Bits de datos: indicador de modo byte (0100), longitud (8 bits hasta la versión 9; 16 después), los bytes,
/// terminador, relleno a byte y bytes de relleno 0xEC 0x11 hasta llenar la capacidad.
std::vector<std::uint8_t> dataWordsFor(std::string_view bytes, int version)
{
    std::vector<std::uint8_t> bits; // un bit por elemento
    const auto append = [&bits](std::uint32_t value, int count)
    {
        for (int i = count - 1; i >= 0; --i)
            bits.push_back(static_cast<std::uint8_t>((value >> i) & 1U));
    };
    append(0x4, 4);
    append(static_cast<std::uint32_t>(bytes.size()), version <= 9 ? 8 : 16);
    for (const char c : bytes)
        append(static_cast<std::uint8_t>(c), 8);

    const std::size_t capacityBits = static_cast<std::size_t>(dataCodewords(version)) * 8;
    append(0, static_cast<int>(std::min<std::size_t>(4, capacityBits - bits.size())));
    while (bits.size() % 8 != 0)
        bits.push_back(0);

    std::vector<std::uint8_t> words(bits.size() / 8, 0);
    for (std::size_t i = 0; i < bits.size(); ++i)
        words[i >> 3] = static_cast<std::uint8_t>(words[i >> 3] | (bits[i] << (7 - (i & 7))));
    for (std::uint8_t pad = 0xEC; words.size() < static_cast<std::size_t>(dataCodewords(version)); pad ^= 0xEC ^ 0x11)
        words.push_back(pad);
    return words;
}
} // namespace

int qrByteCapacity(int version) noexcept
{
    if (!validVersion(version))
        return 0;
    const int countBits = version <= 9 ? 8 : 16;
    return (dataCodewords(version) * 8 - 4 - countBits) / 8;
}

std::optional<QrMatrix> encodeQr(std::string_view bytes, int minVersion)
{
    for (int version = std::max(minVersion, kMinVersion); version <= kMaxVersion; ++version)
        if (static_cast<int>(bytes.size()) <= qrByteCapacity(version))
        {
            Builder builder(version, dataWordsFor(bytes, version));
            return builder.take();
        }
    return std::nullopt;
}
} // namespace backlinedsp::ui
