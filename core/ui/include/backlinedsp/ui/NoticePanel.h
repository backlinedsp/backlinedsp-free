#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/IconButton.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

// WS-223 (b y c): el panel de avisos. Un solo componente con dos usos:
//  · LISTA DE AVISOS (WS-253 a, ronda 4, N7 = Q): una fila por aviso, con su hora, su texto ENTERO (en las líneas que
//    haga falta, nunca cortado) y, si la tiene, su botón de acción. Va EMBEBIDA como la parte «Avisos» del panel de
//    avisos y cortes (`CortesPanel`): sin tarjeta, cabecera ni velo propios (los pone el panel que la aloja), sólo
//    las filas con su desplazamiento. Se abre al tocar el indicador de la barra superior; nunca sola.
//  · DETALLES de la carga de una sesión («Ver detalles» del resumen): una fila por aviso del motor con su etiqueta
//    (FALTA, CORREGIDO, OTRA VERSIÓN) y su texto tal cual; con «Copiar» y «Cerrar» abajo.
// Es una capa de la ventana (velo + tarjeta centrada). Nunca se sale de la ventana: con muchas filas la lista se
// desplaza (rueda, arrastre o barra). Todo son botones reales (tabulador, Intro/Espacio); Escape cierra el panel.
// Cerrar el panel (su «✕» o «Cerrar») no descarta ningún aviso. El velo deja pasar el ratón por el hueco de PÁNICO.
// @thread main
namespace backlinedsp::ui
{
struct NoticePanelRow
{
    std::string key;    ///< identifica la fila ante quien escucha (la clave del aviso)
    std::string label;  ///< vacío = sin etiqueta (la lista de avisos)
    std::string text;   ///< UTF-8, entero
    std::string action; ///< vacío = sin botón de acción
    bool closable =
        false; ///< lleva «✕» (ninguna fila de la lista lo lleva desde WS-253 a; queda por si una vista lo pide)
    bool muted = false;        ///< etiqueta en gris (OTRA VERSIÓN) en vez de ámbar
    bool alert = false;        ///< etiqueta en el rojo de error (ERROR)
    std::string helpId;        ///< ayuda «?» de su botón de acción (vacío = la general de la lista, `notice.action`)
    bool actionEnabled = true; ///< false = el botón sale atenuado y no hace nada (p. ej. «Reiniciar el motor» con SHOW)
};

class NoticePanel : public DesignComponent
{
public:
    enum class Kind : std::uint8_t
    {
        List,
        Details
    };

    NoticePanel();
    ~NoticePanel() override;

    /// Abre (o actualiza si ya estaba abierto) el panel con `rows`.
    void open(Kind kind, const std::string& title, std::vector<NoticePanelRow> rows);
    /// Cambia las filas de un panel abierto (se conserva el desplazamiento).
    void setRows(std::vector<NoticePanelRow> rows);
    void hide();
    /// Abierto: la lista embebida sólo cuenta como abierta mientras se ve (su parte del panel de avisos está a la
    /// vista).
    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] Kind kind() const noexcept
    {
        return kind_;
    }
    /// Lleva el foco del teclado al «✕» del panel (si el panel se ve en una ventana).
    void focusFirst();
    /// Por donde el velo deja pasar el ratón y el dedo (PÁNICO y SHOW funcionan siempre).
    void setPassHole(juce::Rectangle<int> hole);
    /// WS-253 (a), ronda 4: la lista va embebida en otro panel (la parte «Avisos» de `CortesPanel`): ocupa todo su
    /// rectángulo, sin tarjeta, cabecera, «✕» ni velo, y ni cierra con Esc ni al tocar fuera (lo hace quien la aloja).
    void setEmbedded(bool embedded);
    [[nodiscard]] bool embedded() const noexcept
    {
        return embedded_;
    }
    /// Alto que pide la lista embebida con ancho `width` (sin pasar de `maxHeight`; con más contenido, se desplaza).
    [[nodiscard]] int embeddedHeightFor(int width, int maxHeight);
    /// Pone las filas de la lista embebida y la deja «abierta» (sin tocar foco ni capas). Sin filas dice
    /// `setEmptyText`.
    void showEmbedded(std::vector<NoticePanelRow> rows);
    /// WS-253 (a): la lista se ancla bajo `topInset` (el borde inferior de la barra superior, en coordenadas del panel)
    /// y pegada a `rightEdge` (el borde derecho del indicador). Con `topInset` <= 0 la tarjeta va centrada como
    /// siempre.
    void setAnchor(int topInset, int rightEdge);
    /// WS-253 (a): un toque en `where` (coordenadas del panel). Si la lista está abierta y el toque cae fuera de su
    /// tarjeta, la cierra y devuelve true (es lo que hace `mouseDown`; público para pruebas).
    bool tapOutside(juce::Point<int> where);
    /// WS-253 (a): lo que dice la lista cuando no hay ninguna fila («Sin avisos desde que abriste la sesión.»).
    void setEmptyText(const std::string& text);
    [[nodiscard]] bool anchored() const noexcept
    {
        return kind_ == Kind::List && topInset_ > 0;
    }

    // ---- Para pruebas y capturas
    [[nodiscard]] juce::Rectangle<int> cardBounds() const noexcept
    {
        return card_;
    }
    [[nodiscard]] int rowCount() const noexcept
    {
        return static_cast<int>(rows_.size());
    }
    /// Rectángulo de la fila `i` en coordenadas del panel (puede estar fuera del hueco visible si hay desplazamiento).
    [[nodiscard]] juce::Rectangle<int> rowBounds(int i) const;
    [[nodiscard]] std::vector<std::string> rowLines(int i) const;
    /// WS-258 (D2): el icono ⊗ de la fila `i` (sólo los fallos vigentes) en coordenadas del panel; vacío si no lo
    /// lleva.
    [[nodiscard]] juce::Rectangle<int> rowIconBounds(int i) const;
    /// WS-258 (D2): el rectángulo del texto de la fila `i` en coordenadas del panel (las horas y los textos se
    /// alinean).
    [[nodiscard]] juce::Rectangle<int> rowTextBounds(int i) const;
    [[nodiscard]] IconButton* actionButton(int i) const;
    [[nodiscard]] IconButton* rowCloseButton(int i) const;
    [[nodiscard]] IconButton& closeButton() noexcept
    {
        return closeBtn_;
    }
    [[nodiscard]] IconButton* copyButton() noexcept
    {
        return kind_ == Kind::Details ? &copyBtn_ : nullptr;
    }
    [[nodiscard]] IconButton* doneButton() noexcept
    {
        return kind_ == Kind::Details ? &doneBtn_ : nullptr;
    }
    [[nodiscard]] juce::Viewport& viewport() noexcept
    {
        return viewport_;
    }
    [[nodiscard]] int contentHeight() const noexcept
    {
        return contentH_;
    }
    [[nodiscard]] const std::string& title() const noexcept
    {
        return title_;
    }

    std::function<void()> onClose;                      ///< «✕», «Cerrar» o Escape (el panel ya se ocultó)
    std::function<void()> onCopy;                       ///< «Copiar» (sólo detalles)
    std::function<void(const std::string&)> onAction;   ///< `key` de la fila cuyo botón de acción se tocó
    std::function<void(const std::string&)> onCloseRow; ///< `key` de la fila cuyo «✕» se tocó

    bool hitTest(int x, int y) override;
    void mouseDown(const juce::MouseEvent&) override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    class Content;
    struct RowLayout
    {
        juce::Rectangle<int> box, label, text, action, close; ///< en coordenadas del contenido
        juce::Rectangle<int> icon;                            ///< WS-258 (D2): ⊗ del fallo vigente; vacío = sin icono
        std::vector<std::string> lines;
    };
    void rebuild();
    void layoutAll();
    int layoutRows(int width, std::vector<RowLayout>& out) const;
    void paintContent(juce::Graphics&);
    void closePanel();

    bool open_ = false;
    Kind kind_ = Kind::List;
    std::string title_;
    std::vector<NoticePanelRow> rows_;
    std::vector<RowLayout> layouts_;
    std::unique_ptr<Content> content_;
    juce::Viewport viewport_;
    IconButton closeBtn_, copyBtn_, doneBtn_;
    std::vector<std::unique_ptr<IconButton>> actionBtns_, closeBtns_;
    std::vector<std::unique_ptr<IconButton>>
        retired_; ///< botones de filas ya rehechas: pueden estar ejecutando su clic
    juce::Rectangle<int> card_, header_, footer_, hole_;
    int topInset_ = 0, rightEdge_ = 0;
    bool embedded_ = false;
    std::string emptyText_;
    int contentH_ = 0;
    int labelW_ = 0;
};
} // namespace backlinedsp::ui
