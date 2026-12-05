#pragma once

// WS-253 (a): la lista de avisos. Es el único sitio donde viven los avisos que no se van solos (los de «la interfaz se
// cierra sola», el resumen de carga, el estado del reinicio, los solos quitados, la sesión recuperada…): ya no hay
// cajas flotantes, el indicador «Avisos» de la franja de modos los cuenta y la lista (se abre sólo si la tocas) los
// enseña. Lógica pura y sin JUCE.
//
// Cada entrada lleva su hora, si ya se vio (abrir la lista las marca como vistas) y si afecta al sonido
// (`affectsSound`: el indicador se pone en rojo mientras siga `active`, o sea vigente; `resolve` lo apaga sin borrar la
// entrada). Una entrada con la misma clave se SUSTITUYE en su sitio (no se duplica) y, si no cambió nada, no vuelve a
// marcarse como nueva. La lista guarda lo ocurrido desde que se abrió la sesión (`clearSession` la vacía al abrir otra)
// y tiene un tope de entradas (`kMaxEntries`): al pasarse se descartan las más antiguas, nunca un fallo vigente
// mientras haya otra cosa que descartar.
// @thread main

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
/// Qué es cada aviso (sólo se usa para distinguir estados de la misma clave, p. ej. los del reinicio del motor).
enum class NoticeRank : std::uint8_t
{
    Restart,  ///< confirmación del reinicio, «Reiniciando el motor…», «El motor no ha vuelto a arrancar…»
    UiGaveUp, ///< V3
    UiLost,   ///< V1
    Session,  ///< WS-249 (b): fallo al guardar o abrir, sesión recuperada de un autoguardado, archivo que no se abrió
    Listen,   ///< WS-252 (c): «Se han quitado los solos…» (la salida de escucha cambió o ya no está)
    Version,  ///< V4
    LoadSummary, ///< resumen de la carga de la sesión (WS-223 b)
    Data,        ///< migración de los datos de Workstage (WS-230 d)
    Import,      ///< sesión antigua abierta como importación (WS-230 d)
    Adopted,     ///< V2
    Engine,      ///< WS-253 (a): aviso del motor sin tratamiento propio (plugin.latencyDiffers, etc.)
    Report       ///< WS-253 (a): «Informe guardado en…», con «Abrir carpeta»
};

struct CenterNotice
{
    std::string key; ///< identifica al aviso ("ui.loss", "engine.version", "load.summary", "ui.adopted")
    NoticeRank rank = NoticeRank::Adopted;
    bool warning = true; ///< false = informativo (sin relieve en la lista)
    std::string text;
    std::string action;        ///< vacío = sin botón de acción
    bool actionEnabled = true; ///< false = el botón sale atenuado (reiniciar el motor con SHOW activo)
    /// WS-253 (a): afecta al sonido: mientras siga vigente (`active`) el indicador está en rojo.
    bool affectsSound = false;
    /// WS-253 (a): se vacía al abrir otra sesión. Los avisos del motor y de la interfaz (V1–V4, reinicio) no son de la
    /// sesión: siguen mientras duren.
    bool sessionScoped = true;
    // ---- Los pone la lista (no quien publica)
    bool active = true;    ///< sigue vigente (false = resuelto: queda en la lista pero ya no pone el indicador en rojo)
    bool seen = false;     ///< ya se abrió la lista desde que apareció
    std::int64_t atMs = 0; ///< reloj de pared (ms desde 1970) de cuando apareció o cambió su texto
};

/// Cómo luce el indicador «Avisos» de la franja de modos.
enum class AlertsLook : std::uint8_t
{
    Off,   ///< sin avisos nuevos ni fallos vigentes
    Amber, ///< hay avisos sin ver
    Red    ///< algún aviso afecta al sonido y sigue vigente
};

struct AlertsState
{
    AlertsLook look = AlertsLook::Off;
    int count = 0; ///< avisos sin ver, más los fallos vigentes ya vistos
    friend bool operator==(const AlertsState&, const AlertsState&) = default;
};

class NoticeCenter
{
public:
    /// Entradas que guarda la lista como mucho (el resto de las más antiguas se descarta).
    static constexpr std::size_t kMaxEntries = 50;

    /// Añade el aviso, o sustituye al que tenga su clave (en su sitio: conserva el orden de llegada). Si la clave ya
    /// estaba y nada cambió, no hace nada (no se vuelve a marcar como nuevo). `nowMs` = reloj de pared. true si cambió.
    bool upsert(CenterNotice notice, std::int64_t nowMs = 0);
    /// Quita el aviso `key` (la causa desapareció del todo: no merece quedar en la lista). true si estaba.
    bool remove(const std::string& key);
    /// El fallo `key` ya no sigue vigente: queda en la lista pero deja de poner el indicador en rojo. true si cambió.
    bool resolve(const std::string& key);
    /// Abrir la lista: todo lo que había pasa a visto. true si alguno no lo estaba.
    bool markAllSeen();
    /// Abrir otra sesión: se van los avisos de la sesión. true si quitó alguno. WS-253 (b): los avisos del motor pueden
    /// llegar un instante ANTES de que el estado cuente que la sesión cambió (`plugin.loadFailed`,
    /// `session.pluginMissing` de la carga que acaba de empezar): los avisos del motor (clave «engine.notice.…») que
    /// llegaron después de `keepAfterMs` (reloj de pared) son de la sesión nueva y se conservan. WS-258: `AppShell`
    /// sella los avisos con un reloj lógico (siempre > que el del refresco anterior), así que no hay empate de
    /// milisegundo.
    bool clearSession(std::int64_t keepAfterMs = INT64_MAX);
    [[nodiscard]] bool contains(const std::string& key) const;
    [[nodiscard]] const CenterNotice* find(const std::string& key) const;
    [[nodiscard]] std::size_t size() const noexcept
    {
        return items_.size();
    }
    /// Lo que enseña el indicador.
    [[nodiscard]] AlertsState state() const;
    /// Cuántos no se han visto.
    [[nodiscard]] int unseenCount() const;
    /// ¿Hay algún fallo que afecte al sonido y siga vigente?
    [[nodiscard]] bool hasActiveFailure() const;
    /// Para la lista: primero los fallos vigentes que afectan al sonido, luego lo demás, lo más reciente primero. Los
    /// punteros valen hasta el próximo cambio.
    [[nodiscard]] std::vector<const CenterNotice*> listOrder() const;

private:
    void trim();
    std::vector<CenterNotice> items_; ///< en el orden de llegada
};
} // namespace backlinedsp::ui
