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

#include "ArmDisplayQt.h"

#include "ArmViewQt.h"
#include "GRef.h"

#include <epoxy/egl.h>

#include <QClipboard>
#include <QGuiApplication>
#include <QInputDevice>
#include <QList>
#include <QPointer>
#include <QScreen>
#include <QMimeData>
#include <qpa/qplatformnativeinterface.h>

#ifndef EGL_DRM_RENDER_NODE_FILE_EXT
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#endif

// ---------------------------------------------------------------------------
// ArmDisplayQt: WPEDisplay поверх EGL-дисплея, который уже открыл Qt.

struct ArmDisplayQtPrivate {
    EGLDisplay eglDisplay = EGL_NO_DISPLAY;
    GRef<WPEDRMDevice> drmDevice;
    // Экраны WPE по одному на QScreen, в том же порядке.
    QList<QPointer<QScreen>> qtScreens;
    QList<GRef<WPEScreen>> screens;
    QList<QMetaObject::Connection> connections;
};

struct _ArmDisplayQt {
    WPEDisplay parent;
    ArmDisplayQtPrivate* priv;
};

// ---------------------------------------------------------------------------
// ArmScreenQt: экран WPE с параметрами QScreen. Без экранов страницы видят
// screen.width == 0 и считают устройство телефоном (corp.express и др.).

struct ArmScreenQtPrivate {
};

struct _ArmScreenQt {
    WPEScreen parent;
    ArmScreenQtPrivate* priv;
};

static void arm_screen_qt_class_setup(ArmScreenQtClass*) { }
ARM_DEFINE_FINAL_TYPE(ArmScreenQt, arm_screen_qt, WPE_TYPE_SCREEN)

static void armScreenQtUpdate(WPEScreen* screen, QScreen* qt)
{
    const QRect geometry = qt->geometry(); // в логических пикселях
    wpe_screen_set_position(screen, geometry.x(), geometry.y());
    wpe_screen_set_size(screen, geometry.width(), geometry.height());
    const QSizeF mm = qt->physicalSize();
    wpe_screen_set_physical_size(screen, qRound(mm.width()), qRound(mm.height()));
    wpe_screen_set_scale(screen, qt->devicePixelRatio());
    wpe_screen_set_refresh_rate(screen, qRound(qt->refreshRate() * 1000));
}

static void armDisplayQtAddScreen(ArmDisplayQt* display, QScreen* qt, bool notify)
{
    auto* priv = display->priv;
    static guint32 nextId = 1;
    auto screen = GRef<WPEScreen>::adopt(WPE_SCREEN(g_object_new(ARM_TYPE_SCREEN_QT, "id", nextId++, nullptr)));
    armScreenQtUpdate(screen.get(), qt);
    priv->qtScreens.append(qt);
    priv->screens.append(screen);
    auto update = [display, qt] {
        const int i = display->priv->qtScreens.indexOf(qt);
        if (i >= 0)
            armScreenQtUpdate(display->priv->screens.at(i).get(), qt);
    };
    priv->connections << QObject::connect(qt, &QScreen::geometryChanged, update)
                      << QObject::connect(qt, &QScreen::physicalDotsPerInchChanged, update)
                      << QObject::connect(qt, &QScreen::refreshRateChanged, update);
    if (notify)
        wpe_display_screen_added(WPE_DISPLAY(display), screen.get());
}

WPEScreen* arm_display_qt_screen_for(ArmDisplayQt* display, QScreen* qt)
{
    auto* priv = display->priv;
    const int i = qt ? priv->qtScreens.indexOf(qt) : -1;
    if (i >= 0)
        return priv->screens.at(i).get();
    return priv->screens.isEmpty() ? nullptr : priv->screens.first().get();
}


static void arm_display_qt_class_setup(ArmDisplayQtClass*);
ARM_DEFINE_FINAL_TYPE(ArmDisplayQt, arm_display_qt, WPE_TYPE_DISPLAY)

static gboolean armDisplayQtConnect(WPEDisplay* display, GError** error)
{
    auto* priv = ARM_DISPLAY_QT(display)->priv;

    auto eglDisplay = static_cast<EGLDisplay>(QGuiApplication::platformNativeInterface()->nativeResourceForIntegration("eglDisplay"));
    if (!eglDisplay) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "Cannot access EGL display via Qt");
        return FALSE;
    }
    priv->eglDisplay = eglDisplay;

    if (!epoxy_has_egl_extension(eglDisplay, "EGL_EXT_device_query")) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "'EGL_EXT_device_query' not available");
        return FALSE;
    }

    EGLDeviceEXT eglDevice;
    if (!eglQueryDisplayAttribEXT(eglDisplay, EGL_DEVICE_EXT, reinterpret_cast<EGLAttrib*>(&eglDevice))) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "'EGLDeviceEXT' not available");
        return FALSE;
    }

    const char* extensions = eglQueryDeviceStringEXT(eglDevice, EGL_EXTENSIONS);
    if (!epoxy_extension_in_string(extensions, "EGL_EXT_device_drm")) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "'EGL_EXT_device_drm' not available");
        return FALSE;
    }
    const char* drmDevice = eglQueryDeviceStringEXT(eglDevice, EGL_DRM_DEVICE_FILE_EXT);

    if (!epoxy_extension_in_string(extensions, "EGL_EXT_device_drm_render_node")) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "'EGL_EXT_device_drm_render_node' not available");
        return FALSE;
    }
    const char* drmRenderNode = eglQueryDeviceStringEXT(eglDevice, EGL_DRM_RENDER_NODE_FILE_EXT);

    priv->drmDevice = GRef<WPEDRMDevice>::adopt(wpe_drm_device_new(drmDevice, drmRenderNode));

    // Экраны и устройства ввода. Без сведений о мыши страница видит
    // (hover: none) и (pointer: coarse) и решает, что это телефон.
    auto* armDisplay = ARM_DISPLAY_QT(display);
    for (QScreen* qt : QGuiApplication::screens())
        armDisplayQtAddScreen(armDisplay, qt, false);
    priv->connections << QObject::connect(qGuiApp, &QGuiApplication::screenAdded, [armDisplay](QScreen* qt) {
        armDisplayQtAddScreen(armDisplay, qt, true);
    });
    priv->connections << QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, [armDisplay](QScreen* qt) {
        auto* p = armDisplay->priv;
        const int i = p->qtScreens.indexOf(qt);
        if (i < 0)
            return;
        GRef<WPEScreen> screen = p->screens.at(i);
        p->qtScreens.removeAt(i);
        p->screens.removeAt(i);
        wpe_display_screen_removed(WPE_DISPLAY(armDisplay), screen.get());
    });

    guint devices = WPE_AVAILABLE_INPUT_DEVICE_MOUSE | WPE_AVAILABLE_INPUT_DEVICE_KEYBOARD;
    for (const QInputDevice* device : QInputDevice::devices()) {
        if (device->type() == QInputDevice::DeviceType::TouchScreen)
            devices |= WPE_AVAILABLE_INPUT_DEVICE_TOUCHSCREEN;
    }
    wpe_display_set_available_input_devices(display, static_cast<WPEAvailableInputDevices>(devices));
    return TRUE;
}

static guint armDisplayQtGetNScreens(WPEDisplay* display)
{
    return guint(ARM_DISPLAY_QT(display)->priv->screens.size());
}

static WPEScreen* armDisplayQtGetScreen(WPEDisplay* display, guint index)
{
    auto* priv = ARM_DISPLAY_QT(display)->priv;
    return index < guint(priv->screens.size()) ? priv->screens.at(index).get() : nullptr;
}

static WPEView* armDisplayQtCreateView(WPEDisplay* display)
{
    auto* displayQt = ARM_DISPLAY_QT(display);
    auto* view = arm_view_qt_new(displayQt);
    auto toplevel = GRef<WPEToplevel>::adopt(arm_toplevel_qt_new(displayQt));
    wpe_view_set_toplevel(view, toplevel.get());
    return view;
}

static gpointer armDisplayQtGetEGLDisplay(WPEDisplay* display, GError**)
{
    return ARM_DISPLAY_QT(display)->priv->eglDisplay;
}

static WPEDRMDevice* armDisplayQtGetDRMDevice(WPEDisplay* display)
{
    return ARM_DISPLAY_QT(display)->priv->drmDevice.get();
}

static WPEClipboard* armDisplayQtGetClipboard(WPEDisplay* display)
{
    return WPE_CLIPBOARD(g_object_new(ARM_TYPE_CLIPBOARD_QT, "display", display, nullptr));
}

static void arm_display_qt_class_setup(ArmDisplayQtClass* klass)
{
    WPEDisplayClass* displayClass = WPE_DISPLAY_CLASS(klass);
    displayClass->connect = armDisplayQtConnect;
    displayClass->create_view = armDisplayQtCreateView;
    displayClass->get_egl_display = armDisplayQtGetEGLDisplay;
    displayClass->get_drm_device = armDisplayQtGetDRMDevice;
    displayClass->get_clipboard = armDisplayQtGetClipboard;
    displayClass->get_n_screens = armDisplayQtGetNScreens;
    displayClass->get_screen = armDisplayQtGetScreen;
}

WPEDisplay* arm_display_qt_new(void)
{
    return WPE_DISPLAY(g_object_new(ARM_TYPE_DISPLAY_QT, nullptr));
}

// ---------------------------------------------------------------------------
// ArmToplevelQt: окно верхнего уровня, в котором живёт один WPEView.

struct ArmToplevelQtPrivate {
    ArmToplevelClient* client = nullptr;
};

struct _ArmToplevelQt {
    WPEToplevel parent;
    ArmToplevelQtPrivate* priv;
};

static void arm_toplevel_qt_class_setup(ArmToplevelQtClass*);
ARM_DEFINE_FINAL_TYPE(ArmToplevelQt, arm_toplevel_qt, WPE_TYPE_TOPLEVEL)

static gboolean armToplevelQtResize(WPEToplevel* toplevel, int width, int height)
{
    wpe_toplevel_resized(toplevel, width, height);
    wpe_toplevel_foreach_view(toplevel, [](WPEToplevel* toplevel, WPEView* view, gpointer) -> gboolean {
        int w, h;
        wpe_toplevel_get_size(toplevel, &w, &h);
        wpe_view_resized(view, w, h);
        return FALSE;
    }, nullptr);
    return TRUE;
}

static gboolean armToplevelQtSetFullscreen(WPEToplevel* toplevel, gboolean fullscreen)
{
    auto* priv = ARM_TOPLEVEL_QT(toplevel)->priv;
    return priv->client ? priv->client->toplevelSetFullscreen(fullscreen) : FALSE;
}

static WPEScreen* armToplevelQtGetScreen(WPEToplevel* toplevel)
{
    auto* priv = ARM_TOPLEVEL_QT(toplevel)->priv;
    auto* display = ARM_DISPLAY_QT(wpe_toplevel_get_display(toplevel));
    if (!display)
        return nullptr;
    return arm_display_qt_screen_for(display, priv->client ? priv->client->toplevelScreen() : QGuiApplication::primaryScreen());
}

static void arm_toplevel_qt_class_setup(ArmToplevelQtClass* klass)
{
    WPEToplevelClass* toplevelClass = WPE_TOPLEVEL_CLASS(klass);
    toplevelClass->resize = armToplevelQtResize;
    toplevelClass->set_fullscreen = armToplevelQtSetFullscreen;
    toplevelClass->get_screen = armToplevelQtGetScreen;
}

WPEToplevel* arm_toplevel_qt_new(ArmDisplayQt* display)
{
    g_return_val_if_fail(ARM_IS_DISPLAY_QT(display), nullptr);
    return WPE_TOPLEVEL(g_object_new(ARM_TYPE_TOPLEVEL_QT, "display", display, nullptr));
}

void arm_toplevel_qt_set_client(ArmToplevelQt* toplevel, ArmToplevelClient* client)
{
    g_return_if_fail(ARM_IS_TOPLEVEL_QT(toplevel));
    toplevel->priv->client = client;
    if (client)
        wpe_toplevel_screen_changed(WPE_TOPLEVEL(toplevel));
}

// ---------------------------------------------------------------------------
// ArmClipboardQt: связывает буфер обмена WebKit с системным через QClipboard.

static constexpr const char* kTextUtf8 = "text/plain;charset=utf-8";
static constexpr const char* kText = "text/plain";

struct ArmClipboardQtPrivate {
    QMetaObject::Connection connection;
    bool settingFromWebKit = false;
};

struct _ArmClipboardQt {
    WPEClipboard parent;
    ArmClipboardQtPrivate* priv;
};

static void arm_clipboard_qt_class_setup(ArmClipboardQtClass*);
ARM_DEFINE_FINAL_TYPE(ArmClipboardQt, arm_clipboard_qt, WPE_TYPE_CLIPBOARD)

static void armClipboardQtAnnounceSystemFormats(ArmClipboardQt* clipboard)
{
    // Содержимое системного буфера сменилось извне: сообщаем WebKit список
    // форматов, а сами данные отдадим по запросу в read().
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData(QClipboard::Clipboard);
    GPtrArray* formats = nullptr;
    if (mime && !mime->formats().isEmpty()) {
        formats = g_ptr_array_new_null_terminated(4, nullptr, TRUE);
        if (mime->hasText()) {
            g_ptr_array_add(formats, const_cast<char*>(g_intern_static_string(kText)));
            g_ptr_array_add(formats, const_cast<char*>(g_intern_static_string(kTextUtf8)));
        }
        for (const QString& f : mime->formats()) {
            if (f == QLatin1String(kText) || f == QLatin1String(kTextUtf8))
                continue;
            g_ptr_array_add(formats, const_cast<char*>(g_intern_string(f.toUtf8().constData())));
        }
    }
    WPE_CLIPBOARD_CLASS(arm_clipboard_qt_parent_class)->changed(WPE_CLIPBOARD(clipboard), formats, FALSE, nullptr);
    if (formats)
        g_ptr_array_unref(formats);
}

static void armClipboardQtConstructed(GObject* object)
{
    G_OBJECT_CLASS(arm_clipboard_qt_parent_class)->constructed(object);
    auto* clipboard = ARM_CLIPBOARD_QT(object);
    clipboard->priv->connection = QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, [clipboard] {
        if (clipboard->priv->settingFromWebKit)
            return;
        armClipboardQtAnnounceSystemFormats(clipboard);
    });
    armClipboardQtAnnounceSystemFormats(clipboard);
}

static void armClipboardQtDispose(GObject* object)
{
    QObject::disconnect(ARM_CLIPBOARD_QT(object)->priv->connection);
    G_OBJECT_CLASS(arm_clipboard_qt_parent_class)->dispose(object);
}

static GBytes* armClipboardQtRead(WPEClipboard*, const char* format)
{
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData(QClipboard::Clipboard);
    if (!mime)
        return nullptr;

    QByteArray data;
    if (!g_strcmp0(format, kText) || !g_strcmp0(format, kTextUtf8))
        data = mime->text().toUtf8();
    else
        data = mime->data(QString::fromUtf8(format));
    return g_bytes_new(data.constData(), data.size());
}

static void armClipboardQtChanged(WPEClipboard* clipboard, GPtrArray* formats, gboolean isLocal, WPEClipboardContent* content)
{
    if (isLocal) {
        // Страница скопировала данные: кладём их в системный буфер.
        auto* mime = new QMimeData;
        if (content) {
            if (const char* text = wpe_clipboard_content_get_text(content))
                mime->setText(QString::fromUtf8(text));
            if (formats) {
                for (guint i = 0; i < formats->len; ++i) {
                    const char* format = static_cast<const char*>(g_ptr_array_index(formats, i));
                    if (!g_strcmp0(format, kText) || !g_strcmp0(format, kTextUtf8))
                        continue;
                    if (GBytes* bytes = wpe_clipboard_content_get_bytes(content, format)) {
                        gsize size;
                        auto* ptr = static_cast<const char*>(g_bytes_get_data(bytes, &size));
                        mime->setData(QString::fromUtf8(format), QByteArray(ptr, static_cast<qsizetype>(size)));
                    }
                }
            }
        }
        auto* priv = ARM_CLIPBOARD_QT(clipboard)->priv;
        priv->settingFromWebKit = true;
        QGuiApplication::clipboard()->setMimeData(mime, QClipboard::Clipboard);
        priv->settingFromWebKit = false;
    }
    WPE_CLIPBOARD_CLASS(arm_clipboard_qt_parent_class)->changed(clipboard, formats, isLocal, content);
}

static void arm_clipboard_qt_class_setup(ArmClipboardQtClass* klass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(klass);
    objectClass->constructed = armClipboardQtConstructed;
    objectClass->dispose = armClipboardQtDispose;

    WPEClipboardClass* clipboardClass = WPE_CLIPBOARD_CLASS(klass);
    clipboardClass->read = armClipboardQtRead;
    clipboardClass->changed = armClipboardQtChanged;
}
