// SPDX-License-Identifier: GPL-3.0-or-later
//
// Проверка блокировщика рекламы на реальных списках:
//   adblock-tool out.json list1.txt [list2.txt ...]
// Преобразует списки, затем компилирует правила движком WebKit (как это
// делает браузер) и сообщает время и пиковую память. Ненулевой код
// возврата — WebKit отверг правила.
#include "adblock/FilterConverter.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <cstdio>
#include <sys/resource.h>
#include <wpe/webkit.h>

static long peakRssMiB()
{
    struct rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    return usage.ru_maxrss / 1024;
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s out.json list.txt...\n", argv[0]);
        return 2;
    }
    QList<QByteArray> lists;
    for (int i = 2; i < argc; ++i) {
        QFile f(QString::fromLocal8Bit(argv[i]));
        if (!f.open(QIODevice::ReadOnly)) {
            std::fprintf(stderr, "cannot read %s\n", argv[i]);
            return 1;
        }
        lists << f.readAll();
    }

    QElapsedTimer timer;
    timer.start();
    auto result = FilterConverter::convert(lists);
    lists.clear();
    std::printf("convert: network=%d hiding=%d skipped=%d bytes=%lld ms=%lld peak=%ldMiB\n", result.networkRules,
        result.hidingSelectors, result.skipped, qlonglong(result.json.size()), qlonglong(timer.elapsed()), peakRssMiB());
    QFile out(QString::fromLocal8Bit(argv[1]));
    if (!out.open(QIODevice::WriteOnly) || out.write(result.json) != result.json.size())
        return 1;
    out.close();

    QTemporaryDir storeDir;
    WebKitUserContentFilterStore* store = webkit_user_content_filter_store_new(storeDir.path().toUtf8().constData());
    GBytes* bytes = g_bytes_new(result.json.constData(), gsize(result.json.size()));
    result.json.clear();
    result.json.squeeze();

    struct State {
        GMainLoop* loop;
        int status = 1;
    } state { g_main_loop_new(nullptr, FALSE) };
    timer.restart();
    webkit_user_content_filter_store_save(store, "test", bytes, nullptr,
        [](GObject* source, GAsyncResult* res, gpointer data) {
            auto* state = static_cast<State*>(data);
            GError* error = nullptr;
            WebKitUserContentFilter* filter = webkit_user_content_filter_store_save_finish(WEBKIT_USER_CONTENT_FILTER_STORE(source), res, &error);
            if (filter) {
                state->status = 0;
                webkit_user_content_filter_unref(filter);
            } else {
                std::fprintf(stderr, "compile failed: %s\n", error ? error->message : "?");
                g_clear_error(&error);
            }
            g_main_loop_quit(state->loop);
        },
        &state);
    g_main_loop_run(state.loop);
    std::printf("compile: %s ms=%lld peak=%ldMiB\n", state.status ? "FAILED" : "ok", qlonglong(timer.elapsed()), peakRssMiB());

    qint64 compiled = 0;
    for (const QFileInfo& fi : QDir(storeDir.path()).entryInfoList(QDir::Files))
        compiled += fi.size();
    std::printf("compiled size: %lld bytes\n", qlonglong(compiled));

    g_bytes_unref(bytes);
    g_object_unref(store);
    g_main_loop_unref(state.loop);
    return state.status;
}
