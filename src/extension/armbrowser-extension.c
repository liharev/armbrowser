// SPDX-License-Identifier: GPL-3.0-or-later
//
// Расширение веб-процесса armbrowser.
//
// Процессы страниц WebKit работают в песочнице bubblewrap со своим
// пространством имён PID, поэтому браузер не может напрямую узнать, какой
// процесс обслуживает какую вкладку. При создании страницы расширение
// сообщает браузеру PID процесса внутри песочницы и время его запуска
// (в тактах с загрузки системы — оно одинаково во всех пространствах имён).
// По этой паре браузер находит процесс снаружи (поле NSpid в
// /proc/<pid>/status) и переносит его в cgroup вкладки.

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <wpe/webkit-web-process-extension.h>

static guint64 read_self_starttime(void)
{
    char buffer[1024];
    FILE* f = fopen("/proc/self/stat", "r");
    if (!f)
        return 0;
    size_t n = fread(buffer, 1, sizeof(buffer) - 1, f);
    fclose(f);
    buffer[n] = '\0';

    // Имя процесса в скобках может содержать пробелы: считаем поля после ')'.
    char* p = strrchr(buffer, ')');
    if (!p)
        return 0;
    p += 2; // поле 3 (state)
    int field = 3;
    while (*p && field < 22) {
        if (*p == ' ')
            field++;
        p++;
    }
    return g_ascii_strtoull(p, NULL, 10);
}

static void page_created(WebKitWebProcessExtension* extension, WebKitWebPage* page, gpointer user_data)
{
    (void)extension;
    (void)user_data;
    GVariant* params = g_variant_new("(ut)", (guint32)getpid(), read_self_starttime());
    WebKitUserMessage* message = webkit_user_message_new("armbrowser:process", params);
    webkit_web_page_send_message_to_view(page, message, NULL, NULL, NULL);
}

G_MODULE_EXPORT void webkit_web_process_extension_initialize(WebKitWebProcessExtension* extension)
{
    g_signal_connect(extension, "page-created", G_CALLBACK(page_created), NULL);
}
