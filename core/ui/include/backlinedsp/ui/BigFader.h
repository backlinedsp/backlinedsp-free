#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/FaderGrip.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"

#include <array>
#include <cstdint>
#include <functional>
#include <utility>

namespace backlinedsp::ui
{
/// Fader vertical grande de la v2 (tira de canal): el valor va arriba en `value` (Plex Mono SemiBold, «−6,0 dB»),
/// debajo el carril sobre `surface3` con el relleno `accent` hasta el tirador y las marcas de 0, −12, −24 y −48 dB. El
/// tirador ocupa todo el ancho del componente (zona de agarre >= `ctl` y >= 44 px) y su alto es 3/4 de `ctl`.
/// Interacción (WS-277): sólo el MANDO agarra (su zona, invisible, mide al menos `ctl` a lo largo del recorrido) y se
/// arrastra sin salto; un clic o toque en el carril no cambia nada ni manda nada. Rueda del ratón: 1 dB por muesca (0,1
/// con Mayús; panel táctil: 12 dB por unidad, inercia ignorada), con la salvaguarda de `rack/FaderGestureLogic.h` (≥
/// 250 ms con el puntero encima y sin desplazamiento ajeno en curso, `WheelLatch`). Flechas arriba y abajo (1 dB; Mayús
/// 0,1 dB), Inicio o doble toque SOBRE EL MANDO = 0 dB. Alto razonable: entre `faderMin` y `faderMax` de las métricas.
/// Escala dB de `MeterScale.h` (−60 a +6).
///
/// WS-180 (c) «Consola»: la lectura en dB (24 px, mono) va centrada encima; el tirador (≥ `ctl` de ancho) y el carril
/// van centrados y a su derecha, fuera del tirador, la escala +6, 0, −6, −12, −24, −48 y −∞ con una raya por marca. Las
/// rayas y el tirador salen de la MISMA fórmula (`faderYForDb`, rack/ConsoleStripLogic.h): una marca está exactamente
/// donde el fader vale ese dB. Si el componente es tan estrecho que la escala no cabe junto a un tirador de `ctl` px
/// (columna estrecha en Táctil), se pintan sólo las rayas junto al carril y el tirador ocupa todo el ancho, como antes.
/// Toda la superficie del componente es zona de agarre (≥ 44 / 56 px de ancho).
///
/// Invariantes del agarre (WS-277, rondas 3 a 5): el agarre se ancla al puntero en pantalla (`moved`, `resized` y el
/// origen en cada `mouseDrag` lo re-anclan; un puntero quieto no emite nada) y pertenece al puntero que lo abrió.
/// SUPUESTO: ningún antecesor aplica una transformación de escala durante un arrastre (hoy no existe en la jerarquía);
/// si algún día la hay, la distancia de agarre (en píxeles locales) dejaría de equivaler a la de pantalla.
///
/// API: `setValueDb(db, notify)`, `valueDb()`, `onValueChanged(db)`, `onGesture(begin)` (para `param.gesture`/agrupar
/// cambios a 60 Hz como mucho; ese agrupado lo hace quien conecta el motor). @thread main
class BigFader : public DesignComponent
{
public:
    BigFader();

    void setValueDb(float db, bool notify = false);
    [[nodiscard]] float valueDb() const noexcept
    {
        return valueDb_;
    }
    /// WS-214: recorrido propio (la ganancia de entrada, −24…+12 dB desde WS-229). Con el recorrido por defecto
    /// (−60…+6) el fader es el de siempre; con otro, la escala lleva las marcas del recorrido (con −24…+12: +12, +6, 0,
    /// −6, −12, −18, −24) y el 0 dB sigue marcado.
    void setRange(float minDb, float maxDb);
    [[nodiscard]] float minDb() const noexcept
    {
        return minDb_;
    }
    [[nodiscard]] float maxDb() const noexcept
    {
        return maxDb_;
    }
    /// WS-214: con `false` no pinta la cifra de arriba (la franja de entrada la enseña en su propio botón, que también
    /// la teclea); el alto de la línea se conserva para que dos faders con y sin cifra queden alineados.
    void setValueShown(bool shown);
    /// WS-214: un toque en la línea del valor (arriba) lo avisa y no arrastra: la pantalla de plugin abre ahí el
    /// tecleo.
    std::function<void()> onValueTap;
    /// WS-214: si está puesto, la segunda pulsación de un doble toque (`getNumberOfClicks() >= 2` en `mouseDown`) no
    /// manda nada al pulsar: si el puntero se mueve más que `kDragThresholdPx` el gesto pasa a ser un arrastre normal
    /// (sin 0 dB); si se suelta sin arrastrar llama a este gancho (la única orden) y el `mouseDoubleClick` posterior no
    /// hace nada. Sin él, el fader es el de siempre (el del canal y el de la tira del Rack).
    std::function<void()> onSecondPress;
    /// ¿Esta fila (coordenadas del componente) es la zona de tecleo? Sólo con la cifra visible y un `onValueTap`
    /// puesto: sin banda de cifra no hay zona de tecleo.
    [[nodiscard]] bool isValueTapZone(float y) const noexcept
    {
        return valueShown_ && static_cast<bool>(onValueTap) && y < static_cast<float>(metrics().valueLine);
    }
    /// Alto de la línea del valor, en la parte de arriba.
    [[nodiscard]] int valueLineHeight() const noexcept
    {
        return metrics().valueLine;
    }

    /// Ancho mínimo de la zona de agarre.
    [[nodiscard]] int minWidth() const noexcept
    {
        return std::max(metrics().ctl, 44);
    }
    [[nodiscard]] int preferredHeight() const
    {
        return metrics().faderMin + metrics().valueLine;
    }
    [[nodiscard]] juce::Rectangle<float> trackBounds() const;
    [[nodiscard]] juce::String valueText() const;

    /// WS-180 (c): fila (coordenadas del componente) de un valor en dB y valor de una fila. Misma fórmula para el
    /// tirador, las rayas de la escala y el clic.
    [[nodiscard]] float yForDb(float db) const;
    [[nodiscard]] float dbForY(float y) const;
    /// Cabeza del fader con el valor dado (zona de agarre visible).
    [[nodiscard]] juce::Rectangle<float> thumbBounds(float db) const;
    /// Ancho del tirador (≥ `ctl` cuando la escala cabe a su lado).
    [[nodiscard]] int thumbWidth() const;
    /// `true` si la escala con rótulos cabe a la derecha del tirador.
    [[nodiscard]] bool scaleFits() const;
    /// Primera columna de píxeles de las rayas de la escala (sólo si `scaleFits()`), y su largo.
    [[nodiscard]] int scaleTickX() const;
    /// Las marcas de la escala con su fila y si llevan rótulo (las que usa `paint`).
    [[nodiscard]] std::array<FaderMark, kFaderMarkCount> scaleMarks() const;
    static constexpr int kTickLength = 4;
    static constexpr int kZeroTickOut =
        8;                             ///< WS-226: cuánto sale a la izquierda del carril la raya del 0 dB (sin sitio)
    static constexpr int kTickGap = 4; ///< hueco entre la raya y el rótulo (la raya + «−12» se leería «−−12» más cerca)
    /// Ancho del rótulo más ancho de la escala.
    [[nodiscard]] int scaleLabelWidth() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    std::function<void(float)> onValueChanged;
    std::function<void(bool)> onGesture;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    /// WS-277 (ronda 3): si la geometría cambia a mitad de un arrastre, el agarre se vuelve a anclar al valor actual
    /// (el puntero quieto en pantalla no mueve nada).
    void moved() override;
    void resized() override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;
    /// WS-277 (a): cierra el gesto de rueda si pasó `kWheelGestureEndMs` sin rueda (lo llama el temporizador interno;
    /// los tests, con el reloj inyectado de `WheelLatch`).
    void pollWheelGesture();
    /// WS-277 (ronda 5): ¿puede el puntero `sourceIndex` tocar el agarre? Con un arrastre abierto o una segunda
    /// pulsación pendiente, sólo el puntero que lo abrió; sin agarre, cualquiera.
    [[nodiscard]] bool acceptsPointer(int sourceType, int sourceIndex) const noexcept
    {
        return grip_.acceptsPointer(sourceType, sourceIndex);
    }
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    /// WS-277 (ronda 2): ocultarlo, desactivarlo o sacarlo del padre con un gesto abierto (rueda o arrastre) lo cierra
    /// con `onGesture(false)`, para que quien escucha emita el valor final.
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void enablementChanged() override;
    void styleChanged() override
    {
        labelWidth_ = -1;
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    friend struct FaderTestAccess;
    [[nodiscard]] int thumbHeight() const
    {
        return std::max(24, metrics().ctl * 3 / 4);
    }
    /// Ancho que necesita la escala a la derecha del tirador: hueco, raya, hueco y rótulo.
    [[nodiscard]] int scaleRoom() const;
    void closeOpenGestures();
    [[nodiscard]] bool admits(const juce::MouseEvent& e);
    void setFromY(float y);
    void commit(float db);

    [[nodiscard]] bool customRange() const noexcept
    {
        return minDb_ != kMinDb || maxDb_ != kMaxDb;
    }
    [[nodiscard]] float clampToRange(float db) const noexcept;
    float minDb_ = kMinDb;
    float maxDb_ = kMaxDb;
    float valueDb_ = 0.0f;
    bool dragging_ = false;
    bool tappingValue_ = false;
    bool swallow_ = false;            ///< el `mouseDoubleClick` que sigue a una segunda pulsación no hace nada
    bool secondPending_ = false;      ///< segunda pulsación sin decidir: ¿arrastre o suelta?
    juce::Point<float> secondDownAt_; ///< puntero de la segunda pulsación, en coordenadas globales
    static constexpr float kDragThresholdPx = 4.0f;
    bool valueShown_ = true;
    FaderGrip grip_{*this, FaderGrip::Axis::Vertical,
                    [this] { return yForDb(valueDb_); }}; ///< WS-277: agarre y rueda comunes
    mutable int labelWidth_ = -1; ///< ancho del rótulo más ancho de la escala (caché por estilo)
};
} // namespace backlinedsp::ui
