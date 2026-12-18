// Almacén de miniaturas de los editores (WS-086 b): ver ThumbnailStore.h.

#include "plugins/ThumbnailStore.h"

#include "session/RenameRetry.h" // WS-365

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <thread>
#include <unordered_map>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// Después de windows.h (dependen de sus tipos): bloque aparte para que clang-format no los reordene.
#include <objbase.h>
#include <wincodec.h>
// WIC (Windows Imaging Component) es parte del sistema, como gdi32 o user32: no es una dependencia de terceros.
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace backlinedsp::plugins_detail
{
namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr int kSignatureColumns = 32;
constexpr int kSignatureRows = 24;
/// Diferencia máxima por canal (0..255) en una celda de la firma para dar dos capturas por iguales.
constexpr int kSignatureTolerance = 8;
constexpr const char* kExtension = ".jpg";

using Signature = std::array<std::uint8_t, static_cast<std::size_t>(kSignatureColumns * kSignatureRows * 3)>;

double msSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::uint64_t fnv1a(std::string_view text) noexcept
{
    std::uint64_t hash = 14695981039346656037ull;
    for (const char c : text)
    {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::uint64_t unixMillis()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
}

//======================================================================================================================
// Imágenes (hilo de trabajo). Todas son juce::SoftwareImageType: en Windows la imagen nativa de JUCE 8 es Direct2D.
//======================================================================================================================
juce::Image frameToImage(const CapturedFrame& frame)
{
    juce::Image image(juce::Image::ARGB, frame.width, frame.height, false, juce::SoftwareImageType());
    juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
    const auto rowBytes = static_cast<std::size_t>(frame.width) * 4;
    for (int y = 0; y < frame.height; ++y)
    {
        auto* line = data.getLinePointer(y);
        std::memcpy(line, frame.pixels + static_cast<std::size_t>(y) * frame.stride, rowBytes);
        for (int x = 0; x < frame.width; ++x)
            line[x * 4 + 3] = 255; // PrintWindow deja el alfa sin definir
    }
    return image;
}

/// Reduce a `width` px de ancho conservando la proporción (nunca amplía). Las reducciones grandes van por mitades
/// primero: el remuestreo de JUCE no promedia más allá de su núcleo y daría aliasing.
juce::Image scaledToWidth(const juce::Image& source, int width)
{
    if (!source.isValid() || width >= source.getWidth())
        return source;
    const int height = std::max(1, static_cast<int>(std::lround(static_cast<double>(source.getHeight()) * width /
                                                                static_cast<double>(source.getWidth()))));
    juce::Image current = source;
    while (current.getWidth() / 2 >= width * 2 && current.getHeight() >= 4)
        current = current.rescaled(current.getWidth() / 2, std::max(1, current.getHeight() / 2),
                                   juce::Graphics::mediumResamplingQuality);
    return current.rescaled(width, height, juce::Graphics::highResamplingQuality);
}

JpegBytes encodeJpeg(const juce::Image& image, int quality)
{
    juce::MemoryOutputStream stream;
    juce::JPEGImageFormat jpeg;
    jpeg.setQuality(static_cast<float>(quality) / 100.0f);
    if (!jpeg.writeImageToStream(image, stream))
        return {};
    const auto* begin = static_cast<const std::uint8_t*>(stream.getData());
    return JpegBytes(begin, begin + stream.getDataSize());
}

struct Fitted
{
    SharedJpeg jpeg;
    int width = 0;
    int height = 0;
    bool reencoded = false;
};

/// JPEG de ancho <= `maxWidth` y de `cap` bytes como mucho: calidad 80; si no cabe, 60; si aún no, más estrecha.
Fitted fitJpeg(const juce::Image& source, int maxWidth, std::size_t cap)
{
    Fitted out;
    if (!source.isValid())
        return out;
    int width = std::max(1, std::min(maxWidth, source.getWidth()));
    for (;;)
    {
        const auto image = scaledToWidth(source, width);
        auto bytes = encodeJpeg(image, kThumbnailJpegQuality);
        if (bytes.size() > cap)
        {
            out.reencoded = true;
            bytes = encodeJpeg(image, kThumbnailJpegFallbackQuality);
        }
        if (bytes.empty())
            return out;
        if (bytes.size() <= cap || width <= kThumbnailMinRequestWidth)
        {
            out.width = image.getWidth();
            out.height = image.getHeight();
            out.jpeg = std::make_shared<const JpegBytes>(std::move(bytes));
            return out;
        }
        width = std::max(kThumbnailMinRequestWidth, width * 3 / 4);
    }
}

/// Media de cada celda de una rejilla de 32x24 (4x4 muestras por celda): barata y estable para comparar capturas.
Signature signatureOf(const juce::Image& image)
{
    Signature signature{};
    if (!image.isValid())
        return signature;
    const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
    const int w = image.getWidth();
    const int h = image.getHeight();
    std::size_t k = 0;
    for (int row = 0; row < kSignatureRows; ++row)
        for (int column = 0; column < kSignatureColumns; ++column)
        {
            const int x0 = column * w / kSignatureColumns;
            const int x1 = std::max(x0 + 1, (column + 1) * w / kSignatureColumns);
            const int y0 = row * h / kSignatureRows;
            const int y1 = std::max(y0 + 1, (row + 1) * h / kSignatureRows);
            int r = 0;
            int g = 0;
            int b = 0;
            int n = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx)
                {
                    const int x = std::min(w - 1, x0 + (x1 - x0) * (2 * sx + 1) / 8);
                    const int y = std::min(h - 1, y0 + (y1 - y0) * (2 * sy + 1) / 8);
                    const auto c = data.getPixelColour(x, y);
                    r += c.getRed();
                    g += c.getGreen();
                    b += c.getBlue();
                    ++n;
                }
            signature[k++] = static_cast<std::uint8_t>(r / n);
            signature[k++] = static_cast<std::uint8_t>(g / n);
            signature[k++] = static_cast<std::uint8_t>(b / n);
        }
    return signature;
}

bool sameImage(const Signature& a, const Signature& b) noexcept
{
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) > kSignatureTolerance)
            return false;
    return true;
}

#if defined(_WIN32)
/// Puntero COM mínimo (sin ATL ni WRL).
template <typename T> class ComPtr
{
public:
    ComPtr() = default;
    ~ComPtr()
    {
        if (p_ != nullptr)
            p_->Release();
    }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T** out() noexcept
    {
        return &p_;
    }
    T* get() const noexcept
    {
        return p_;
    }
    T* operator->() const noexcept
    {
        return p_;
    }
    explicit operator bool() const noexcept
    {
        return p_ != nullptr;
    }

private:
    T* p_ = nullptr;
};

/// JPEG -> imagen de software con WIC (en el hilo de trabajo, que inicializa COM en modo MTA).
juce::Image decodeJpeg(const JpegBytes& bytes)
{
    if (bytes.empty() || bytes.size() > 0x7fffffffu)
        return {};
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                                reinterpret_cast<void**>(factory.out()))))
        return {};
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.out())) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))))
        return {};
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.out())))
        return {};
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.out())))
        return {};
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.out())) ||
        FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return {};
    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0 || width > 16384 || height > 16384)
        return {};
    juce::Image image(juce::Image::ARGB, static_cast<int>(width), static_cast<int>(height), false,
                      juce::SoftwareImageType());
    juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
    for (UINT y = 0; y < height; ++y)
    {
        const WICRect row{0, static_cast<INT>(y), static_cast<INT>(width), 1};
        if (FAILED(converter->CopyPixels(&row, width * 4, width * 4, data.getLinePointer(static_cast<int>(y)))))
            return {};
    }
    return image;
}
#else
juce::Image decodeJpeg(const JpegBytes& bytes)
{
    // Fuera de Windows la imagen nativa de JUCE (CoreGraphics en macOS) se puede crear en este hilo.
    const auto image = juce::ImageFileFormat::loadFrom(bytes.data(), bytes.size());
    return image.isValid() ? juce::SoftwareImageType().convert(image) : juce::Image();
}
#endif

//======================================================================================================================
// Trabajos del hilo de trabajo
//======================================================================================================================
struct Job
{
    enum class Kind : std::uint8_t
    {
        Encode,
        Derive,
        ReadDisk,
        WriteDisk,
        LoadIndex
    };
    Kind kind = Kind::Encode;
    std::uint64_t ticket = 0;
    CapturedFrame frame; ///< Encode
    SharedJpeg source;   ///< Derive (origen) y WriteDisk (lo que se escribe)
    int width = 0;       ///< Derive
    std::string stem;    ///< ReadDisk y WriteDisk
};

struct DiskFile
{
    std::string stem;
    int width = 0;
    int height = 0;
    std::size_t bytes = 0;
};

struct Done
{
    Job::Kind kind = Job::Kind::Encode;
    std::uint64_t ticket = 0;
    // Encode
    Fitted master;
    Fitted standard; ///< la de defaultWidth (320 px); `small` es una macro de rpcndr.h
    Signature signature{};
    double ms = 0.0;
    // Derive y ReadDisk
    SharedJpeg jpeg;
    int width = 0;
    int height = 0;
    int ticketWidth = 0; ///< Derive: el ancho pedido
    // WriteDisk
    std::string stem;
    bool ok = false;
    std::size_t bytes = 0;
    std::vector<std::string> purged;
    // LoadIndex
    std::vector<DiskFile> index;
};

struct DiskListing
{
    fs::path path;
    std::string stem;
    std::size_t bytes = 0;
    fs::file_time_type modified{};
};

std::vector<DiskListing> listDirectory(const fs::path& directory)
{
    std::vector<DiskListing> out;
    std::error_code error;
    if (!fs::is_directory(directory, error))
        return out;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
        std::error_code entryError;
        if (!it->is_regular_file(entryError))
            continue;
        const auto& path = it->path();
        if (path.extension() != kExtension)
            continue;
        DiskListing item;
        item.path = path;
        const auto stem = path.stem().generic_u8string();
        item.stem.assign(stem.begin(), stem.end());
        item.bytes = static_cast<std::size_t>(it->file_size(entryError));
        item.modified = it->last_write_time(entryError);
        out.push_back(std::move(item));
    }
    return out;
}

/// Borra las más antiguas (por fecha de modificación) hasta que el total quepa en `cap`; nunca `keep`.
std::vector<std::string> purgeDirectory(const fs::path& directory, std::size_t cap, const std::string& keep)
{
    auto files = listDirectory(directory);
    std::size_t total = 0;
    for (const auto& file : files)
        total += file.bytes;
    std::vector<std::string> purged;
    if (total <= cap)
        return purged;
    std::sort(files.begin(), files.end(),
              [](const DiskListing& a, const DiskListing& b) { return a.modified < b.modified; });
    for (const auto& file : files)
    {
        if (total <= cap)
            break;
        if (file.stem == keep)
            continue;
        std::error_code error;
        if (fs::remove(file.path, error))
        {
            total -= std::min(total, file.bytes);
            purged.push_back(file.stem);
        }
    }
    return purged;
}

std::optional<JpegBytes> readFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    JpegBytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return bytes;
}

/// Hilo de trabajo de prioridad baja con una cola FIFO. Sólo él toca el disco y los códecs.
class Worker
{
public:
    explicit Worker(ThumbnailStoreOptions options) : options_(std::move(options))
    {
        thread_ = std::thread([this] { run(); });
    }

    ~Worker()
    {
        stop(std::chrono::milliseconds(0));
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void post(Job job)
    {
        {
            const std::lock_guard lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

    std::deque<Done> take()
    {
        std::deque<Done> out;
        const std::lock_guard lock(mutex_);
        out.swap(results_);
        return out;
    }

    bool waitIdle(std::chrono::milliseconds timeout)
    {
        std::unique_lock lock(mutex_);
        return idle_.wait_for(lock, timeout, [this] { return jobs_.empty() && !busy_; });
    }

    /// Termina lo pendiente con un tope; lo que no quepa en él se descarta. Une el hilo (espera al trabajo en curso).
    void stop(std::chrono::milliseconds drain)
    {
        if (!thread_.joinable())
            return;
        if (drain.count() > 0)
            (void)waitIdle(drain);
        {
            const std::lock_guard lock(mutex_);
            jobs_.clear();
            stopping_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }

private:
    void run()
    {
#if defined(_WIN32)
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
#endif
        juce::Thread::setCurrentThreadName("ws thumbnails");
        for (;;)
        {
            Job job;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
                if (jobs_.empty())
                    break; // stopping_ sin trabajo
                job = std::move(jobs_.front());
                jobs_.pop_front();
                busy_ = true;
            }
            Done done = process(job);
            job = Job{}; // suelta el DIB y los JPEG aquí, en este hilo
            {
                const std::lock_guard lock(mutex_);
                results_.push_back(std::move(done));
                busy_ = false;
            }
            idle_.notify_all();
        }
#if defined(_WIN32)
        if (com)
            CoUninitialize();
#endif
    }

    Done process(Job& job)
    {
        Done done;
        done.kind = job.kind;
        done.ticket = job.ticket;
        done.stem = job.stem;
        switch (job.kind)
        {
        case Job::Kind::Encode:
            encode(job, done);
            break;
        case Job::Kind::Derive:
            done.ticketWidth = job.width;
            if (job.source)
            {
                const auto decoded = decodeJpeg(*job.source);
                const auto fitted = fitJpeg(decoded, job.width, options_.imageCapBytes);
                done.jpeg = fitted.jpeg;
                done.width = fitted.width;
                done.height = fitted.height;
            }
            break;
        case Job::Kind::ReadDisk:
            if (auto bytes = readFile(options_.directory / (job.stem + kExtension)))
                if (const auto size = jpegDimensions(bytes->data(), bytes->size()))
                {
                    done.width = size->first;
                    done.height = size->second;
                    done.jpeg = std::make_shared<const JpegBytes>(std::move(*bytes));
                }
            break;
        case Job::Kind::WriteDisk:
            write(job, done);
            break;
        case Job::Kind::LoadIndex:
            loadIndex(done);
            break;
        }
        return done;
    }

    void encode(Job& job, Done& done) const
    {
        const auto start = Clock::now();
        if (!job.frame.valid())
            return;
        const auto image = frameToImage(job.frame);
        job.frame = CapturedFrame{}; // el DIB ya no hace falta
        done.signature = signatureOf(image);
        done.master = fitJpeg(image, options_.masterMaxWidth, options_.imageCapBytes);
        if (done.master.jpeg && options_.defaultWidth < done.master.width)
            done.standard = fitJpeg(image, options_.defaultWidth, options_.imageCapBytes);
        done.ms = msSince(start);
    }

    void write(const Job& job, Done& done) const
    {
        if (!job.source || options_.directory.empty())
            return;
        std::error_code error;
        fs::create_directories(options_.directory, error);
        const auto target = options_.directory / (job.stem + kExtension);
        auto temporary = target;
        temporary += ".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(job.source->data()),
                      static_cast<std::streamsize>(job.source->size()));
            if (!out)
                return;
        }
        // WS-365: reintento acotado ante errores pasajeros; atómico: quien lea nunca ve un archivo a medias
        backlinedsp::session_detail::renameWithRetry(temporary, target, error);
        if (error)
        {
            fs::remove(temporary, error);
            return;
        }
        done.ok = true;
        done.bytes = job.source->size();
        done.purged = purgeDirectory(options_.directory, options_.diskCapBytes, job.stem);
    }

    void loadIndex(Done& done) const
    {
        // Restos de una escritura cortada.
        std::error_code error;
        if (fs::is_directory(options_.directory, error))
            for (fs::directory_iterator it(options_.directory, error), end; !error && it != end; it.increment(error))
                if (it->path().extension() == ".tmp")
                {
                    std::error_code ignored;
                    fs::remove(it->path(), ignored);
                }
        const auto purged = purgeDirectory(options_.directory, options_.diskCapBytes, {});
        for (const auto& file : listDirectory(options_.directory))
        {
            if (std::find(purged.begin(), purged.end(), file.stem) != purged.end())
                continue;
            // Basta la cabecera para el SOF; una miniatura cabe en 96 KB, así que se lee entera.
            const auto bytes = readFile(file.path);
            if (!bytes)
                continue;
            const auto size = jpegDimensions(bytes->data(), bytes->size());
            if (!size)
                continue;
            done.index.push_back({file.stem, size->first, size->second, file.bytes});
        }
    }

    ThumbnailStoreOptions options_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::deque<Job> jobs_;
    std::deque<Done> results_;
    bool busy_ = false;
    bool stopping_ = false;
    std::thread thread_; ///< el último: arranca con todo lo demás construido
};
} // namespace

//======================================================================================================================
const char* toString(ThumbnailSource source) noexcept
{
    return source == ThumbnailSource::Catalog ? "catalog" : "live";
}

std::string thumbnailFileStem(PluginFormatId format, std::string_view uid)
{
    std::string stem(toString(format));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    stem += '-';
    bool changed = uid.empty();
    std::size_t kept = 0;
    for (const char c : uid)
    {
        if (kept >= 96)
        {
            changed = true;
            break;
        }
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0 || c == '.' || c == '_' || c == '-')
            stem += c;
        else
        {
            stem += '_';
            changed = true;
        }
        ++kept;
    }
    if (changed)
    {
        constexpr const char* digits = "0123456789abcdef";
        const auto hash = static_cast<std::uint32_t>(fnv1a(uid));
        stem += '-';
        for (int shift = 28; shift >= 0; shift -= 4)
            stem += digits[(hash >> shift) & 0xF];
    }
    return stem;
}

std::string base64Encode(const std::uint8_t* data, std::size_t size)
{
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < size; i += 3)
    {
        const std::uint32_t v =
            (static_cast<std::uint32_t>(data[i]) << 16) | (static_cast<std::uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += kAlphabet[(v >> 6) & 63];
        out += kAlphabet[v & 63];
    }
    if (i < size)
    {
        std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16;
        if (i + 1 < size)
            v |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += i + 1 < size ? kAlphabet[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::optional<std::pair<int, int>> jpegDimensions(const std::uint8_t* data, std::size_t size) noexcept
{
    if (data == nullptr || size < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return std::nullopt;
    std::size_t i = 2;
    while (i + 3 < size)
    {
        if (data[i] != 0xFF)
            return std::nullopt;
        while (i < size && data[i] == 0xFF) // bytes de relleno
            ++i;
        if (i >= size)
            return std::nullopt;
        const std::uint8_t marker = data[i++];
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
            continue; // sin longitud
        if (marker == 0xD9 || marker == 0xDA)
            return std::nullopt; // fin o inicio de los datos sin haber visto el SOF
        if (i + 1 >= size)
            return std::nullopt;
        const std::size_t length = (static_cast<std::size_t>(data[i]) << 8) | data[i + 1];
        const bool sof = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (sof)
        {
            if (i + 6 >= size || length < 7)
                return std::nullopt;
            const int height = (data[i + 3] << 8) | data[i + 4];
            const int width = (data[i + 5] << 8) | data[i + 6];
            if (width <= 0 || height <= 0)
                return std::nullopt;
            return std::pair{width, height};
        }
        if (length < 2)
            return std::nullopt;
        i += length;
    }
    return std::nullopt;
}

//======================================================================================================================
struct ThumbnailStore::Impl
{
    struct Variant
    {
        int width = 0;
        int height = 0;
        SharedJpeg jpeg;
        std::uint64_t lastUse = 0;
        int requested = 0; ///< ancho pedido al crearla (si el tope de bytes la estrechó, width es menor)
    };

    /// variants[0] es la maestra.
    struct LiveEntry
    {
        std::uint64_t generation = 0;
        std::string stem;
        ThumbnailMeta meta;
        Signature signature{};
        std::vector<Variant> variants;
    };

    /// Sin variantes = los bytes están sólo en disco (onDisk) o se perdieron.
    struct CatalogEntry
    {
        ThumbnailMeta meta;
        std::optional<Signature> signature;
        std::vector<Variant> variants;
        bool onDisk = false;
        std::size_t diskBytes = 0;
    };

    struct PendingCapture
    {
        PluginId plugin;
        std::uint64_t generation = 0;
        std::string stem;
        std::function<void()> applied;
    };

    explicit Impl(ThumbnailStoreOptions optionsIn)
        : options(std::move(optionsIn)), nextRevision(options.revisionSeed != 0 ? options.revisionSeed : unixMillis()),
          worker(options)
    {
        indexReady = options.directory.empty();
        if (!indexReady)
        {
            Job job;
            job.kind = Job::Kind::LoadIndex;
            worker.post(std::move(job));
        }
    }

    ~Impl()
    {
        // Lo que esté codificándose (las capturas al cerrar) se aplica sin callbacks para que llegue al disco.
        const auto drain = options.drainTimeout;
        if (worker.waitIdle(drain))
        {
            applyResults(false);
            continuations.clear();
            worker.stop(drain);
        }
        else
            worker.stop(std::chrono::milliseconds(0));
    }

    // --- memoria
    // ------------------------------------------------------------------------------------------------------

    void hold(const SharedJpeg& jpeg)
    {
        if (!jpeg)
            return;
        if (held[jpeg.get()]++ == 0)
            memoryBytes += jpeg->size();
    }

    void release(const SharedJpeg& jpeg)
    {
        if (!jpeg)
            return;
        const auto it = held.find(jpeg.get());
        if (it == held.end())
            return;
        if (--it->second == 0)
        {
            memoryBytes -= std::min(memoryBytes, jpeg->size());
            held.erase(it);
        }
    }

    /// Entradas (vivas o de catálogo) que retienen este búfer.
    std::size_t holders(const SharedJpeg& jpeg) const
    {
        const auto it = held.find(jpeg.get());
        return it == held.end() ? 0 : it->second;
    }

    void addVariant(std::vector<Variant>& variants, int width, int height, const SharedJpeg& jpeg, int requested)
    {
        if (!jpeg)
            return;
        hold(jpeg);
        variants.push_back({width, height, jpeg, ++useCounter, requested});
    }

    void clearVariants(std::vector<Variant>& variants)
    {
        for (const auto& variant : variants)
            release(variant.jpeg);
        variants.clear();
    }

    /// Tope de memoria con LRU: primero variantes derivadas, después JPEG de catálogo, al final maestras vivas.
    void enforceCap()
    {
        while (memoryBytes > options.memoryCapBytes)
        {
            // 1. Variantes (índice >= 1) de cualquier entrada.
            std::vector<Variant>* owner = nullptr;
            std::size_t index = 0;
            std::uint64_t oldest = ~0ull;
            const auto consider = [&](std::vector<Variant>& variants, std::size_t from)
            {
                for (std::size_t i = from; i < variants.size(); ++i)
                    if (variants[i].lastUse < oldest)
                    {
                        oldest = variants[i].lastUse;
                        owner = &variants;
                        index = i;
                    }
            };
            for (auto& [id, entry] : live)
                consider(entry.variants, 1);
            for (auto& [stem, entry] : catalog)
                consider(entry.variants, 1);
            if (owner != nullptr)
            {
                release((*owner)[index].jpeg);
                owner->erase(owner->begin() + static_cast<std::ptrdiff_t>(index));
                ++stats.evicted;
                continue;
            }
            // 2. Maestras de catálogo que no comparten búfer con una viva (soltar una compartida no libera nada): si
            //    están en disco se conserva la entrada; si no, desaparece.
            auto victim = catalog.end();
            for (auto it = catalog.begin(); it != catalog.end(); ++it)
                if (!it->second.variants.empty() && it->second.variants[0].lastUse < oldest &&
                    holders(it->second.variants[0].jpeg) == 1)
                {
                    oldest = it->second.variants[0].lastUse;
                    victim = it;
                }
            if (victim != catalog.end())
            {
                clearVariants(victim->second.variants);
                if (!victim->second.onDisk)
                {
                    catalog.erase(victim);
                    catalogChanged = true;
                    metaChanged = true;
                }
                ++stats.evicted;
                continue;
            }
            // 3. Maestras vivas: la entrada sale del estado (el estado pasa a la de catálogo de su tipo, si sigue).
            auto liveVictim = live.end();
            for (auto it = live.begin(); it != live.end(); ++it)
                if (!it->second.variants.empty() && it->second.variants[0].lastUse < oldest)
                {
                    oldest = it->second.variants[0].lastUse;
                    liveVictim = it;
                }
            if (liveVictim == live.end())
                break;
            clearVariants(liveVictim->second.variants);
            live.erase(liveVictim);
            metaChanged = true;
            ++stats.evicted;
        }
    }

    // --- servir
    // -------------------------------------------------------------------------------------------------------

    std::uint64_t post(Job job)
    {
        job.ticket = ++nextTicket;
        const auto ticket = job.ticket;
        worker.post(std::move(job));
        return ticket;
    }

    /// Variantes de la entrada de `key` si sigue con la revisión `revision` (nullptr si cambió o desapareció).
    std::vector<Variant>* variantsOf(ThumbnailSource source, std::uint32_t plugin, const std::string& stem,
                                     std::uint64_t revision)
    {
        if (source == ThumbnailSource::Live)
        {
            const auto it = live.find(plugin);
            return it != live.end() && it->second.meta.revision == revision ? &it->second.variants : nullptr;
        }
        const auto it = catalog.find(stem);
        return it != catalog.end() && it->second.meta.revision == revision ? &it->second.variants : nullptr;
    }

    /// Sirve de `variants` (no vacío) el ancho min(maxWidth, maestra) o lo deriva en el hilo de trabajo.
    void serve(ThumbnailSource source, std::uint32_t plugin, const std::string& stem, const ThumbnailMeta& meta,
               std::vector<Variant>& variants, int maxWidth, const ImageCallback& done)
    {
        const auto& master = variants.front();
        const int target = std::min(maxWidth, master.width);
        for (auto& variant : variants)
            if (variant.width == target || variant.requested == target ||
                (&variant == &variants.front() && target >= master.width))
            {
                variant.lastUse = ++useCounter;
                variants.front().lastUse = variant.lastUse; // la entrada está en uso: su maestra tampoco es la vieja
                if (done)
                    done(ThumbnailImage{meta.revision, variant.width, variant.height, source, variant.jpeg});
                return;
            }
        Job job;
        job.kind = Job::Kind::Derive;
        job.source = master.jpeg;
        job.width = target;
        const auto ticket = post(std::move(job));
        continuations[ticket] = [this, source, plugin, stem, meta, done](Done& result)
        {
            ++stats.derived;
            if (!result.jpeg)
            {
                if (done)
                    done(std::nullopt);
                return;
            }
            if (auto* variants = variantsOf(source, plugin, stem, meta.revision))
            {
                if (!variants->empty())
                    variants->front().lastUse = ++useCounter;
                addVariant(*variants, result.width, result.height, result.jpeg, result.ticketWidth);
                enforceCap();
            }
            if (done)
                done(ThumbnailImage{meta.revision, result.width, result.height, source, result.jpeg});
        };
    }

    void requestLive(PluginId plugin, int maxWidth, const ImageCallback& done)
    {
        const auto it = live.find(plugin.value);
        if (it == live.end() || it->second.variants.empty())
        {
            if (done)
                done(std::nullopt);
            return;
        }
        const auto meta = it->second.meta;
        serve(ThumbnailSource::Live, plugin.value, {}, meta, it->second.variants, maxWidth, done);
    }

    void requestCatalog(const std::string& stem, int maxWidth, const ImageCallback& done)
    {
        const auto it = catalog.find(stem);
        if (it == catalog.end())
        {
            if (done)
                done(std::nullopt);
            return;
        }
        const auto meta = it->second.meta;
        if (!it->second.variants.empty())
        {
            serve(ThumbnailSource::Catalog, 0, stem, meta, it->second.variants, maxWidth, done);
            return;
        }
        if (!it->second.onDisk)
        {
            if (done)
                done(std::nullopt);
            return;
        }
        Job job;
        job.kind = Job::Kind::ReadDisk;
        job.stem = stem;
        const auto ticket = post(std::move(job));
        continuations[ticket] = [this, stem, meta, maxWidth, done](Done& result)
        {
            const auto entry = catalog.find(stem);
            const bool same = entry != catalog.end() && entry->second.meta.revision == meta.revision;
            if (!result.jpeg)
            {
                if (same && entry->second.variants.empty())
                {
                    catalog.erase(entry); // el archivo ya no está o no se lee
                    catalogChanged = true;
                    metaChanged = true;
                }
                if (done)
                    done(std::nullopt);
                return;
            }
            if (same)
            {
                if (entry->second.variants.empty())
                    addVariant(entry->second.variants, result.width, result.height, result.jpeg, result.width);
                enforceCap();
                if (const auto again = catalog.find(stem); again != catalog.end() && !again->second.variants.empty())
                {
                    serve(ThumbnailSource::Catalog, 0, stem, meta, again->second.variants, maxWidth, done);
                    return;
                }
            }
            // La entrada cambió mientras se leía: se sirve lo leído (coherente con `meta`).
            serveLoose(meta.revision, Variant{result.width, result.height, result.jpeg, 0, 0}, maxWidth, done);
        };
    }

    /// Sirve una imagen que ya no está en el almacén (la entrada cambió durante una lectura).
    void serveLoose(std::uint64_t revision, const Variant& master, int maxWidth, const ImageCallback& done)
    {
        if (maxWidth >= master.width)
        {
            if (done)
                done(ThumbnailImage{revision, master.width, master.height, ThumbnailSource::Catalog, master.jpeg});
            return;
        }
        Job job;
        job.kind = Job::Kind::Derive;
        job.source = master.jpeg;
        job.width = maxWidth;
        const auto ticket = post(std::move(job));
        continuations[ticket] = [this, revision, done](Done& result)
        {
            ++stats.derived;
            if (done)
                done(result.jpeg ? std::optional<ThumbnailImage>(ThumbnailImage{revision, result.width, result.height,
                                                                                ThumbnailSource::Catalog, result.jpeg})
                                 : std::nullopt);
        };
    }

    // --- resultados
    // ---------------------------------------------------------------------------------------------------

    void applyEncoded(Done& done, bool callbacks)
    {
        const auto it = captures.find(done.ticket);
        if (it == captures.end())
            return;
        auto pending = std::move(it->second);
        captures.erase(it);
        if (done.master.jpeg)
        {
            ++stats.encoded;
            stats.lastEncodeMs = done.ms;
            stats.maxEncodeMs = std::max(stats.maxEncodeMs, done.ms);
            stats.largestImageBytes = std::max(stats.largestImageBytes, done.master.jpeg->size());
            if (done.standard.jpeg)
                stats.largestImageBytes = std::max(stats.largestImageBytes, done.standard.jpeg->size());
            if (done.master.reencoded || done.standard.reencoded)
                ++stats.reencoded;

            const auto fill = [&](std::vector<Variant>& variants)
            {
                addVariant(variants, done.master.width, done.master.height, done.master.jpeg, done.master.width);
                if (done.standard.jpeg)
                    addVariant(variants, done.standard.width, done.standard.height, done.standard.jpeg,
                               options.defaultWidth);
            };

            // Viva: sólo si la instancia sigue siendo la misma (forget() la invalida).
            const auto generation = generations.find(pending.plugin.value);
            const bool current = (generation == generations.end() ? 0 : generation->second) == pending.generation;
            if (current)
            {
                auto entry = live.find(pending.plugin.value);
                if (entry != live.end() && entry->second.stem == pending.stem &&
                    sameImage(entry->second.signature, done.signature))
                {
                    ++stats.unchanged;
                    for (auto& variant : entry->second.variants)
                        variant.lastUse = ++useCounter;
                }
                else
                {
                    if (entry != live.end())
                        clearVariants(entry->second.variants);
                    auto& fresh = live[pending.plugin.value];
                    fresh.generation = pending.generation;
                    fresh.stem = pending.stem;
                    fresh.meta = {++nextRevision, done.master.width, done.master.height};
                    fresh.signature = done.signature;
                    fill(fresh.variants);
                    metaChanged = true;
                }
            }

            // Catálogo del tipo: la última imagen vista, si es distinta de la que tenía.
            auto& entry = catalog[pending.stem];
            const bool known = entry.signature.has_value() && (!entry.variants.empty() || entry.onDisk);
            if (!known || !sameImage(*entry.signature, done.signature))
            {
                clearVariants(entry.variants);
                entry.meta = {++nextRevision, done.master.width, done.master.height};
                entry.signature = done.signature;
                fill(entry.variants);
                catalogChanged = true;
                metaChanged = true;
                if (!options.directory.empty())
                {
                    Job job;
                    job.kind = Job::Kind::WriteDisk;
                    job.stem = pending.stem;
                    job.source = done.master.jpeg;
                    post(std::move(job));
                }
            }
            enforceCap();
        }
        if (callbacks && pending.applied)
            pending.applied();
    }

    void applyWritten(const Done& done)
    {
        if (done.ok)
        {
            ++stats.diskWrites;
            if (const auto it = catalog.find(done.stem); it != catalog.end())
            {
                it->second.onDisk = true;
                it->second.diskBytes = done.bytes;
            }
        }
        for (const auto& stem : done.purged)
        {
            ++stats.diskPurged;
            const auto it = catalog.find(stem);
            if (it == catalog.end())
                continue;
            it->second.onDisk = false;
            if (it->second.variants.empty())
            {
                catalog.erase(it);
                catalogChanged = true;
                metaChanged = true;
            }
        }
    }

    void applyIndex(const Done& done)
    {
        for (const auto& file : done.index)
        {
            if (catalog.count(file.stem) != 0)
                continue; // ya llegó una captura nueva de ese tipo
            CatalogEntry entry;
            entry.meta = {++nextRevision, file.width, file.height};
            entry.onDisk = true;
            entry.diskBytes = file.bytes;
            catalog.emplace(file.stem, std::move(entry));
            catalogChanged = true;
            metaChanged = true;
        }
        indexReady = true;
    }

    void applyResults(bool callbacks)
    {
        auto results = worker.take();
        for (auto& done : results)
            switch (done.kind)
            {
            case Job::Kind::Encode:
                applyEncoded(done, callbacks);
                break;
            case Job::Kind::Derive:
            case Job::Kind::ReadDisk:
                if (const auto it = continuations.find(done.ticket); it != continuations.end())
                {
                    auto continuation = std::move(it->second);
                    continuations.erase(it);
                    if (callbacks && continuation)
                        continuation(done);
                }
                break;
            case Job::Kind::WriteDisk:
                applyWritten(done);
                break;
            case Job::Kind::LoadIndex:
                applyIndex(done);
                break;
            }
    }

    ThumbnailStoreOptions options;
    std::uint64_t nextRevision = 0;
    std::uint64_t nextTicket = 0;
    std::uint64_t useCounter = 0;
    std::map<std::uint32_t, LiveEntry> live;
    std::map<std::string, CatalogEntry> catalog;
    std::map<std::uint32_t, std::uint64_t> generations;
    std::map<std::uint64_t, PendingCapture> captures;
    std::map<std::uint64_t, std::function<void(Done&)>> continuations;
    std::unordered_map<const JpegBytes*, std::size_t> held;
    std::size_t memoryBytes = 0;
    bool metaChanged = false;
    bool catalogChanged = true;
    bool indexReady = false;
    mutable std::shared_ptr<const CatalogIndex> snapshot;
    mutable bool snapshotStale = true;
    ThumbnailStats stats;
    Worker worker; ///< el último: se destruye (y se une) antes que lo que usan sus resultados
};

//======================================================================================================================
ThumbnailStore::ThumbnailStore(ThumbnailStoreOptions options) : impl_(std::make_unique<Impl>(std::move(options)))
{
}

ThumbnailStore::~ThumbnailStore() = default;

void ThumbnailStore::submit(PluginId plugin, PluginFormatId format, std::string_view uid, CapturedFrame frame,
                            std::function<void()> applied)
{
    auto& d = *impl_;
    Impl::PendingCapture pending;
    pending.plugin = plugin;
    pending.generation = d.generations[plugin.value];
    pending.stem = thumbnailFileStem(format, uid);
    pending.applied = std::move(applied);
    Job job;
    job.kind = Job::Kind::Encode;
    job.frame = std::move(frame);
    const auto ticket = d.post(std::move(job));
    d.captures.emplace(ticket, std::move(pending));
}

void ThumbnailStore::requestLive(PluginId plugin, int maxWidth, ImageCallback done)
{
    impl_->requestLive(plugin, std::clamp(maxWidth, kThumbnailMinRequestWidth, kThumbnailMaxRequestWidth), done);
}

void ThumbnailStore::requestCatalog(PluginFormatId format, std::string_view uid, int maxWidth, ImageCallback done)
{
    impl_->requestCatalog(thumbnailFileStem(format, uid),
                          std::clamp(maxWidth, kThumbnailMinRequestWidth, kThumbnailMaxRequestWidth), done);
}

bool ThumbnailStore::poll()
{
    auto& d = *impl_;
    d.applyResults(true);
    if (d.catalogChanged)
    {
        d.catalogChanged = false;
        d.snapshotStale = true;
    }
    const bool changed = d.metaChanged;
    d.metaChanged = false;
    return changed;
}

void ThumbnailStore::forget(PluginId plugin)
{
    auto& d = *impl_;
    ++d.generations[plugin.value];
    if (const auto it = d.live.find(plugin.value); it != d.live.end())
    {
        d.clearVariants(it->second.variants);
        d.live.erase(it);
        d.metaChanged = true; // lo recoge el próximo poll()
    }
}

std::optional<ThumbnailMeta> ThumbnailStore::live(PluginId plugin) const
{
    const auto it = impl_->live.find(plugin.value);
    if (it == impl_->live.end())
        return std::nullopt;
    return it->second.meta;
}

std::optional<ThumbnailMeta> ThumbnailStore::catalog(PluginFormatId format, std::string_view uid) const
{
    const auto it = impl_->catalog.find(thumbnailFileStem(format, uid));
    if (it == impl_->catalog.end())
        return std::nullopt;
    return it->second.meta;
}

std::shared_ptr<const ThumbnailStore::CatalogIndex> ThumbnailStore::catalogIndex() const
{
    auto& d = *impl_;
    if (d.snapshotStale || d.catalogChanged || !d.snapshot)
    {
        auto index = std::make_shared<CatalogIndex>();
        for (const auto& [stem, entry] : d.catalog)
            index->emplace(stem, entry.meta);
        d.snapshot = std::move(index);
        d.snapshotStale = false;
    }
    return d.snapshot;
}

std::map<std::uint32_t, ThumbnailMeta> ThumbnailStore::liveIndex() const
{
    std::map<std::uint32_t, ThumbnailMeta> out;
    for (const auto& [id, entry] : impl_->live)
        out.emplace(id, entry.meta);
    return out;
}

bool ThumbnailStore::waitIdle(std::chrono::milliseconds timeout)
{
    return impl_->worker.waitIdle(timeout);
}

bool ThumbnailStore::indexLoaded() const
{
    return impl_->indexReady;
}

ThumbnailStats ThumbnailStore::stats() const
{
    auto stats = impl_->stats;
    stats.memoryBytes = impl_->memoryBytes;
    stats.liveEntries = impl_->live.size();
    stats.catalogEntries = impl_->catalog.size();
    return stats;
}
} // namespace backlinedsp::plugins_detail
