// Descripción de drivers ASIO sin buffers ni stream (WS-022). Ver AsioProbe.h. La parte de Windows sólo se compila con
// JUCE_ASIO=1: usa las cabeceras del SDK de ASIO que trae JUCE 8 (las mismas, con la misma licencia GPLv3, que compila
// juce_audio_devices en este árbol; en árboles con Pro JUCE_ASIO=0 y aquí no queda nada de ASIO).

#include "audio/AsioProbe.h"

#include "audio/DeviceFault.h" // WS-334 (3a)

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>

#if defined(_WIN32) && JUCE_ASIO
#define WS_ASIO_PROBE 1
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <objbase.h>

#include <juce_audio_devices/native/asio/iasiodrv.h>

namespace juce
{
// HWND de la ventana de mensajes de JUCE (juce_core, juce_Threads_windows.cpp): el mismo que JUCE pasa a init().
extern HWND juce_messageWindowHandle;
} // namespace juce
#else
#define WS_ASIO_PROBE 0
#endif

namespace backlinedsp::audio_detail
{
std::vector<int> asioBufferSizes(long minSize, long maxSize, long preferredSize, long granularity)
{
    std::vector<int> sizes;
    const auto addIfMissing = [&sizes](int size)
    {
        if (std::find(sizes.begin(), sizes.end(), size) == sizes.end())
            sizes.push_back(size);
    };
    if (granularity >= 0)
    {
        const int step = std::max(16, static_cast<int>(granularity));
        const int first = std::max(static_cast<int>((minSize + 15) & ~15L), step);
        for (int i = first; i <= std::min(6400, static_cast<int>(maxSize)); i += step)
            addIfMissing(step * (i / step));
    }
    else
    {
        for (int i = 0; i < 18; ++i)
        {
            const int s = 1 << i;
            if (s >= minSize && s <= maxSize)
                sizes.push_back(s);
        }
    }
    addIfMissing(static_cast<int>(preferredSize));
    std::sort(sizes.begin(), sizes.end());
    return sizes;
}

std::vector<std::string> asioChannelNames(std::vector<std::string> names)
{
    for (auto& name : names)
    {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
        name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(), name.end());
    }
    // StringArray::appendNumbersToDuplicates(false, true) de JUCE.
    for (std::size_t i = 0; i + 1 < names.size(); ++i)
    {
        const auto original = names[i];
        auto next = std::find(names.begin() + static_cast<std::ptrdiff_t>(i) + 1, names.end(), original);
        if (next == names.end())
            continue;
        int number = 0;
        names[i] = original + " (" + std::to_string(++number) + ")";
        while (next != names.end())
        {
            *next += " (" + std::to_string(++number) + ")";
            next = std::find(next + 1, names.end(), original);
        }
    }
    return names;
}

const std::vector<double>& asioCandidateSampleRates()
{
    static const std::vector<double> rates = []
    {
        std::vector<double> result;
        for (double rate : {8000.0, 11025.0, 12000.0})
            for (; rate <= 768000.0; rate *= 2)
                result.insert(std::upper_bound(result.begin(), result.end(), rate), rate);
        return result;
    }();
    return rates;
}

bool asioProbeAvailable()
{
    return WS_ASIO_PROBE != 0;
}

namespace
{
/// WS-334 (3a): el fallo de la descripción con su texto en español y su causa (`engine.cause.asio.*`).
void setFault(AudioDeviceDescription& d, const engine_texts::Cause& cause)
{
    const auto fault = DeviceFault::of(cause);
    d.error = fault.text;
    d.errorCause = fault.cause;
}
} // namespace

#if WS_ASIO_PROBE
namespace
{
constexpr int kMaxAsioChannels = 512;
constexpr int kMaxCandidateRates = 32;

/// Todo lo que se lee del driver, en memoria plana: la consulta corre bajo SEH y no puede tener objetos con destructor.
struct RawAsioQuery
{
    CLSID clsid{};
    HWND window = nullptr;
    int candidateCount = 0;
    double candidates[kMaxCandidateRates] = {};

    HRESULT createResult = E_FAIL;
    int stage = 0; ///< última fase alcanzada: 1 init, 2 canales, 3 nombres, 4 buffers, 5 tasas, 6 Release
    DWORD exception = 0;
    DWORD releaseException = 0;
    long initOk = 0;
    char driverError[512] = {};
    long channelsError = -1;
    long inputs = 0;
    long outputs = 0;
    char inputNames[kMaxAsioChannels][32] = {};
    char outputNames[kMaxAsioChannels][32] = {};
    long bufferError = -1;
    long minSize = 0;
    long maxSize = 0;
    long preferred = 0;
    long granularity = 0;
    double currentRate = 0.0;
    bool rateSupported[kMaxCandidateRates] = {};
};

void queryAsioDriver(RawAsioQuery* q)
{
    IASIO* asio = nullptr;
    __try
    {
        q->createResult =
            CoCreateInstance(q->clsid, nullptr, CLSCTX_INPROC_SERVER, q->clsid, reinterpret_cast<void**>(&asio));
        if (q->createResult == S_OK && asio != nullptr)
        {
            q->stage = 1;
            q->initOk = asio->init(q->window);
            if (q->initOk == 0)
                asio->getErrorMessage(q->driverError);
            else
            {
                char driverName[512] = {};
                asio->getDriverName(driverName); // como JUCE: algún driver lo espera tras init()
                q->stage = 2;
                q->channelsError = asio->getChannels(&q->inputs, &q->outputs);
                if (q->channelsError == ASE_OK)
                {
                    q->inputs = q->inputs < 0 ? 0 : (q->inputs > kMaxAsioChannels ? kMaxAsioChannels : q->inputs);
                    q->outputs = q->outputs < 0 ? 0 : (q->outputs > kMaxAsioChannels ? kMaxAsioChannels : q->outputs);
                    q->stage = 3;
                    for (long i = 0; i < q->inputs + q->outputs; ++i)
                    {
                        ASIOChannelInfo info = {};
                        info.isInput = i < q->inputs ? ASIOTrue : ASIOFalse;
                        info.channel = i < q->inputs ? i : i - q->inputs;
                        asio->getChannelInfo(&info);
                        std::memcpy(i < q->inputs ? q->inputNames[i] : q->outputNames[i - q->inputs], info.name,
                                    sizeof(info.name));
                    }
                }
                q->stage = 4;
                q->bufferError = asio->getBufferSize(&q->minSize, &q->maxSize, &q->preferred, &q->granularity);
                q->stage = 5;
                asio->getSampleRate(&q->currentRate);
                for (int k = 0; k < q->candidateCount; ++k)
                    q->rateSupported[k] = asio->canSampleRate(q->candidates[k]) == ASE_OK;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        q->exception = GetExceptionCode();
    }
    if (asio != nullptr)
    {
        q->stage = 6;
        __try
        {
            asio->Release(); // sin createBuffers ni start: el driver no tiene hilos de streaming que dejar vivos
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            q->releaseException = GetExceptionCode();
        }
    }
}

std::string toUtf8(const wchar_t* text, int length)
{
    if (length <= 0)
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(std::max(0, n)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, length, out.data(), n, nullptr, nullptr);
    return out;
}

/// Texto del driver: UTF-8 si lo es; si no, la página ANSI (como convertASIOString de JUCE).
std::string decodeDriverText(const char* text, std::size_t capacity)
{
    const auto length = static_cast<int>(strnlen(text, capacity));
    if (length == 0)
        return {};
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, length, nullptr, 0) > 0)
        return std::string(text, static_cast<std::size_t>(length));
    wchar_t wide[512] = {};
    const int n = MultiByteToWideChar(CP_ACP, 0, text, length, wide, 511);
    return toUtf8(wide, n);
}

std::wstring toWide(const std::string& utf8)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(std::max(0, n)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::wstring readString(HKEY key, const wchar_t* value)
{
    wchar_t buffer[512] = {};
    DWORD size = sizeof(buffer) - sizeof(wchar_t);
    DWORD type = 0;
    if (RegQueryValueExW(key, value, nullptr, &type, reinterpret_cast<BYTE*>(buffer), &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ))
        return {};
    return buffer;
}

/// ¿Está registrada la clase con InprocServer32? (checkClassIsOk de JUCE, sin recorrer todo HKCR\CLSID)
bool classIsRegistered(const std::wstring& clsid)
{
    HKEY key = nullptr;
    const auto path = L"CLSID\\" + clsid + L"\\InprocServer32";
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    const bool ok = !readString(key, nullptr).empty();
    RegCloseKey(key);
    return ok;
}

/// CLSID del driver con ese nombre, con las mismas reglas que ASIOAudioIODeviceType::scanForDevices.
bool findAsioClsid(const std::string& wantedUtf8, CLSID& clsid)
{
    const auto wanted = toWide(wantedUtf8);
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &root) != ERROR_SUCCESS)
        return false;
    bool found = false;
    wchar_t keyName[256] = {};
    for (DWORD i = 0; !found && RegEnumKeyW(root, i, keyName, 256) == ERROR_SUCCESS; ++i)
    {
        const std::wstring key = keyName;
        if (key.rfind(L"ASIO DirectX Full Duplex", 0) == 0 || key == L"ASIO Multimedia Driver")
            continue;
        HKEY sub = nullptr;
        if (RegOpenKeyExW(root, keyName, 0, KEY_READ, &sub) != ERROR_SUCCESS)
            continue;
        const auto classId = readString(sub, L"clsid");
        auto description = readString(sub, L"description");
        if (description.empty())
            description = key;
        if (!classId.empty() && description == wanted && classIsRegistered(classId))
            found = CLSIDFromString(classId.c_str(), &clsid) == S_OK;
        RegCloseKey(sub);
    }
    RegCloseKey(root);
    return found;
}

std::string hexCode(unsigned long code)
{
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08lX", code);
    return text;
}

AudioDeviceDescription describeOnSta(const std::string& name)
{
    AudioDeviceDescription d;
    d.method = DescribeMethod::DriverQuery;
    auto q = std::make_unique<RawAsioQuery>();
    if (!findAsioClsid(name, q->clsid))
    {
        d.method = DescribeMethod::None;
        setFault(d, engine_texts::causeAsioNoDriver(name));
        return d;
    }
    // Ventana para init(): la de mensajes de JUCE sólo si es de este hilo. Desde el hilo de sondas se usa una ventana
    // propia (de sólo mensajes): si el driver hace SendMessage a la ventana de main mientras main espera el candado de
    // enumeración, los dos hilos se quedarían esperándose.
    HWND ownWindow = nullptr;
    const HWND juceWindow = juce::juce_messageWindowHandle;
    if (juceWindow != nullptr && GetWindowThreadProcessId(juceWindow, nullptr) == GetCurrentThreadId())
        q->window = juceWindow;
    else
    {
        ownWindow = CreateWindowExW(0, L"STATIC", L"backlinedsp-asio-probe", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                    nullptr, nullptr);
        q->window = ownWindow != nullptr ? ownWindow : GetDesktopWindow();
    }
    const auto& candidates = asioCandidateSampleRates();
    q->candidateCount = static_cast<int>(std::min<std::size_t>(candidates.size(), kMaxCandidateRates));
    std::copy_n(candidates.begin(), q->candidateCount, q->candidates);

    queryAsioDriver(q.get());
    if (ownWindow != nullptr)
        DestroyWindow(ownWindow);

    if (q->exception != 0)
        setFault(d, engine_texts::causeAsioFaulted(static_cast<int>(q->stage), hexCode(q->exception)));
    else if (q->createResult != S_OK)
        setFault(d, engine_texts::causeAsioLoadFailed(hexCode(static_cast<unsigned long>(q->createResult))));
    else if (q->initOk == 0)
        setFault(d, engine_texts::causeAsioInitFailed(decodeDriverText(q->driverError, sizeof(q->driverError))));
    else if (q->channelsError != ASE_OK)
        setFault(d, engine_texts::causeAsioNoChannels(static_cast<int>(q->channelsError)));
    else if (q->bufferError != ASE_OK)
        setFault(d, engine_texts::causeAsioNoBuffers(static_cast<int>(q->bufferError)));
    if (q->releaseException != 0 && d.error.empty())
        setFault(d, engine_texts::causeAsioReleaseFaulted(hexCode(q->releaseException)));
    if (!d.error.empty())
    {
        d.method = DescribeMethod::None;
        return d;
    }

    std::vector<std::string> inputs, outputs;
    for (long i = 0; i < q->inputs; ++i)
        inputs.push_back(decodeDriverText(q->inputNames[i], sizeof(q->inputNames[i])));
    for (long i = 0; i < q->outputs; ++i)
        outputs.push_back(decodeDriverText(q->outputNames[i], sizeof(q->outputNames[i])));
    d.inputNames = asioChannelNames(std::move(inputs));
    d.outputNames = asioChannelNames(std::move(outputs));
    d.bufferSizes = asioBufferSizes(q->minSize, q->maxSize, q->preferred, q->granularity);
    d.defaultBufferSize = static_cast<int>(q->preferred);
    for (int k = 0; k < q->candidateCount; ++k)
        if (q->rateSupported[k])
            d.sampleRates.push_back(q->candidates[k]);
    if (d.sampleRates.empty() && q->currentRate > 0.0)
        d.sampleRates.push_back(static_cast<double>(static_cast<int>(q->currentRate))); // como JUCE
    d.currentSampleRate = q->currentRate;
    return d;
}
} // namespace

AudioDeviceDescription describeAsioDriver(const std::string& name)
{
    const auto t0 = std::chrono::steady_clock::now();
    AudioDeviceDescription d;
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (hr == RPC_E_CHANGED_MODE)
    {
        // Hilo MTA: un driver ASIO (ThreadingModel=Apartment) no expone IASIO a través de apartamentos; se describe
        // en un hilo STA de un solo uso.
        std::thread sta([&] { d = describeAsioDriver(name); });
        sta.join();
        return d;
    }
    d = describeOnSta(name);
    if (SUCCEEDED(hr))
        CoUninitialize();
    d.elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return d;
}
#else
AudioDeviceDescription describeAsioDriver(const std::string& name)
{
    AudioDeviceDescription d;
    setFault(d, engine_texts::causeAsioNotCompiled(name));
    return d;
}
#endif
} // namespace backlinedsp::audio_detail
