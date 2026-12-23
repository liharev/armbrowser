// SPDX-License-Identifier: BSD-2-Clause
// Основано на Source/WebKit/UIProcess/API/wpe/qt6/WPEViewQtQuick.* из WPE WebKit
// (Copyright (C) 2024 Igalia S.L., BSD-2-Clause).
#pragma once

#include "ArmDisplayQt.h"

class QCursor;
class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QQuickWindow;
class QSGTexture;
class QSize;
class QTouchEvent;
class QWheelEvent;

// То, что WPEView нужно от QQuickItem, в который он рисует.
class ArmViewHost {
public:
    virtual ~ArmViewHost() = default;
    virtual QQuickWindow* hostWindow() const = 0;
    // Пришёл новый кадр: нужно перерисовать сцену Qt Quick.
    virtual void hostScheduleUpdate() = 0;
    virtual void hostSetCursor(const QCursor&) = 0;
};

G_BEGIN_DECLS

#define ARM_TYPE_VIEW_QT (arm_view_qt_get_type())
G_DECLARE_FINAL_TYPE(ArmViewQt, arm_view_qt, ARM, VIEW_QT, WPEView)

WPEView* arm_view_qt_new(ArmDisplayQt* display);

G_END_DECLS

gboolean arm_view_qt_initialize_rendering(ArmViewQt*, ArmViewHost*, GError**);
void arm_view_qt_invalidate_rendering(ArmViewQt*);
void arm_view_qt_detach_host(ArmViewQt*);
QSGTexture* arm_view_qt_render_buffer_to_texture(ArmViewQt*, const QSize&, GError**);
void arm_view_qt_did_update_scene(ArmViewQt*);

void arm_view_qt_dispatch_mouse_press(ArmViewQt*, QMouseEvent*);
void arm_view_qt_dispatch_mouse_move(ArmViewQt*, QMouseEvent*);
void arm_view_qt_dispatch_mouse_release(ArmViewQt*, QMouseEvent*);
void arm_view_qt_dispatch_wheel(ArmViewQt*, QWheelEvent*);
// Масштаб страницы: координаты событий делятся на него.
void arm_view_qt_set_input_scale(ArmViewQt*, double scale);
void arm_view_qt_dispatch_hover_enter(ArmViewQt*, QHoverEvent*);
void arm_view_qt_dispatch_hover_move(ArmViewQt*, QHoverEvent*);
void arm_view_qt_dispatch_hover_leave(ArmViewQt*, QHoverEvent*);
void arm_view_qt_dispatch_key_press(ArmViewQt*, QKeyEvent*);
void arm_view_qt_dispatch_key_release(ArmViewQt*, QKeyEvent*);
void arm_view_qt_dispatch_touch(ArmViewQt*, QTouchEvent*);
