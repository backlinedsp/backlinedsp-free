// WS-037 (b): el codificador de QR se comprueba contra un decodificador de referencia escrito aparte, con sus propias
// tablas del estándar (capacidades, bloques, posiciones de alineación) y su aritmética de GF(2^8) por logaritmos,
// distinta de la del codificador. El decodificador lee la matriz como lo haría un lector: formato (con su BCH) ->
// desenmascara -> recorre en zigzag -> separa bloques -> comprueba los síndromes de Reed-Solomon -> modo byte. Si un
// solo módulo está mal colocado, la prueba falla. Sin JUCE ni ventanas. Nombres de caso sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/QrCode.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
// ---- tablas del estándar (nivel M, versiones 1 a 10), tecleadas aparte del codificador ----
constexpr std::array<int, 11> kTotalCodewords{0, 26, 44, 70, 100, 134, 172, 196, 242, 292, 346};
constexpr std::array<int, 11> kEccPerBlock{0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
constexpr std::array<int, 11> kBlockCount{0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};
constexpr std::array<int, 11> kPublishedByteCapacity{0, 14, 26, 42, 62, 84, 106, 122, 152, 180, 213};

const std::vector<std::vector<int>>& alignmentCenters()
{
    static const std::vector<std::vector<int>> table{
        {}, {}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50}};
    return table;
}

// ---- GF(2^8) por tablas de logaritmos ----
struct Field
{
    std::array<int, 512> exp{};
    std::array<int, 256> log{};
    Field()
    {
        int x = 1;
        for (int i = 0; i < 255; ++i)
        {
            exp[static_cast<std::size_t>(i)] = x;
            log[static_cast<std::size_t>(x)] = i;
            x <<= 1;
            if (x & 0x100)
                x ^= 0x11D;
        }
        for (int i = 255; i < 512; ++i)
            exp[static_cast<std::size_t>(i)] = exp[static_cast<std::size_t>(i - 255)];
    }
    int mul(int a, int b) const
    {
        return a == 0 || b == 0
                   ? 0
                   : exp[static_cast<std::size_t>(log[static_cast<std::size_t>(a)] + log[static_cast<std::size_t>(b)])];
    }
};

const Field& gf()
{
    static const Field field;
    return field;
}

struct Decoded
{
    bool ok = false;
    std::string why;
    std::string text;
    int mask = -1;
};

bool isFunctionModule(int version, int size, int x, int y)
{
    if (x <= 8 && y <= 8)
        return true; // buscador superior izquierdo, separador y formato
    if (x >= size - 8 && y <= 8)
        return true;
    if (x <= 8 && y >= size - 8)
        return true; // incluye el módulo oscuro fijo
    if (x == 6 || y == 6)
        return true; // sincronía
    if (version >= 7 && ((x >= size - 11 && x <= size - 9 && y <= 5) || (y >= size - 11 && y <= size - 9 && x <= 5)))
        return true; // información de versión
    const auto& centers = alignmentCenters()[static_cast<std::size_t>(version)];
    for (const int cy : centers)
        for (const int cx : centers)
        {
            const bool nearFinder =
                (cx == 6 && cy == 6) || (cx == 6 && cy == centers.back()) || (cx == centers.back() && cy == 6);
            if (nearFinder)
                continue;
            if (x >= cx - 2 && x <= cx + 2 && y >= cy - 2 && y <= cy + 2)
                return true;
        }
    return false;
}

std::uint32_t formatWord(int data)
{
    std::uint32_t rem = static_cast<std::uint32_t>(data);
    for (int i = 0; i < 10; ++i)
        rem = (rem << 1) ^ ((rem >> 9) ? 0x537U : 0U);
    return ((static_cast<std::uint32_t>(data) << 10) | rem) ^ 0x5412U;
}

Decoded decode(const QrMatrix& m)
{
    Decoded out;
    const int size = m.size;
    const int version = (size - 17) / 4;
    if (version < 1 || version > 10 || 17 + 4 * version != size)
    {
        out.why = "tamano";
        return out;
    }
    const auto dark = [&](int x, int y) { return m.dark(x, y); };

    // Formato: las dos copias deben coincidir con una palabra válida de nivel M (bits 00).
    std::uint32_t copy1 = 0;
    std::uint32_t copy2 = 0;
    const std::array<std::pair<int, int>, 15> first{{{8, 0},
                                                     {8, 1},
                                                     {8, 2},
                                                     {8, 3},
                                                     {8, 4},
                                                     {8, 5},
                                                     {8, 7},
                                                     {8, 8},
                                                     {7, 8},
                                                     {5, 8},
                                                     {4, 8},
                                                     {3, 8},
                                                     {2, 8},
                                                     {1, 8},
                                                     {0, 8}}};
    for (int i = 0; i < 15; ++i)
        copy1 |= (dark(first[static_cast<std::size_t>(i)].first, first[static_cast<std::size_t>(i)].second) ? 1U : 0U)
                 << i;
    for (int i = 0; i < 8; ++i)
        copy2 |= (dark(size - 1 - i, 8) ? 1U : 0U) << i;
    for (int i = 8; i < 15; ++i)
        copy2 |= (dark(8, size - 15 + i) ? 1U : 0U) << i;
    if (copy1 != copy2)
    {
        out.why = "copias de formato distintas";
        return out;
    }
    int mask = -1;
    for (int candidate = 0; candidate < 8; ++candidate)
        if (formatWord(candidate) == copy1) // nivel M = 00 en los dos primeros bits de datos
            mask = candidate;
    if (mask < 0)
    {
        out.why = "formato no válido";
        return out;
    }
    out.mask = mask;
    if (!dark(8, size - 8))
    {
        out.why = "falta el módulo oscuro";
        return out;
    }

    // Lectura en zigzag desde abajo a la derecha, por parejas de columnas; la primera pareja sube y van alternando. La
    // columna 6 (sincronía) no cuenta como pareja: se salta.
    std::vector<int> bits;
    int pair = 0;
    for (int right = size - 1; right >= 1; right -= 2, ++pair)
    {
        if (right == 6)
            right = 5;
        const bool goingUp = pair % 2 == 0;
        for (int step = 0; step < size; ++step)
        {
            const int y = goingUp ? size - 1 - step : step;
            for (int dx = 0; dx < 2; ++dx)
            {
                const int x = right - dx;
                if (isFunctionModule(version, size, x, y))
                    continue;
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
                    invert = (x * y) % 2 + (x * y) % 3 == 0;
                    break;
                case 6:
                    invert = ((x * y) % 2 + (x * y) % 3) % 2 == 0;
                    break;
                default:
                    invert = ((x + y) % 2 + (x * y) % 3) % 2 == 0;
                    break;
                }
                bits.push_back((dark(x, y) != invert) ? 1 : 0);
            }
        }
    }
    const int total = kTotalCodewords[static_cast<std::size_t>(version)];
    if (static_cast<int>(bits.size()) < total * 8)
    {
        out.why = "faltan módulos de datos";
        return out;
    }
    std::vector<int> words(static_cast<std::size_t>(total));
    for (int i = 0; i < total; ++i)
        for (int b = 0; b < 8; ++b)
            words[static_cast<std::size_t>(i)] =
                (words[static_cast<std::size_t>(i)] << 1) | bits[static_cast<std::size_t>(i * 8 + b)];

    // Separar bloques (definición del estándar): los primeros bloques son cortos y el resto lleva un byte de datos más.
    const int blocks = kBlockCount[static_cast<std::size_t>(version)];
    const int ecc = kEccPerBlock[static_cast<std::size_t>(version)];
    const int dataTotal = total - blocks * ecc;
    const int shortData = dataTotal / blocks;
    const int longBlocks = dataTotal % blocks;
    std::vector<std::vector<int>> data(static_cast<std::size_t>(blocks));
    std::vector<std::vector<int>> check(static_cast<std::size_t>(blocks));
    std::size_t cursor = 0;
    for (int col = 0; col < shortData + 1; ++col)
        for (int b = 0; b < blocks; ++b)
        {
            const bool isLong = b >= blocks - longBlocks;
            if (col < shortData || (col == shortData && isLong))
                data[static_cast<std::size_t>(b)].push_back(words[cursor++]);
        }
    for (int col = 0; col < ecc; ++col)
        for (int b = 0; b < blocks; ++b)
            check[static_cast<std::size_t>(b)].push_back(words[cursor++]);

    std::vector<int> stream;
    for (int b = 0; b < blocks; ++b)
    {
        std::vector<int> poly = data[static_cast<std::size_t>(b)];
        poly.insert(poly.end(), check[static_cast<std::size_t>(b)].begin(), check[static_cast<std::size_t>(b)].end());
        for (int root = 0; root < ecc; ++root) // síndromes: el polinomio debe anularse en alfa^0 .. alfa^(ecc-1)
        {
            int acc = 0;
            for (const int c : poly)
                acc = gf().mul(acc, gf().exp[static_cast<std::size_t>(root)]) ^ c;
            if (acc != 0)
            {
                out.why = "síndrome de Reed-Solomon distinto de cero en el bloque " + std::to_string(b);
                return out;
            }
        }
        stream.insert(stream.end(), data[static_cast<std::size_t>(b)].begin(), data[static_cast<std::size_t>(b)].end());
    }

    // Modo byte: 0100, longitud, bytes.
    std::vector<int> payload;
    for (const int w : stream)
        for (int b = 7; b >= 0; --b)
            payload.push_back((w >> b) & 1);
    std::size_t pos = 0;
    const auto take = [&](int n)
    {
        int v = 0;
        for (int i = 0; i < n; ++i)
            v = (v << 1) | payload[pos++];
        return v;
    };
    if (take(4) != 0x4)
    {
        out.why = "no es modo byte";
        return out;
    }
    const int count = take(version <= 9 ? 8 : 16);
    for (int i = 0; i < count; ++i)
        out.text.push_back(static_cast<char>(take(8)));
    out.ok = true;
    return out;
}

/// Bytes de apariencia aleatoria pero fijos: incluyen 0x00, 0xFF y UTF-8.
std::string pseudoRandomBytes(std::size_t length, std::uint32_t seed)
{
    std::string text;
    std::uint32_t state = seed;
    for (std::size_t i = 0; i < length; ++i)
    {
        state = state * 1664525U + 1013904223U;
        text.push_back(static_cast<char>(state >> 24));
    }
    return text;
}
} // namespace

TEST_CASE("ws037b qr: byte capacities match the published level M table", "[ws037b][qr]")
{
    for (int v = 1; v <= 10; ++v)
    {
        INFO("version " << v);
        CHECK(qrByteCapacity(v) == kPublishedByteCapacity[static_cast<std::size_t>(v)]);
    }
    CHECK(qrByteCapacity(0) == 0);
    CHECK(qrByteCapacity(11) == 0);
}

TEST_CASE("ws037b qr: the smallest version that fits is chosen and bigger payloads are refused", "[ws037b][qr]")
{
    CHECK(encodeQr("")->version == 1);
    CHECK(encodeQr(std::string(14, 'a'))->version == 1);
    CHECK(encodeQr(std::string(15, 'a'))->version == 2);
    CHECK(encodeQr(std::string(213, 'a'))->version == 10);
    CHECK_FALSE(encodeQr(std::string(214, 'a')).has_value());
    CHECK(encodeQr("hola", 3)->version == 3); // versión mínima pedida
    CHECK(encodeQr("hola")->size == 21);
    CHECK(encodeQr(std::string(213, 'a'))->size == 57);
}

TEST_CASE("ws037b qr: the pairing URL decodes back to the same text", "[ws037b][qr]")
{
    const std::string url = "http://192.168.100.200:9470/?token=0f1e2d3c4b5a69788796a5b4c3d2e1f0";
    const auto qr = encodeQr(url);
    REQUIRE(qr.has_value());
    CHECK(qr->version == 5); // 68 bytes: cabe en 5-M (84) y no en 4-M (62)
    const auto decoded = decode(*qr);
    INFO(decoded.why);
    REQUIRE(decoded.ok);
    CHECK(decoded.text == url);
}

TEST_CASE("ws037b qr: every version round-trips at full capacity and one byte below", "[ws037b][qr]")
{
    for (int v = 1; v <= 10; ++v)
        for (const int delta : {0, 1})
        {
            const auto length = static_cast<std::size_t>(qrByteCapacity(v) - delta);
            const auto text = pseudoRandomBytes(length, static_cast<std::uint32_t>(v * 7919 + delta));
            const auto qr = encodeQr(text, v);
            INFO("version " << v << " longitud " << length);
            REQUIRE(qr.has_value());
            CHECK(qr->version == v);
            const auto decoded = decode(*qr);
            INFO(decoded.why);
            REQUIRE(decoded.ok);
            CHECK(decoded.text == text);
        }
}

TEST_CASE("ws037b qr: all eight masks are exercised and any of them decodes", "[ws037b][qr]")
{
    std::array<bool, 8> seen{};
    for (std::uint32_t seed = 1; seed <= 120; ++seed)
    {
        const auto text = pseudoRandomBytes(10 + seed % 60, seed);
        const auto qr = encodeQr(text);
        REQUIRE(qr.has_value());
        const auto decoded = decode(*qr);
        INFO("semilla " << seed << ": " << decoded.why);
        REQUIRE(decoded.ok);
        CHECK(decoded.text == text);
        CHECK(decoded.mask == qr->mask);
        seen[static_cast<std::size_t>(qr->mask)] = true;
    }
    int distinct = 0;
    for (const bool s : seen)
        distinct += s ? 1 : 0;
    CHECK(distinct >= 4); // la selección por penalización no se queda en una sola máscara
}

TEST_CASE("ws037b qr: fixed patterns are where a reader looks for them", "[ws037b][qr]")
{
    const auto qr = encodeQr("http://192.168.1.20:9470/");
    REQUIRE(qr.has_value());
    const int n = qr->size;
    // Buscadores: anillo oscuro exterior, anillo claro, centro 3x3 oscuro, en las tres esquinas.
    for (const auto& [ox, oy] : {std::pair{0, 0}, std::pair{n - 7, 0}, std::pair{0, n - 7}})
    {
        for (int i = 0; i < 7; ++i)
        {
            CHECK(qr->dark(ox + i, oy));
            CHECK(qr->dark(ox + i, oy + 6));
            CHECK(qr->dark(ox, oy + i));
            CHECK(qr->dark(ox + 6, oy + i));
        }
        for (int i = 1; i < 6; ++i)
        {
            CHECK_FALSE(qr->dark(ox + i, oy + 1));
            CHECK_FALSE(qr->dark(ox + 1, oy + i));
        }
        for (int dy = 2; dy <= 4; ++dy)
            for (int dx = 2; dx <= 4; ++dx)
                CHECK(qr->dark(ox + dx, oy + dy));
    }
    // Sincronía alterna entre los buscadores y el módulo oscuro fijo.
    for (int i = 8; i < n - 8; ++i)
    {
        CHECK(qr->dark(i, 6) == (i % 2 == 0));
        CHECK(qr->dark(6, i) == (i % 2 == 0));
    }
    CHECK(qr->dark(8, n - 8));
    // Fuera de la matriz no hay módulos.
    CHECK_FALSE(qr->dark(-1, 0));
    CHECK_FALSE(qr->dark(n, n));
}

TEST_CASE("ws037b qr: encoding is deterministic and different text gives a different matrix", "[ws037b][qr]")
{
    const auto a = encodeQr("http://10.0.0.5:9470/?token=aaaa");
    const auto b = encodeQr("http://10.0.0.5:9470/?token=aaaa");
    const auto c = encodeQr("http://10.0.0.5:9470/?token=aaab");
    REQUIRE((a && b && c));
    CHECK(a->modules == b->modules);
    CHECK(a->modules != c->modules);
}
