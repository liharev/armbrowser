// SPDX-License-Identifier: BSD-2-Clause
// Основано на Source/WebKit/UIProcess/API/wpe/qt6/WPEDisplayQtQuick.* и
// WPEToplevelQtQuick.* из WPE WebKit (Copyright (C) 2024 Igalia S.L., BSD-2-Clause).
// Дополнено: общий буфер обмена с Qt, полноэкранный режим.
#pragma once

#include <wpe/wpe-platform.h>

class QScreen;

class ArmToplevelClient {
public:
    virtual ~ArmToplevelClient() = default;
    // Страница запросила (или отменила) полноэкранный режим, например видео.
    virtual bool toplevelSetFullscreen(bool fullscreen) = 0;
    // Экран, на котором сейчас окно (для window.screen и масштаба страниц).
    virtual QScreen* toplevelScreen() const = 0;
};

G_BEGIN_DECLS

#define ARM_TYPE_DISPLAY_QT (arm_display_qt_get_type())
G_DECLARE_FINAL_TYPE(ArmDisplayQt, arm_display_qt, ARM, DISPLAY_QT, WPEDisplay)

#define ARM_TYPE_TOPLEVEL_QT (arm_toplevel_qt_get_type())
G_DECLARE_FINAL_TYPE(ArmToplevelQt, arm_toplevel_qt, ARM, TOPLEVEL_QT, WPEToplevel)

#define ARM_TYPE_SCREEN_QT (arm_screen_qt_get_type())
G_DECLARE_FINAL_TYPE(ArmScreenQt, arm_screen_qt, ARM, SCREEN_QT, WPEScreen)

#define ARM_TYPE_CLIPBOARD_QT (arm_clipboard_qt_get_type())
G_DECLARE_FINAL_TYPE(ArmClipboardQt, arm_clipboard_qt, ARM, CLIPBOARD_QT, WPEClipboard)

WPEDisplay* arm_display_qt_new(void);

WPEToplevel* arm_toplevel_qt_new(ArmDisplayQt* display);
// Экран WPE для экрана Qt (или первый, если такого нет).
WPEScreen* arm_display_qt_screen_for(ArmDisplayQt* display, QScreen* screen);
void arm_toplevel_qt_set_client(ArmToplevelQt* toplevel, ArmToplevelClient* client);

G_END_DECLS
