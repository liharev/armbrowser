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

#include <libsoup/soup.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <wpe/webkit-web-process-extension.h>

// «Представление для сайтов»: сайт (и его поддомены) → строка User-Agent.
// Правила присылает браузер — при запуске процесса и при каждом изменении.
static GHashTable* identities = NULL;

static void set_identities(GVariant* table)
{
    if (!identities)
        identities = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_hash_table_remove_all(identities);
    if (!table || !g_variant_is_of_type(table, G_VARIANT_TYPE("a{ss}")))
        return;
    GVariantIter iter;
    const char* host;
    const char* agent;
    g_variant_iter_init(&iter, table);
    while (g_variant_iter_next(&iter, "{&s&s}", &host, &agent))
        g_hash_table_insert(identities, g_strdup(host), g_strdup(agent));
}

// Строка для узла: сам узел или ближайший родительский домен с правилом.
static const char* agent_for_uri(const char* uri)
{
    if (!uri || !identities || !g_hash_table_size(identities))
        return NULL;
    GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
    if (!parsed)
        return NULL;
    const char* agent = NULL;
    const char* host = g_uri_get_host(parsed);
    for (const char* h = host; h && *h && !agent; ) {
        agent = g_hash_table_lookup(identities, h);
        h = strchr(h, '.');
        if (h)
            h++;
    }
    g_uri_unref(parsed);
    return agent;
}

static gboolean send_request(WebKitWebPage* page, WebKitURIRequest* request, WebKitURIResponse* redirect, gpointer user_data)
{
    (void)redirect;
    (void)user_data;
    // По сайту страницы (её запросы к другим узлам — с той же строкой), а
    // если правила у страницы нет — по адресу самого запроса (переход на
    // сайт с правилом).
    const char* agent = agent_for_uri(webkit_web_page_get_uri(page));
    if (!agent)
        agent = agent_for_uri(webkit_uri_request_get_uri(request));
    if (agent) {
        SoupMessageHeaders* headers = webkit_uri_request_get_http_headers(request);
        if (headers)
            soup_message_headers_replace(headers, "User-Agent", agent);
    }
    return FALSE;
}

static gboolean user_message(WebKitWebProcessExtension* extension, WebKitUserMessage* message, gpointer user_data)
{
    (void)extension;
    (void)user_data;
    if (g_strcmp0(webkit_user_message_get_name(message), "armbrowser:identities") != 0)
        return FALSE;
    set_identities(webkit_user_message_get_parameters(message));
    return TRUE;
}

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
    g_signal_connect(page, "send-request", G_CALLBACK(send_request), NULL);
}

G_MODULE_EXPORT void webkit_web_process_extension_initialize_with_user_data(WebKitWebProcessExtension* extension, const GVariant* user_data)
{
    set_identities((GVariant*)user_data);
    g_signal_connect(extension, "page-created", G_CALLBACK(page_created), NULL);
    g_signal_connect(extension, "user-message-received", G_CALLBACK(user_message), NULL);
}
