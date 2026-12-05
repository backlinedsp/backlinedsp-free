#include "backlinedsp/ui/rack/PairingLogic.h"

#include <algorithm>
#include <cctype>

namespace backlinedsp::ui
{
namespace
{
bool parseIpv4(const std::string& text, int out[4])
{
    std::size_t pos = 0;
    for (int part = 0; part < 4; ++part)
    {
        if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos])))
            return false;
        int value = 0;
        std::size_t digits = 0;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
        {
            value = value * 10 + (text[pos] - '0');
            if (value > 255 || ++digits > 3)
                return false;
            ++pos;
        }
        out[part] = value;
        if (part < 3)
        {
            if (pos >= text.size() || text[pos] != '.')
                return false;
            ++pos;
        }
    }
    return pos == text.size();
}

/// 0 = red privada habitual (la que usa una tablet en la misma WiFi); 1 = el resto.
int rank(const int ip[4])
{
    if (ip[0] == 192 && ip[1] == 168)
        return 0;
    if (ip[0] == 10)
        return 0;
    if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31)
        return 0;
    return 1;
}

std::string percentEncode(const std::string& text)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text)
    {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            out += c;
        }
        else
        {
            out += '%';
            out += kHex[u >> 4];
            out += kHex[u & 0x0F];
        }
    }
    return out;
}
} // namespace

std::vector<std::string> orderAddresses(const std::vector<std::string>& addresses)
{
    struct Entry
    {
        std::string text;
        int rank;
    };
    std::vector<Entry> kept;
    for (const auto& address : addresses)
    {
        int ip[4];
        if (!parseIpv4(address, ip))
            continue;
        if (std::any_of(kept.begin(), kept.end(), [&](const Entry& e) { return e.text == address; }))
            continue;
        kept.push_back({address, rank(ip)});
    }
    std::stable_sort(kept.begin(), kept.end(), [](const Entry& a, const Entry& b) { return a.rank < b.rank; });
    std::vector<std::string> out;
    for (auto& entry : kept)
        out.push_back(std::move(entry.text));
    return out;
}

std::string buildPairingUrl(const std::string& address, std::uint16_t port, const std::string& token)
{
    if (address.empty() || port == 0)
        return {};
    std::string url = "http://" + address + ":" + std::to_string(port) + "/";
    if (!token.empty())
        url += "?token=" + percentEncode(token);
    return url;
}

PairingView describePairing(const PairingInputs& in)
{
    PairingView view;
    view.toggleLabel = "Permitir tablets en la red local";
    view.toggleOn = in.lan;
    view.toggleEnabled = in.linked;
    view.note =
        "El token cambia cada vez que se abre BacklineDSP: una tablet emparejada antes tendrá que volver a escanear.";
    if (in.remotesMax >= 0)
        view.remotesText =
            "Remotos conectados: " + std::to_string(in.remotesUsed) + " de " + std::to_string(in.remotesMax);
    else
        view.remotesText = "Remotos conectados: " + std::to_string(in.remotesUsed);

    if (!in.linked)
    {
        view.phase = PairingPhase::Unlinked;
        view.status = "Sin enlace con el motor.";
        view.detail = "Cuando vuelva el enlace podrás abrir o cerrar la red local desde aquí.";
        view.toggleEnabled = false;
        return view;
    }

    if (!in.lan)
    {
        view.phase = PairingPhase::LanOff;
        view.status = "La red local está cerrada: el motor sólo atiende a este equipo.";
        view.detail = "Al activarla, el motor cierra y vuelve a abrir su puerto: esta ventana y cualquier tablet "
                      "conectada se cortan un instante y reconectan solas. El audio no se interrumpe. La primera vez, "
                      "Windows puede preguntar si permites el acceso en tu red.";
        return view;
    }

    view.addresses = orderAddresses(in.addresses);
    view.selected = view.addresses.empty() ? 0 : std::min(in.selected, view.addresses.size() - 1);
    view.warning =
        "El código QR lleva la llave de acceso: quien lo escanee puede controlar BacklineDSP. Muéstralo sólo a "
        "quien debe verlo y cierra la red local al terminar.";

    if (view.addresses.empty())
    {
        view.phase = PairingPhase::NoNetwork;
        view.status = "La red local está abierta, pero este equipo no tiene ninguna dirección de red.";
        view.detail = "Conéctalo a la misma WiFi o red que la tablet y vuelve a abrir este panel.";
        return view;
    }

    view.url = buildPairingUrl(view.addresses[view.selected], in.port);
    if (view.url.empty())
    {
        view.phase = PairingPhase::NoNetwork;
        view.status = "La red local está abierta, pero el motor aún no ha publicado su puerto.";
        view.detail = "Espera un momento y vuelve a abrir este panel.";
        return view;
    }

    if (in.token.empty())
    {
        view.phase = PairingPhase::NoToken;
        view.status = "Abre esta dirección en la tablet (misma red):";
        view.detail = "No se pudo leer la llave de acceso, así que no hay código QR. Escribe el token en la tablet: lo "
                      "tienes en engine.json, en la carpeta de datos de BacklineDSP.";
        return view;
    }

    view.phase = PairingPhase::Ready;
    view.qrPayload = buildPairingUrl(view.addresses[view.selected], in.port, in.token);
    view.status = "Escanea el código con la cámara de la tablet, o abre esta dirección y escribe el token:";
    view.detail = view.addresses.size() > 1
                      ? "Este equipo tiene varias direcciones: si la tablet no conecta, prueba con otra."
                      : "La tablet debe estar en la misma red que este equipo.";
    view.tokenButtonLabel = in.revealToken ? "Ocultar token" : "Mostrar token";
    if (in.revealToken)
        view.tokenText = in.token;
    return view;
}
} // namespace backlinedsp::ui
