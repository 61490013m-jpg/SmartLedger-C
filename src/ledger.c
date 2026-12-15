#include "ledger.h"

#include <stdio.h>
#include <stdlib.h>

void ledger_init(Ledger *ledger)
{
    if (ledger == NULL) {
        return;
    }
    ledger->items = NULL;
    ledger->count = 0;
    ledger->capacity = 0;
}

void ledger_free(Ledger *ledger)
{
    if (ledger == NULL) {
        return;
    }
    free(ledger->items);
    ledger->items = NULL;
    ledger->count = 0;
    ledger->capacity = 0;
}

int ledger_add(Ledger *ledger, const Record *record)
{
    if (ledger == NULL || record == NULL) {
        return -1;
    }

    if (ledger->count == ledger->capacity) {
        size_t new_capacity = (ledger->capacity == 0) ? 4 : ledger->capacity * 2;
        Record *items = realloc(ledger->items, new_capacity * sizeof(*items));
        if (items == NULL) {
            return -1;
        }
        ledger->items = items;
        ledger->capacity = new_capacity;
    }

    ledger->items[ledger->count++] = *record;
    return 0;
}

int ledger_update_by_id(Ledger *ledger, int id, const Record *record)
{
    (void)ledger;
    (void)id;
    (void)record;
    return -1; /* TODO: 依 ID 修改 */
}

int ledger_delete_by_id(Ledger *ledger, int id)
{
    (void)ledger;
    (void)id;
    return -1; /* TODO: 依 ID 刪除 */
}

const Record *ledger_find_by_id(const Ledger *ledger, int id)
{
    (void)ledger;
    (void)id;
    return NULL; /* TODO: 依 ID 查詢 */
}

size_t ledger_search(const Ledger *ledger, const char *keyword,
                     Record *out, size_t out_capacity)
{
    (void)ledger;
    (void)keyword;
    (void)out;
    (void)out_capacity;
    return 0; /* TODO: 關鍵字查詢 */
}

void ledger_sort_by_amount(Ledger *ledger, int descending)
{
    (void)ledger;
    (void)descending; /* TODO: qsort 依金額排序 */
}

void ledger_sort_by_date(Ledger *ledger, int descending)
{
    (void)ledger;
    (void)descending; /* TODO: qsort 依日期排序 */
}

int ledger_load_csv(Ledger *ledger, const char *path)
{
    (void)ledger;
    (void)path;
    return -1; /* TODO: 讀取 data/records.csv */
}

int ledger_save_csv(const Ledger *ledger, const char *path)
{
    (void)ledger;
    (void)path;
    return -1; /* TODO: 寫入 data/records.csv */
}
