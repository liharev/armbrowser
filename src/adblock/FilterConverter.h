// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>

// Преобразование списков в формате Adblock Plus (EasyList, RU AdList) в
// правила блокировки контента WebKit (JSON, формат Safari Content Blockers).
//
// WebKit компилирует правила один раз в байткод, который хранится на диске
// и отображается в память всех процессов страниц, поэтому фильтрация не
// стоит почти ничего во время работы — в отличие от расширений-блокировщиков.
//
// Поддерживается то, что можно выразить средствами WebKit:
//   - сетевые правила: ||домен^, |начало, конец|, *, ^, исключения @@;
//   - параметры $third-party, $domain=, типы ресурсов, $match-case,
//     $document, $generichide, $elemhide, $popup;
//   - скрытие элементов ##селектор, домен##селектор, исключения #@#.
// Остальное (регулярные выражения, $redirect, $csp, процедурные фильтры
// #?#, скриптлеты #$#) пропускается: WebKit не умеет это выполнять, а
// ошибка в любом правиле сорвала бы компиляцию всего списка.
namespace FilterConverter {

struct Result {
    QByteArray json;
    int networkRules = 0;    // правила блокировки и исключения
    int hidingSelectors = 0; // селекторы скрытия элементов
    int skipped = 0;         // строки, которые нельзя выразить в WebKit
};

// Списки объединяются в один набор правил: исключения в WebKit действуют
// только на правила того же набора, а исключения RU AdList часто снимают
// блокировки EasyList.
Result convert(const QList<QByteArray>& lists);

} // namespace FilterConverter
