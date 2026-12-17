#pragma once

// Lógica pura (sin JUCE) del panel de emparejamiento de tablets (WS-037 b, ADR-0003 y ADR-0008): qué enseña el panel
// según el estado de red del motor, la URL que lleva el QR y los avisos de seguridad. Probada sin ventanas.
//
// El token es la llave de acceso (ADR-0003): quien lo tenga controla el motor. Por eso el texto del panel nunca lo
// imprime salvo que el usuario lo pida con "Mostrar token"; el QR sí lo lleva (es el modo cómodo de pasarlo) y sólo se
// dibuja con la LAN abierta y el panel visible.

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/QrCode.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Lo que el panel sabe del motor en cada refresco. Lo rellena AppShell con RackState::network y el token de
/// engine.json.
struct PairingInputs
{
    bool linked = true; ///< hay enlace vivo con el motor (con el enlace caído no se puede abrir ni cerrar la LAN)
    bool lan = false;
    std::uint16_t port = 0;
    std::vector<std::string> addresses; ///< tal como las publica el motor
    std::string token;                  ///< el de engine.json; vacío = no se pudo leer
    std::size_t selected = 0;           ///< dirección elegida (índice en la lista ya ordenada)
    bool revealToken = false;
    int remotesUsed = 0;
    int remotesMax = -1; ///< -1 = ilimitado
};

enum class PairingPhase
{
    Unlinked,  ///< sin enlace con el motor
    LanOff,    ///< la LAN está cerrada: sólo el interruptor y la explicación
    NoNetwork, ///< LAN abierta pero la máquina no tiene ninguna dirección IPv4 que mostrar
    NoToken,   ///< LAN abierta y direcciones, pero no se pudo leer el token: se enseña la URL sin QR
    Ready      ///< LAN abierta, dirección y token: URL y QR
};

struct PairingView
{
    PairingPhase phase = PairingPhase::LanOff;
    std::string title = i18n::tr("app.pairing.title");
    std::string toggleLabel; ///< texto del interruptor
    bool toggleOn = false;
    bool toggleEnabled = true;
    std::string status;                 ///< una frase: qué está pasando ahora
    std::string detail;                 ///< aviso o instrucción bajo el estado (corte, cortafuegos, qué hacer sin QR)
    std::string warning;                ///< aviso de seguridad (sólo con la LAN abierta)
    std::vector<std::string> addresses; ///< "192.168.1.20", mejores primero
    std::size_t selected = 0;           ///< índice resaltado en `addresses`
    std::string url;                    ///< "http://192.168.1.20:9470/": se muestra grande; nunca lleva el token
    std::string qrPayload;              ///< URL con `?token=`; vacío si no hay QR que dibujar
    std::string tokenButtonLabel;       ///< "Mostrar token" / "Ocultar token"; vacío si no hay token
    std::string tokenText;              ///< el token, sólo con `revealToken`; si no, vacío
    std::string remotesText;            ///< "Remotos conectados: 0 de 1"
    std::string note;                   ///< pie: cómo se cambia el token

    friend bool operator==(const PairingView&, const PairingView&) = default;
};

/// Ordena las direcciones: primero las de redes privadas habituales (192.168.x.x, 10.x.x.x, 172.16-31.x.x) y, dentro de
/// cada grupo, el orden que dio el motor; quita duplicados y lo que no sea un IPv4 con cuatro números. Pura.
[[nodiscard]] std::vector<std::string> orderAddresses(const std::vector<std::string>& addresses);

/// `http://<dirección>:<puerto>/` o, con token, `.../?token=<token codificado>`. El puerto 0 o una dirección vacía dan
/// texto vacío. Pura.
[[nodiscard]] std::string buildPairingUrl(const std::string& address, std::uint16_t port,
                                          const std::string& token = {});

/// Decide qué enseña el panel. Pura.
[[nodiscard]] PairingView describePairing(const PairingInputs& inputs);
} // namespace backlinedsp::ui
