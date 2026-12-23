// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (C) 2024 Igalia S.L.
 * Copyright (C) 2026 armbrowser contributors
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "ArmViewQt.h"

#include "GRef.h"

#include <epoxy/egl.h>
#include <epoxy/gl.h>

#include <QCursor>
#include <QHash>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <QSGTexture>
#include <QTouchEvent>
#include <QWheelEvent>

#include <optional>

struct ArmViewQtPrivate {
    GRef<WPEBuffer> pendingBuffer;
    GRef<WPEBuffer> committedBuffer;
    bool bufferUpdateRequested = false;
    GLuint textureId = 0;
    QOpenGLContext* context = nullptr;
    ArmViewHost* host = nullptr;

    bool isHovering = false;
    std::optional<QPointF> lastMousePosition;
    // Масштаб страницы (см. ArmWebView::applyZoom): координаты Qt делятся
    // на него, страница работает в своих «увеличенных» CSS-пикселях.
    double inputScale = 1.0;
};

struct _ArmViewQt {
    WPEView parent;
    ArmViewQtPrivate* priv;
};

static void arm_view_qt_class_setup(ArmViewQtClass*);
ARM_DEFINE_FINAL_TYPE(ArmViewQt, arm_view_qt, WPE_TYPE_VIEW)

static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC s_imageTargetTexture2DOES;

static void armViewQtDispose(GObject* object)
{
    arm_view_qt_invalidate_rendering(ARM_VIEW_QT(object));
    G_OBJECT_CLASS(arm_view_qt_parent_class)->dispose(object);
}

static gboolean armViewQtRenderBuffer(WPEView* view, WPEBuffer* buffer, const WPERectangle*, guint, GError** error)
{
    auto* priv = ARM_VIEW_QT(view)->priv;
    if (!priv->host) {
        // Вкладка ещё не встроена в сцену (или уже отсоединена): кадр сразу
        // возвращаем движку, чтобы он не ждал отрисовки.
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "View is not attached to a Qt Quick item");
        return FALSE;
    }
    priv->pendingBuffer = buffer;
    priv->bufferUpdateRequested = true;
    priv->host->hostScheduleUpdate();
    return TRUE;
}

static Qt::CursorShape cursorShapeFromName(const char* name)
{
    // https://developer.mozilla.org/docs/Web/CSS/cursor -> Qt::CursorShape.
    static const QHash<QByteArray, Qt::CursorShape> map {
        { "alias", Qt::DragLinkCursor },
        { "col-resize", Qt::SplitHCursor },
        { "copy", Qt::DragCopyCursor },
        { "crosshair", Qt::CrossCursor },
        { "default", Qt::ArrowCursor },
        { "e-resize", Qt::SizeHorCursor },
        { "ew-resize", Qt::SizeHorCursor },
        { "grab", Qt::OpenHandCursor },
        { "grabbing", Qt::ClosedHandCursor },
        { "help", Qt::WhatsThisCursor },
        { "move", Qt::SizeAllCursor },
        { "all-scroll", Qt::SizeAllCursor },
        { "n-resize", Qt::SizeVerCursor },
        { "ne-resize", Qt::SizeBDiagCursor },
        { "nesw-resize", Qt::SizeBDiagCursor },
        { "no-drop", Qt::ForbiddenCursor },
        { "none", Qt::BlankCursor },
        { "not-allowed", Qt::ForbiddenCursor },
        { "ns-resize", Qt::SizeVerCursor },
        { "nw-resize", Qt::SizeFDiagCursor },
        { "nwse-resize", Qt::SizeFDiagCursor },
        { "pointer", Qt::PointingHandCursor },
        { "progress", Qt::BusyCursor },
        { "row-resize", Qt::SplitVCursor },
        { "s-resize", Qt::SizeVerCursor },
        { "se-resize", Qt::SizeFDiagCursor },
        { "sw-resize", Qt::SizeBDiagCursor },
        { "text", Qt::IBeamCursor },
        { "vertical-text", Qt::IBeamCursor },
        { "w-resize", Qt::SizeHorCursor },
        { "wait", Qt::WaitCursor },
    };
    return map.value(QByteArray(name), Qt::ArrowCursor);
}

static void armViewQtSetCursorFromName(WPEView* view, const char* name)
{
    auto* priv = ARM_VIEW_QT(view)->priv;
    if (priv->host)
        priv->host->hostSetCursor(QCursor(cursorShapeFromName(name)));
}

static void arm_view_qt_class_setup(ArmViewQtClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = armViewQtDispose;
    WPEViewClass* viewClass = WPE_VIEW_CLASS(klass);
    viewClass->render_buffer = armViewQtRenderBuffer;
    viewClass->set_cursor_from_name = armViewQtSetCursorFromName;
}

WPEView* arm_view_qt_new(ArmDisplayQt* display)
{
    g_return_val_if_fail(ARM_IS_DISPLAY_QT(display), nullptr);
    return WPE_VIEW(g_object_new(ARM_TYPE_VIEW_QT, "display", display, nullptr));
}

gboolean arm_view_qt_initialize_rendering(ArmViewQt* view, ArmViewHost* host, GError** error)
{
    QQuickWindow* window = host ? host->hostWindow() : nullptr;
    if (!window || !window->rendererInterface()) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Cannot access Qt Quick renderer interface");
        return FALSE;
    }
    auto* context = static_cast<QOpenGLContext*>(window->rendererInterface()->getResource(window, QSGRendererInterface::OpenGLContextResource));
    if (!context) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Qt Quick is not using OpenGL");
        return FALSE;
    }

    auto* priv = view->priv;
    priv->context = context;
    priv->host = host;

    if (!s_imageTargetTexture2DOES)
        s_imageTargetTexture2DOES = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
    return TRUE;
}

void arm_view_qt_invalidate_rendering(ArmViewQt* view)
{
    auto* priv = view->priv;
    if (priv->textureId && priv->context && QOpenGLContext::currentContext() == priv->context)
        priv->context->functions()->glDeleteTextures(1, &priv->textureId);
    priv->textureId = 0;
    priv->context = nullptr;
}

void arm_view_qt_detach_host(ArmViewQt* view)
{
    auto* priv = view->priv;
    priv->host = nullptr;
    // Отдаём движку удерживаемые буферы: в фоне они не нужны, а это
    // видеопамять, которую ядро не может вытеснить.
    if (priv->pendingBuffer) {
        wpe_view_buffer_released(WPE_VIEW(view), priv->pendingBuffer.get());
        priv->pendingBuffer = nullptr;
    }
    priv->bufferUpdateRequested = false;
}

QSGTexture* arm_view_qt_render_buffer_to_texture(ArmViewQt* view, const QSize& size, GError** error)
{
    auto* priv = view->priv;
    if (!priv->host || !priv->context) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Rendering is not initialized");
        return nullptr;
    }

    auto wrapNativeTexture = [&]() -> QSGTexture* {
        auto* texture = QNativeInterface::QSGOpenGLTexture::fromNative(priv->textureId, priv->host->hostWindow(), size, QQuickWindow::TextureHasAlphaChannel);
        if (!texture)
            g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Failed to wrap native OpenGL texture");
        return texture;
    };

    if (!priv->pendingBuffer) {
        if (!priv->committedBuffer || !priv->textureId) {
            g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "No buffer to render yet");
            return nullptr;
        }
        return wrapNativeTexture();
    }

    GErrorPtr bufferError;
    auto eglImage = wpe_buffer_import_to_egl_image(priv->pendingBuffer.get(), bufferError.out());
    if (!eglImage) {
        g_set_error(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Failed to import buffer: %s", bufferError.message());
        return nullptr;
    }

    auto* gl = priv->context->functions();
    if (!priv->textureId) {
        gl->glGenTextures(1, &priv->textureId);
        gl->glBindTexture(GL_TEXTURE_2D, priv->textureId);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl->glBindTexture(GL_TEXTURE_2D, 0);
    }

    // Буфер движка (dmabuf) привязывается к текстуре без копирования.
    gl->glBindTexture(GL_TEXTURE_2D, priv->textureId);
    s_imageTargetTexture2DOES(GL_TEXTURE_2D, eglImage);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    return wrapNativeTexture();
}

void arm_view_qt_did_update_scene(ArmViewQt* view)
{
    auto* priv = view->priv;
    if (!priv->bufferUpdateRequested)
        return;

    priv->bufferUpdateRequested = false;
    if (priv->committedBuffer)
        wpe_view_buffer_released(WPE_VIEW(view), priv->committedBuffer.get());
    priv->committedBuffer = std::move(priv->pendingBuffer);
    if (priv->committedBuffer)
        wpe_view_buffer_rendered(WPE_VIEW(view), priv->committedBuffer.get());
}

// --- Ввод -------------------------------------------------------------------

static guint buttonFromEvent(QMouseEvent* event)
{
    switch (event->button()) {
    case Qt::LeftButton:
        return WPE_BUTTON_PRIMARY;
    case Qt::MiddleButton:
        return WPE_BUTTON_MIDDLE;
    case Qt::RightButton:
        return WPE_BUTTON_SECONDARY;
    case Qt::BackButton:
        return 8;
    case Qt::ForwardButton:
        return 9;
    default:
        return 0;
    }
}

static uint32_t pointerModifiers(Qt::MouseButtons buttons)
{
    uint32_t result = 0;
    if (buttons & Qt::LeftButton)
        result |= WPE_MODIFIER_POINTER_BUTTON1;
    if (buttons & Qt::MiddleButton)
        result |= WPE_MODIFIER_POINTER_BUTTON2;
    if (buttons & Qt::RightButton)
        result |= WPE_MODIFIER_POINTER_BUTTON3;
    return result;
}

static uint32_t keyboardModifiers(Qt::KeyboardModifiers modifiers)
{
    uint32_t result = 0;
    if (modifiers & Qt::ShiftModifier)
        result |= WPE_MODIFIER_KEYBOARD_SHIFT;
    if (modifiers & Qt::ControlModifier)
        result |= WPE_MODIFIER_KEYBOARD_CONTROL;
    if (modifiers & Qt::AltModifier)
        result |= WPE_MODIFIER_KEYBOARD_ALT;
    if (modifiers & Qt::MetaModifier)
        result |= WPE_MODIFIER_KEYBOARD_META;
    return result;
}

static WPEModifiers mouseEventModifiers(QSinglePointEvent* event)
{
    return static_cast<WPEModifiers>(pointerModifiers(event->buttons()) | keyboardModifiers(event->modifiers()));
}

void arm_view_qt_set_input_scale(ArmViewQt* view, double scale)
{
    view->priv->inputScale = scale > 0 ? scale : 1.0;
    view->priv->lastMousePosition.reset();
}

static QPointF viewPosition(ArmViewQt* view, const QPointF& position)
{
    return position / view->priv->inputScale;
}

static void dispatch(ArmViewQt* view, WPEEvent* event)
{
    wpe_view_event(WPE_VIEW(view), event);
    wpe_event_unref(event);
}

void arm_view_qt_dispatch_mouse_press(ArmViewQt* view, QMouseEvent* event)
{
    auto position = viewPosition(view, event->position());
    auto button = buttonFromEvent(event);
    auto pressCount = wpe_view_compute_press_count(WPE_VIEW(view), position.x(), position.y(), button, event->timestamp());
    dispatch(view, wpe_event_pointer_button_new(WPE_EVENT_POINTER_DOWN, WPE_VIEW(view), WPE_INPUT_SOURCE_MOUSE, event->timestamp(),
        mouseEventModifiers(event), button, position.x(), position.y(), pressCount));
}

static void dispatchPointerMove(ArmViewQt* view, QSinglePointEvent* event)
{
    auto position = viewPosition(view, event->position());
    auto* priv = view->priv;
    auto delta = priv->lastMousePosition ? position - *priv->lastMousePosition : QPointF();
    priv->lastMousePosition = position;
    dispatch(view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, WPE_VIEW(view), WPE_INPUT_SOURCE_MOUSE, event->timestamp(),
        mouseEventModifiers(event), position.x(), position.y(), delta.x(), delta.y()));
}

void arm_view_qt_dispatch_mouse_move(ArmViewQt* view, QMouseEvent* event)
{
    dispatchPointerMove(view, event);
}

void arm_view_qt_dispatch_mouse_release(ArmViewQt* view, QMouseEvent* event)
{
    auto position = viewPosition(view, event->position());
    dispatch(view, wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, WPE_VIEW(view), WPE_INPUT_SOURCE_MOUSE, event->timestamp(),
        mouseEventModifiers(event), buttonFromEvent(event), position.x(), position.y(), 0));
}

void arm_view_qt_dispatch_wheel(ArmViewQt* view, QWheelEvent* event)
{
    auto position = viewPosition(view, event->position());
    QPoint pixels = event->pixelDelta();
    bool precise = !pixels.isNull();
    double dx, dy;
    if (precise) {
        dx = pixels.x() / view->priv->inputScale;
        dy = pixels.y() / view->priv->inputScale;
    } else {
        // Qt: 120 единиц на щелчок колеса; WebKit ожидает число щелчков.
        QPointF ticks = event->angleDelta().toPointF() / 120.0;
        dx = ticks.x();
        dy = ticks.y();
    }
    bool stop = event->phase() == Qt::ScrollEnd;
    dispatch(view, wpe_event_scroll_new(WPE_VIEW(view), WPE_INPUT_SOURCE_MOUSE, event->timestamp(),
        mouseEventModifiers(event), dx, dy, precise, stop, position.x(), position.y()));
}

void arm_view_qt_dispatch_hover_enter(ArmViewQt* view, QHoverEvent*)
{
    view->priv->isHovering = true;
}

void arm_view_qt_dispatch_hover_move(ArmViewQt* view, QHoverEvent* event)
{
    if (view->priv->isHovering)
        dispatchPointerMove(view, event);
}

void arm_view_qt_dispatch_hover_leave(ArmViewQt* view, QHoverEvent* event)
{
    view->priv->isHovering = false;
    auto position = viewPosition(view, event->position());
    dispatch(view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_LEAVE, WPE_VIEW(view), WPE_INPUT_SOURCE_MOUSE, event->timestamp(),
        static_cast<WPEModifiers>(keyboardModifiers(event->modifiers())), position.x(), position.y(), 0, 0));
    view->priv->lastMousePosition.reset();
}

// На Wayland Qt отдаёт в nativeVirtualKey() XKB keysym с учётом текущей
// раскладки (в т.ч. русской), а в nativeScanCode() — XKB keycode.
// В исходной интеграции WPE вместо keycode передавался Qt::Key — это
// ломало сопоставление клавиш, поэтому здесь используются нативные коды.
static void dispatchKey(ArmViewQt* view, QKeyEvent* event, WPEEventType type)
{
    auto modifiers = static_cast<WPEModifiers>(keyboardModifiers(event->modifiers()));
    dispatch(view, wpe_event_keyboard_new(type, WPE_VIEW(view), WPE_INPUT_SOURCE_KEYBOARD, event->timestamp(),
        modifiers, event->nativeScanCode(), event->nativeVirtualKey()));
}

void arm_view_qt_dispatch_key_press(ArmViewQt* view, QKeyEvent* event)
{
    dispatchKey(view, event, WPE_EVENT_KEYBOARD_KEY_DOWN);
}

void arm_view_qt_dispatch_key_release(ArmViewQt* view, QKeyEvent* event)
{
    dispatchKey(view, event, WPE_EVENT_KEYBOARD_KEY_UP);
}

void arm_view_qt_dispatch_touch(ArmViewQt* view, QTouchEvent* event)
{
    WPEEventType type;
    switch (event->type()) {
    case QEvent::TouchBegin:
        type = WPE_EVENT_TOUCH_DOWN;
        break;
    case QEvent::TouchUpdate:
        type = WPE_EVENT_TOUCH_MOVE;
        break;
    case QEvent::TouchEnd:
        type = WPE_EVENT_TOUCH_UP;
        break;
    case QEvent::TouchCancel:
        type = WPE_EVENT_TOUCH_CANCEL;
        break;
    default:
        return;
    }
    auto modifiers = static_cast<WPEModifiers>(keyboardModifiers(event->modifiers()));
    for (const auto& point : event->points()) {
        auto position = viewPosition(view, point.position());
        dispatch(view, wpe_event_touch_new(type, WPE_VIEW(view), WPE_INPUT_SOURCE_TOUCHSCREEN, event->timestamp(),
            modifiers, point.id(), position.x(), position.y()));
    }
}
