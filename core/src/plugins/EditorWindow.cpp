// Ventana de editor común a los formatos (WS-012, generalizada en WS-014 b): ver EditorWindow.h.

#include "plugins/EditorWindow.h"

#include "platform/MacWindowing.h" // WS-242: fuera de macOS, funciones vacías

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <utility>

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace backlinedsp::plugins_detail
{
namespace
{
using ActionHandler = std::function<void(EditorAction)>;

/// Barra de host: anterior, siguiente, nombre, bypass y cerrar. Los botones sólo emiten EditorAction.
class HostBar final : public juce::Component
{
public:
    HostBar(const juce::String& title, ActionHandler onAction) : handler_(std::move(onAction))
    {
        const auto wire = [this](juce::Button& button, EditorAction action)
        {
            addAndMakeVisible(button);
            button.onClick = [this, action]
            {
                if (handler_)
                    handler_(action);
            };
        };
        wire(previous_, EditorAction::Previous);
        wire(next_, EditorAction::Next);
        wire(bypass_, EditorAction::ToggleBypass);
        wire(close_, EditorAction::Close);
        title_.setText(title, juce::dontSendNotification);
        title_.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(title_);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff202124));
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(4);
        previous_.setBounds(area.removeFromLeft(32));
        area.removeFromLeft(4);
        next_.setBounds(area.removeFromLeft(32));
        close_.setBounds(area.removeFromRight(72));
        area.removeFromRight(4);
        bypass_.setBounds(area.removeFromRight(72));
        title_.setBounds(area.reduced(8, 0));
    }

private:
    ActionHandler handler_;
    juce::TextButton previous_{"<"};
    juce::TextButton next_{">"};
    juce::TextButton bypass_{"Bypass"};
    juce::TextButton close_{"Cerrar"};
    juce::Label title_;
};

/// WS-115: Viewport que avisa cuando cambia lo visible (desplazamiento o tamaño) para recalcular el recorte nativo.
class ClipViewport final : public juce::Viewport
{
public:
    std::function<void()> onVisibleAreaChanged;

    void visibleAreaChanged(const juce::Rectangle<int>&) override
    {
        if (onVisibleAreaChanged)
            onVisibleAreaChanged();
    }
};

/// Contenido de la ventana: barra arriba y el cuerpo del formato debajo, dentro de un Viewport (WS-115). Sin límite
/// la ventana sigue el tamaño del cuerpo, como antes; con límite (setFitLimit) y un cuerpo que no cabe, el Viewport
/// toma el tamaño del límite y muestra barras finas (rueda, arrastre táctil): el editor queda recortado. Sin barra
/// (WS-086 b, ventana sin marco) el contenido es sólo el cuerpo.
class EditorContent final : public juce::Component, private juce::ComponentListener
{
public:
    EditorContent(std::unique_ptr<EditorBody> body, const juce::String& title, ActionHandler onAction, bool withBar)
        : bar_(title, std::move(onAction)), body_(std::move(body)), barHeight_(withBar ? kEditorHostBarHeight : 0)
    {
        if (withBar)
            addAndMakeVisible(bar_);
        viewport_.setScrollBarThickness(kEditorScrollBarThickness);
        viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover); // arrastre táctil
        viewport_.setViewedComponent(body_.get(), false);
        viewport_.onVisibleAreaChanged = [this] { updateNativeClip(); };
        addAndMakeVisible(viewport_);
        body_->addComponentListener(this);
        fitToBody();
    }

    /// Alto de la barra de host (0 sin barra). @thread main
    int barHeight() const noexcept
    {
        return barHeight_;
    }

    ~EditorContent() override
    {
        body_->removeComponentListener(this);
        viewport_.setViewedComponent(nullptr, false);
        body_.reset(); // el editor del plugin (y su vista nativa) se destruye aquí, con la ventana aún viva
    }

    EditorBody& body() noexcept
    {
        return *body_;
    }

    /// WS-115: el cuerpo no cabe en el límite y se ve recortado. @thread main
    bool clipped() const noexcept
    {
        return clipped_;
    }

    /// WS-115: tamaño máximo del editor bajo la barra; nullopt = la ventana sigue al editor sin recortar.
    /// @thread main
    void setFitLimit(std::optional<juce::Point<int>> limit)
    {
        limit_ = limit;
        fitToBody();
    }

    /// WS-115: lo llama el contenido cuando el recorte aparece o desaparece sin que cambie el tamaño de la ventana.
    std::function<void()> onClipChanged;

    void resized() override
    {
        if (barHeight_ > 0)
            bar_.setBounds(0, 0, getWidth(), barHeight_);
        viewport_.setBounds(0, barHeight_, getWidth(), std::max(0, getHeight() - barHeight_));
        updateNativeClip();
    }

    /// WS-115: la vista nativa del plugin es una ventana hija que el Viewport de JUCE no recorta (taparía la barra de
    /// host y las de desplazamiento): con el editor recortado, cada ventana hija recibe una región con sólo su parte
    /// visible; sin recorte se quita. También tras mostrar la ventana (VST3 incrusta su vista al mostrarse).
    /// @thread main
    void updateNativeClip()
    {
#if JUCE_WINDOWS
        if (!clipped_ && !nativeClipApplied_)
            return;
        auto* peer = getPeer();
        if (peer == nullptr)
            return;
        auto* top = static_cast<HWND>(peer->getNativeHandle());
        if (top == nullptr)
            return;
        const auto area = peer->getAreaCoveredBy(viewport_);
        const juce::Rectangle<int> logical(area.getX(), area.getY(), viewport_.getMaximumVisibleWidth(),
                                           viewport_.getMaximumVisibleHeight());
        const auto visible = (logical.toDouble() * peer->getPlatformScaleFactor()).toNearestInt();
        const RECT visibleRect{visible.getX(), visible.getY(), visible.getRight(), visible.getBottom()};
        for (HWND child = GetWindow(top, GW_CHILD); child != nullptr; child = GetWindow(child, GW_HWNDNEXT))
        {
            if (!clipped_)
            {
                SetWindowRgn(child, nullptr, TRUE);
                continue;
            }
            RECT rect{};
            GetWindowRect(child, &rect);
            MapWindowPoints(HWND_DESKTOP, top, reinterpret_cast<POINT*>(&rect), 2);
            RECT inside{};
            if (IntersectRect(&inside, &rect, &visibleRect) != 0)
                OffsetRect(&inside, -rect.left, -rect.top);
            else
                inside = RECT{0, 0, 0, 0};
            SetWindowRgn(child, CreateRectRgn(inside.left, inside.top, inside.right, inside.bottom), TRUE);
        }
        nativeClipApplied_ = clipped_;
        // Lo que la vista nativa deja al descubierto (barras de desplazamiento, barra de host) se pintó con la vista
        // encima: se repinta (al recolocar una ventana visible hace falta además recomponerla, ver arrange()).
        repaint();
#endif
    }

private:
    void componentMovedOrResized(juce::Component& component, bool, bool wasResized) override
    {
        if (&component == body_.get() && wasResized)
            fitToBody();
    }

    void fitToBody()
    {
        const int bodyWidth = body_->getWidth();
        const int bodyHeight = body_->getHeight();
        int viewWidth = bodyWidth;
        int viewHeight = bodyHeight;
        bool clipped = false;
        if (limit_)
        {
            // Una barra de desplazamiento quita sitio al otro eje.
            const int bar = viewport_.getScrollBarThickness();
            bool horizontal = bodyWidth > limit_->x;
            bool vertical = bodyHeight > limit_->y;
            horizontal = bodyWidth > limit_->x - (vertical ? bar : 0);
            vertical = bodyHeight > limit_->y - (horizontal ? bar : 0);
            if (horizontal || vertical)
            {
                clipped = true;
                viewWidth = std::min(limit_->x, bodyWidth + (vertical ? bar : 0));
                viewHeight = std::min(limit_->y, bodyHeight + (horizontal ? bar : 0));
            }
        }
        const bool changed = clipped != clipped_;
        clipped_ = clipped;
        // La anchura mínima es para los botones de la barra: sin barra manda el editor.
        const int minWidth = barHeight_ > 0 ? kEditorMinWindowWidth : 1;
        setSize(std::max(viewWidth, minWidth), viewHeight + barHeight_);
        updateNativeClip();
        if (changed && onClipChanged)
            onClipChanged();
    }

    HostBar bar_;
    ClipViewport viewport_;
    std::unique_ptr<EditorBody> body_;
    int barHeight_ = kEditorHostBarHeight;
    std::optional<juce::Point<int>> limit_; ///< WS-115: x = ancho, y = alto máximos del editor
    bool clipped_ = false;
    bool nativeClipApplied_ = false;
};

/// Ventana de nivel superior del motor (ADR-0003 §a). Se construye fuera del escritorio y se configura antes de
/// añadirla: con la ventana ya en el escritorio, setUsingNativeTitleBar() y setResizable() la recrean con
/// TopLevelWindow::recreateDesktopWindow(), que llama a toFront(true) (BringWindowToTop) y la activa aunque esté oculta
/// (medido en WS-012 CA3). createWindowedEditorSurface() la añade con addToDesktop() cuando ya tiene contenido.
/// WS-086 (b): con EditorFrame::None la ventana no tiene barra nativa, ni barra de título propia de JUCE (alto 0), ni
/// botones, ni la sombra falsa de JUCE (DropShadower, que serían otras ventanas) y su borde es 0; también se decide
/// aquí, antes de addToDesktop(), por el mismo motivo.
class EditorWindow final : public juce::DocumentWindow
{
public:
    EditorWindow(const juce::String& title, EditorFrame frame, std::function<void()> onCloseButton,
                 std::function<void()> onChanged, std::function<void()> onResized)
        : DocumentWindow(title, juce::Colours::darkgrey,
                         frame == EditorFrame::None ? 0 : DocumentWindow::closeButton | DocumentWindow::minimiseButton,
                         false),
          frameless_(frame == EditorFrame::None), onCloseButton_(std::move(onCloseButton)),
          onChanged_(std::move(onChanged)), onResized_(std::move(onResized))
    {
        if (frameless_)
        {
            setUsingNativeTitleBar(false);
            setTitleBarHeight(0);
            setDropShadowEnabled(false);
            // WS-115: DocumentWindow impone 128 x 128 como mínimo; sin marco la ventana es sólo el editor y nunca debe
            // pasar de los bounds del hueco, aunque sean menores.
            setResizeLimits(1, 1, 32768, 32768);
        }
        else
            setUsingNativeTitleBar(true);
        setResizable(false, false);
    }

    juce::BorderSize<int> getBorderThickness() const override
    {
        return frameless_ ? juce::BorderSize<int>{} : DocumentWindow::getBorderThickness();
    }

    juce::BorderSize<int> getContentComponentBorder() const override
    {
        return frameless_ ? juce::BorderSize<int>{} : DocumentWindow::getContentComponentBorder();
    }

    void closeButtonPressed() override
    {
        if (onCloseButton_)
            onCloseButton_();
    }

    void moved() override
    {
        DocumentWindow::moved();
        if (onChanged_)
            onChanged_();
    }

    void resized() override
    {
        DocumentWindow::resized();
        if (onResized_) // WS-115: antes de publicar, para que se publique ya recolocada
            onResized_();
        if (onChanged_)
            onChanged_();
    }

    void visibilityChanged() override
    {
        // TopLevelWindow::visibilityChanged() llama a toFront(true) (BringWindowToTop). Sin petición de foco no se
        // llama: la ventana se muestra con SW_SHOWNA, sin activarse ni robar el primer plano a otra aplicación.
        if (activateOnShow)
            DocumentWindow::visibilityChanged();
    }

    bool activateOnShow = false;

private:
    bool frameless_ = false;
    std::function<void()> onCloseButton_;
    std::function<void()> onChanged_;
    std::function<void()> onResized_; ///< WS-115
};

class WindowedEditorSurface final : public EditorSurface, private juce::Timer
{
public:
    WindowedEditorSurface(std::unique_ptr<EditorBody> body, const EditorSurfaceOptions& options,
                          EditorSurfaceClient& client)
        : client_(client), body_(body.get()), frame_(options.frame), scaleAllowed_(options.contentScale)
    {
        const auto title = juce::String::fromUTF8(options.title.c_str());
        body_->onRequest = [this](EditorSurfaceRequest request) { client_.onSurfaceRequest(request); };
        window_ = std::make_unique<EditorWindow>(
            title, frame_, [this] { client_.onSurfaceAction(EditorAction::Close); },
            [this]
            {
                if (window_ != nullptr && !destroying_)
                    client_.onSurfaceChanged();
            },
            [this]
            {
                if (window_ != nullptr && !destroying_)
                    keepInsideArea();
            });
        content_ = new EditorContent(
            std::move(body), title, [this](EditorAction action) { client_.onSurfaceAction(action); },
            frame_ == EditorFrame::Native);
        content_->onClipChanged = [this]
        {
            if (!clipChanging_ && window_ != nullptr && !destroying_)
                client_.onSurfaceChanged(); // recorte nuevo con la ventana del mismo tamaño
        };
        window_->setContentOwned(content_, true);
        window_->setTopLeftPosition(options.x, options.y);
        window_->addToDesktop(); // oculta; sin recreaciones posteriores (ver EditorWindow)
        // WS-123: el dueño, con la ventana ya creada (el HWND nace en addToDesktop) y aún oculta: antes de incrustar
        // la vista del plugin y de mostrarla. No recrea la ventana (no es como setUsingNativeTitleBar, WS-012).
        if (options.ownerWindow != 0)
            setOwnerWindow(options.ownerWindow);
#if JUCE_MAC
        // WS-242: el editor incrustado (sin marco) sigue a la app a su Space (pantalla completa) al mostrarse.
        if (frame_ == EditorFrame::None)
            macwin::prepareDockedEditorWindow(window_->getWindowHandle());
#endif
    }

    ~WindowedEditorSurface() override
    {
        stopTimer(); // WS-126: la vigilancia del ajuste
        destroying_ = true;
        body_->onRequest = nullptr;
        // La ventana borra su contenido y éste el cuerpo, que destruye el editor del plugin con la ventana aún viva.
        window_.reset();
    }

    WindowedEditorSurface(const WindowedEditorSurface&) = delete;
    WindowedEditorSurface& operator=(const WindowedEditorSurface&) = delete;

    bool attach(std::string& error)
    {
        return body_->attach(*window_, error);
    }

    void* nativeWindowHandle() const override
    {
        return window_->getWindowHandle();
    }

    void* pluginParentHandle() const override
    {
        return body_->pluginParentHandle();
    }

    void setTopLeftPosition(int x, int y) override
    {
        window_->setTopLeftPosition(x, y);
    }

    void setVisible(bool visible, bool activate) override
    {
        if (visible)
        {
            window_->activateOnShow = activate;
            window_->setVisible(true);
            // WS-123: la activación es sólo de este show. Con dueño, el SO oculta y vuelve a mostrar la ventana al
            // minimizar y restaurar la dueña (WM_SHOWWINDOW, SW_PARENTOPENING): JUCE la vuelve a hacer visible y,
            // con activateOnShow aún a true, la traería al frente (toFront(true)) robando la activación a la app.
            window_->activateOnShow = false;
            body_->shown();
            applyPendingScale(); // WS-115: la escala de contenido, ya con la vista del plugin incrustada
            // WS-115: VST3 incrusta su vista al mostrarse; el recorte nativo se aplica ahora y otra vez en el siguiente
            // mensaje (la vista puede llegar a su sitio después).
            content_->updateNativeClip();
            juce::MessageManager::callAsync(
                [safe = juce::Component::SafePointer<EditorContent>(content_)]
                {
                    if (auto* content = safe.getComponent())
                        content->updateNativeClip();
                });
            watchFit(); // WS-126: el plugin puede cambiar de tamaño después de mostrarse
        }
        else
        {
            stopTimer();
            body_->hiding();
            window_->setVisible(false);
        }
    }

    bool applyFocus(bool bringToFront) override
    {
#if JUCE_WINDOWS
        auto* hwnd = static_cast<HWND>(window_->getWindowHandle());
        if (hwnd == nullptr)
            return false;
        if (bringToFront)
        {
            // SPIKE-ipc: sólo funciona con AllowSetForegroundWindow(pid del motor) en la UI + SetForegroundWindow aquí.
            if (IsIconic(hwnd) != 0)
                ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        }
        return GetForegroundWindow() == hwnd;
#else
        if (bringToFront)
            window_->toFront(true); // macOS: activación entre procesos pendiente (SPIKE-ipc, WS-032)
        return window_->isActiveWindow();
#endif
    }

    EditorPlacement placement() const override
    {
        EditorPlacement placement;
        placement.x = window_->getX();
        placement.y = window_->getY();
        placement.width = window_->getWidth();
        placement.height = window_->getHeight();
        placement.fullscreen = false;
        placement.scale = body_->contentScale(); // WS-115
        placement.clipped = content_->clipped();
        placement.fitBy = fitBy();
        placement.owner = ownerWindow(); // WS-123: lo que dice el SO
                                         // WS-134: el HWND de ahora (cambia si WS-126 recrea la ventana)
#if JUCE_MAC
        placement.window = macwin::windowNumberForView(window_->getWindowHandle()); // WS-242: el número, no el NSView*
#else
        placement.window = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(window_->getWindowHandle()));
#endif
        return placement;
    }

    std::uint64_t ownerWindow() const override
    {
#if JUCE_WINDOWS
        auto* hwnd = static_cast<HWND>(window_->getWindowHandle());
        if (hwnd == nullptr)
            return 0;
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(GetWindow(hwnd, GW_OWNER)));
#else
        return 0;
#endif
    }

    bool setOwnerWindow(std::uint64_t owner) override
    {
#if JUCE_WINDOWS
        auto* hwnd = static_cast<HWND>(window_->getWindowHandle());
        auto* wanted = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(owner));
        // Con la ventana visible no se cambia de dueño (ADR-0009, enmienda WS-123): se cierra y se vuelve a abrir.
        if (hwnd == nullptr || owner == 0 || IsWindowVisible(hwnd) != 0 || IsWindow(wanted) == 0)
            return false;
        wanted = GetAncestor(wanted, GA_ROOT); // una hija no puede ser dueña: su ventana de nivel superior
        if (wanted == nullptr || wanted == hwnd || GetAncestor(wanted, GA_ROOTOWNER) == hwnd)
            return false; // nunca un ciclo de dueños
        // GWLP_HWNDPARENT sobre una ventana de nivel superior cambia su dueño (no su padre) y no la recrea. Si la
        // dueña es de otro proceso, el SO une las colas de entrada de los dos hilos (riesgo medido en WS-123).
        SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(wanted));
        // JUCE crea la ventana con WS_EX_APPWINDOW (windowAppearsOnTaskbar), que la sacaría en Alt+Tab y en la barra
        // de tareas aun teniendo dueño: fuera. Oculta, no hace falta SWP_FRAMECHANGED (el shell lo lee al mostrarla).
        const auto exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_APPWINDOW) != 0)
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle & ~static_cast<LONG_PTR>(WS_EX_APPWINDOW));
        // Con dueño se minimiza con la dueña: sin botón de minimizar propio (la flotante, sin botón en la barra de
        // tareas, quedaría como un rótulo suelto en una esquina del escritorio).
        const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if ((style & WS_MINIMIZEBOX) != 0)
            SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_MINIMIZEBOX));
        return GetWindow(hwnd, GW_OWNER) == wanted;
#else
        (void)owner;
        return false;
#endif
    }

    EditorResizeResult resizeContent(int width, int height) override
    {
        return body_->resizeContent(width, height);
    }

    EditorFrameInsets frameInsets() const override
    {
        EditorFrameInsets insets;
        if (const auto* peer = window_->getPeer())
        {
            const auto frame = peer->getFrameSize();
            insets.left = frame.getLeft();
            insets.top = frame.getTop();
            insets.right = frame.getRight();
            insets.bottom = frame.getBottom();
        }
        return insets;
    }

    EditorPlacement arrange(int x, int y, int width, int height, const EditorFitOptions& fit) override
    {
        const int bar = content_->barHeight();
        const bool sized = width > 0 && height > bar;
        const bool wasClipped = content_->clipped();
        const juce::Point<int> sizeBefore(window_->getWidth(), window_->getHeight());
        clipChanging_ = true;
        // Con ajuste automático el límite nuevo sustituye al anterior al final (fitInto): sin pasar por una ventana a
        // tamaño natural, que con la vista nativa recortada deja píxeles viejos.
        if (!(sized && fit.mode == EditorFit::Auto))
            content_->setFitLimit(std::nullopt);
        resized_ = false;
        pendingFit_.reset();
        scaleRejected_ = false;
        if (sized && fit.mode == EditorFit::Auto)
        {
            fitInto(width, height - bar, fit.maxScale);
        }
        else
        {
            // WS-063 tal cual: un editor redimensionable se adapta al área (la barra de host se queda con su altura);
            // el cuerpo corrige lo que el plugin no admita y la ventana sigue su tamaño (EditorContent::fitToBody).
            // Sin ajuste el editor vuelve a su escala natural.
            if (body_->contentScale() != 1.0)
                body_->setContentScale(1.0);
            if (sized && body_->info().resizable)
                resized_ = body_->resizeContent(width, height - bar).ok;
        }
        clipChanging_ = false;
        area_ = sized ? std::optional<juce::Rectangle<int>>(juce::Rectangle<int>(x, y, width, height)) : std::nullopt;
        fitMode_ = fit.mode; // WS-126
        placeInArea(x, y, width, height);
        // Recolocada ya visible, con otro tamaño, con la vista nativa recortada (o que lo estuvo): lo que la vista deja
        // al descubierto no llega a la composición de la ventana aunque JUCE lo pinte (barras y botones sin pintar con
        // Direct2D, medido con UA en WS-115). Ocultarla y volver a mostrarla, sin activarla, la recompone entera. Mover
        // la ventana sin cambiar su tamaño no lo necesita (el editor en el hueco sigue a la app sin parpadeo).
        if (window_->isVisible() && juce::Point<int>(window_->getWidth(), window_->getHeight()) != sizeBefore &&
            (content_->clipped() || wasClipped) && hasNativeChild())
        {
            setVisible(false, false);
            setVisible(true, false);
        }
        watchFit(); // WS-126
#if JUCE_MAC
        // WS-242: la app recoloca el editor incrustado tras entrar o salir de pantalla completa o cambiar de Space: si
        // la ventana quedó en otro Space, pasa al activo (sin activarse).
        if (frame_ == EditorFrame::None && window_->isVisible())
            macwin::bringToActiveSpace(window_->getWindowHandle());
#endif
        return placement();
    }

    bool hasNativeChild() const
    {
#if JUCE_WINDOWS
        auto* hwnd = static_cast<HWND>(window_->getWindowHandle());
        return hwnd != nullptr && GetWindow(hwnd, GW_CHILD) != nullptr;
#else
        return false;
#endif
    }

    EditorSizeReport editorSize() const override
    {
        auto report = body_->editorSize();
        if (!scaleAllowed_) // recreada sin escala porque el plugin la rechazó
        {
            report.size.scalable = false;
            report.scalableKnown = true;
        }
        return report;
    }

    bool contentScaleRejected() const override
    {
        return scaleAllowed_ && (scaleRejected_ || body_->scaleReverted());
    }

    EditorSurfaceInfo info() const override
    {
        auto info = body_->info();
        info.contentScale = body_->contentScale(); // WS-115
        info.clipped = content_->clipped();
        info.fitBy = fitBy();
        info.lateFitCorrections = lateCorrections_; // WS-126
        info.fitChecks = fitChecks_;
        info.fitCheckMaxMs = fitCheckMaxMs_;
        info.fitCheckTotalMs = fitCheckTotalMs_;
        return info;
    }

    EditorFrame frame() const override
    {
        return frame_;
    }

    int hostBarHeight() const override
    {
        return content_->barHeight();
    }

private:
    // --- WS-126: el editor nunca se sale del área aunque el plugin cambie de tamaño después del ajuste ---------------

    /// Tras cada ajuste y cada vez que se muestra, durante kEditorFitWatchMs: algunos plugins aceptan la escala de
    /// contenido y después la deshacen de forma asíncrona (TDR Nova, UA), a veces sólo en su ventana nativa, sin
    /// avisar al host. Sólo con ajuste automático y un área (el hueco); fit "none" es lo de WS-063.
    void watchFit()
    {
        if (destroying_ || !area_ || fitMode_ != EditorFit::Auto || !window_->isVisible() || !editorFitWatchEnabled())
        {
            stopTimer();
            return;
        }
        watchStart_ = juce::Time::getMillisecondCounter();
        watchUntil_ = watchStart_ + static_cast<juce::uint32>(kEditorFitWatchMs);
        watchCorrections_ = 0;
        pendingViolations_ = 0;
        startTimer(kEditorFitWatchPollMs);
    }

    void timerCallback() override
    {
        if (destroying_ || !area_ || fitMode_ != EditorFit::Auto || !window_->isVisible() ||
            juce::Time::getMillisecondCounter() > watchUntil_)
        {
            stopTimer();
            return;
        }
        const double start = juce::Time::getMillisecondCounterHiRes();
        const bool violated = fitViolated();
        const double checkMs = juce::Time::getMillisecondCounterHiRes() - start;
        fitCheckMaxMs_ = std::max(fitCheckMaxMs_, checkMs);
        fitCheckTotalMs_ += checkMs;
        ++fitChecks_;
        if (!violated)
        {
            pendingViolations_ = 0;
            // Pasada la ventana en la que los plugins suelen deshacer el ajuste (100-300 ms), se mira menos a menudo.
            if (getTimerInterval() != kEditorFitWatchSlowPollMs &&
                juce::Time::getMillisecondCounter() - watchStart_ > static_cast<juce::uint32>(kEditorFitWatchFastMs))
                startTimer(kEditorFitWatchSlowPollMs);
            return;
        }
        // Antirrebote: dos lecturas seguidas (2 x kEditorFitWatchPollMs como mucho), para no reaccionar a un plugin
        // que pasa por tamaños intermedios al redimensionarse.
        if (++pendingViolations_ < 2)
            return;
        pendingViolations_ = 0;
        correctLateFit();
    }

    /// ¿Se sale el editor del área? (1) La ventana según el SO, no según JUCE: dentro del área (1 px de margen por
    /// redondeo). (2) Con escala de contenido aplicada: ninguna ventana nativa visible del plugin mayor que el cuerpo
    /// (un plugin que deshace la escala en su vista sin avisar al host la deja cortada a tamaño natural).
    bool fitViolated() const
    {
        const auto area = *area_;
        const auto* peer = window_->getPeer();
        if (peer == nullptr)
            return false;
        if (!area.expanded(1).contains(peer->getBounds()))
            return true;
#if JUCE_WINDOWS
        if (body_->contentScale() != 1.0)
        {
            auto* top = static_cast<HWND>(peer->getNativeHandle());
            const double factor = peer->getPlatformScaleFactor();
            struct Limit
            {
                double width;
                double height;
                bool exceeded;
            } limit{(body_->getWidth() * 1.02 + 2.0) * factor, (body_->getHeight() * 1.02 + 2.0) * factor, false};
            EnumChildWindows(
                top,
                [](HWND child, LPARAM data) -> BOOL
                {
                    auto* l = reinterpret_cast<Limit*>(data);
                    RECT rect{};
                    if (IsWindowVisible(child) != 0 && GetWindowRect(child, &rect) != 0 &&
                        (rect.right - rect.left > l->width || rect.bottom - rect.top > l->height))
                    {
                        l->exceeded = true;
                        return FALSE;
                    }
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&limit));
            if (limit.exceeded)
                return true;
        }
#endif
        return false;
    }

    /// Corrige un ajuste que el plugin deshizo después. Con escala aplicada: se da por rechazada (el host recrea la
    /// ventana sin escala, una vez por instancia, y queda recortada con barras: camino de WS-115). Sin escala: se
    /// vuelve a acotar al área (recorte) y a colocar dentro de ella. Como mucho kEditorFitWatchMaxCorrections por
    /// ajuste.
    void correctLateFit()
    {
        if (++watchCorrections_ > kEditorFitWatchMaxCorrections)
        {
            stopTimer();
            return;
        }
        ++lateCorrections_;
        if (scaleAllowed_ && body_->contentScale() != 1.0)
        {
            scaleRejected_ = true; // contentScaleRejected(): el host recrea la ventana sin escala
            stopTimer();
            client_.onSurfaceChanged();
            return;
        }
        const auto area = *area_;
        clipChanging_ = true;
        content_->setFitLimit(juce::Point<int>{area.getWidth(), std::max(1, area.getHeight() - content_->barHeight())});
        clipChanging_ = false;
        placeInArea(area.getX(), area.getY(), area.getWidth(), area.getHeight());
        content_->updateNativeClip();
        client_.onSurfaceChanged(); // publica lo aplicado (recorte)
    }

    /// Centra la ventana en el área si es menor; si no, la ancla a su esquina. Recuerda dónde la dejó.
    void placeInArea(int x, int y, int width, int height)
    {
        const int windowWidth = window_->getWidth();
        const int windowHeight = window_->getHeight();
        const int left = windowWidth < width ? x + (width - windowWidth) / 2 : x;
        const int top = windowHeight < height ? y + (height - windowHeight) / 2 : y;
        window_->setTopLeftPosition(left, top);
        placedAt_ = window_->getPosition();
    }

    /// WS-115: el plugin cambió de tamaño después del ajuste (opción de tamaño propia, o deshace la escala al
    /// incrustarse): la ventana, que el límite del contenido ya acota al área, se vuelve a centrar en ella para no
    /// salir de los bounds. Si el usuario la movió (ventana con marco), se respeta dónde la dejó.
    void keepInsideArea()
    {
        if (!area_ || clipChanging_)
            return;
        if (window_->getPosition() != placedAt_)
        {
            area_.reset(); // la movió el usuario
            return;
        }
        placeInArea(area_->getX(), area_->getY(), area_->getWidth(), area_->getHeight());
    }

    /// WS-115: mecanismo aplicado, según el estado actual (el plugin puede cambiar su tamaño después).
    EditorFitBy fitBy() const
    {
        if (content_->clipped())
            return EditorFitBy::Clip;
        if (body_->contentScale() != 1.0)
            return EditorFitBy::Scale;
        return resized_ ? EditorFitBy::Resize : EditorFitBy::None;
    }

    /// WS-115: escala de contenido en pasos de kEditorContentScaleStep que hace caber `width` x `height` en el área,
    /// acotada a [kEditorMinContentScale, maxScale].
    static double fittingScale(int areaWidth, int areaHeight, int width, int height, double maxScale)
    {
        // En pasos enteros (1 / kEditorContentScaleStep): 600 / 1000 da 0,6 exacto, sin redondeos de coma flotante.
        constexpr int stepsPerUnit = 20;
        if (width <= 0 || height <= 0)
            return 1.0;
        const int fits = std::min(areaWidth * stepsPerUnit / width, areaHeight * stepsPerUnit / height);
        const int minSteps = static_cast<int>(kEditorMinContentScale * stepsPerUnit);
        const int maxSteps = std::max(minSteps, static_cast<int>(std::floor(maxScale * stepsPerUnit + 1e-6)));
        return std::clamp(std::min(fits, maxSteps), minSteps, maxSteps) / static_cast<double>(stepsPerUnit);
    }

    /// WS-115: con la ventana oculta la vista del plugin aún no está incrustada (VST3 attached, CLAP show) y algunos
    /// plugins aplican la escala a su vista interna antes de incrustarse y luego vuelven a la de la pantalla dejando
    /// la vista a medias (UA): la escala se aplica al mostrarse. Hasta entonces el ajuste queda en recorte.
    void applyPendingScale()
    {
        if (!pendingFit_)
            return;
        const auto pending = *pendingFit_;
        pendingFit_.reset();
        clipChanging_ = true;
        content_->setFitLimit(std::nullopt);
        fitInto(pending.width, pending.height, pending.maxScale);
        clipChanging_ = false;
        if (area_)
            placeInArea(area_->getX(), area_->getY(), area_->getWidth(), area_->getHeight());
        client_.onSurfaceChanged(); // publica lo aplicado
    }

    /// WS-115: ajuste automático del editor (sin la barra) al área: redimensión, escala, recorte.
    void fitInto(int areaWidth, int areaHeight, double maxScale)
    {
        const auto info = body_->info();
        double target = 1.0;
        if (info.resizable)
        {
            if (body_->contentScale() != 1.0)
                body_->setContentScale(1.0);
            auto result = body_->resizeContent(areaWidth, areaHeight);
            if (result.ok && (result.width > areaWidth || result.height > areaHeight) && result.width > 0 &&
                result.height > 0)
            {
                // El plugin corrigió el tamaño (proporción fija, pasos): otra vez dentro del área con su proporción.
                const double k = std::min(static_cast<double>(areaWidth) / result.width,
                                          static_cast<double>(areaHeight) / result.height);
                result = body_->resizeContent(static_cast<int>(result.width * k), static_cast<int>(result.height * k));
            }
            resized_ = result.ok;
            // Un redimensionable sólo se escala si ni su tamaño mínimo cabe, y nunca se amplía.
            if (body_->getWidth() > areaWidth || body_->getHeight() > areaHeight)
                target =
                    fittingScale(areaWidth, areaHeight, body_->getWidth(), body_->getHeight(), std::min(maxScale, 1.0));
        }
        else
        {
            const auto natural = body_->editorSize().size; // a escala 1: no hace falta deshacer la escala actual
            target = fittingScale(areaWidth, areaHeight, natural.width, natural.height, maxScale);
        }
        // Un editor que ya demostró ignorar la escala (o deshacerla al incrustarse) no se vuelve a probar: recorte.
        const auto report = body_->editorSize();
        if (!scaleAllowed_ || (report.scalableKnown && !report.size.scalable))
            target = 1.0;
        pendingFit_.reset();
        if (target != body_->contentScale() && !window_->isVisible())
            pendingFit_ = PendingFit{areaWidth, areaHeight, maxScale}; // al mostrarse (applyPendingScale)
        else if (target != body_->contentScale() && !body_->setContentScale(target))
        {
            scaleRejected_ = target != 1.0; // el host recrea la ventana sin escala (contentScaleRejected)
            if (body_->contentScale() != 1.0)
                body_->setContentScale(1.0); // la ignora: a su tamaño natural y, si no cabe, recorte
        }
        content_->setFitLimit(juce::Point<int>{areaWidth, areaHeight});
    }

    EditorSurfaceClient& client_;
    EditorBody* body_ = nullptr; ///< propiedad de content_
    EditorFrame frame_ = EditorFrame::Native;
    EditorContent* content_ = nullptr; ///< propiedad de window_
    std::unique_ptr<EditorWindow> window_;
    bool destroying_ = false;
    bool resized_ = false;                     ///< WS-115: el último arrange() redimensionó el editor
    bool clipChanging_ = false;                ///< WS-115: dentro de arrange() (lo aplicado se publica al terminar)
    std::optional<juce::Rectangle<int>> area_; ///< WS-115: área del último arrange() con tamaño
    juce::Point<int> placedAt_;                ///< WS-115: dónde dejó la ventana placeInArea()
    struct PendingFit
    {
        int width = 0;
        int height = 0;
        double maxScale = 1.0;
    };
    std::optional<PendingFit> pendingFit_; ///< WS-115: escala por aplicar al mostrarse
    bool scaleAllowed_ = true;             ///< WS-115: EditorSurfaceOptions::contentScale
    bool scaleRejected_ = false;           ///< WS-115: contentScaleRejected()
    // --- WS-126 ---
    EditorFit fitMode_ = EditorFit::Auto; ///< el `fit` del último arrange()
    juce::uint32 watchStart_ = 0;         ///< inicio de la vigilancia (juce::Time::getMillisecondCounter)
    juce::uint32 watchUntil_ = 0;         ///< fin de la vigilancia
    int watchCorrections_ = 0;            ///< correcciones en la vigilancia actual
    int pendingViolations_ = 0;           ///< lecturas seguidas fuera del área (antirrebote)
    std::uint32_t lateCorrections_ = 0;   ///< diagnóstico: correcciones tardías en total
    std::uint32_t fitChecks_ = 0;         ///< diagnóstico: comprobaciones hechas
    double fitCheckMaxMs_ = 0.0;          ///< diagnóstico: la comprobación más larga
    double fitCheckTotalMs_ = 0.0;        ///< diagnóstico: suma de las comprobaciones
};
} // namespace

namespace
{
std::atomic<bool>& fitWatchFlag() noexcept
{
    static std::atomic<bool> enabled{true};
    return enabled;
}
} // namespace

void setEditorFitWatchEnabled(bool enabled) noexcept
{
    fitWatchFlag() = enabled;
}

bool editorFitWatchEnabled() noexcept
{
    return fitWatchFlag().load();
}

std::unique_ptr<EditorSurface> createWindowedEditorSurface(std::unique_ptr<EditorBody> body,
                                                           const EditorSurfaceOptions& options,
                                                           EditorSurfaceClient& client, std::string& error)
{
    if (body == nullptr)
    {
        error = "sin editor";
        return nullptr;
    }
    auto surface = std::make_unique<WindowedEditorSurface>(std::move(body), options, client);
    if (!surface->attach(error))
        return nullptr; // destruye el cuerpo (y lo que el plugin hubiera creado) y la ventana
    return surface;
}
} // namespace backlinedsp::plugins_detail
