#ifndef LEDGER_H
#define LEDGER_H

#include <stddef.h>

typedef enum {
    TYPE_EXPENSE = 0, /* 支出 */
    TYPE_INCOME = 1   /* 收入 */
} RecordType;

typedef struct {
    int id;                 // 唯一流水號
    char date[12];          // 日期格式：YYYY-MM-DD
    RecordType type;        // 收支類型
    char category[32];      // 分類
    double amount;          // 金額
    char note[128];         // 備註說明
} Record;

typedef struct {
    Record *items;          // 動態陣列指標
    size_t count;           // 目前筆數
    size_t capacity;        // 目前配置容量（滿了自動 realloc 兩倍）
} Ledger;

void ledger_init(Ledger *ledger);
void ledger_free(Ledger *ledger);
int ledger_add(Ledger *ledger, const Record *record);
int ledger_update_by_id(Ledger *ledger, int id, const Record *record);
int ledger_delete_by_id(Ledger *ledger, int id);
const Record *ledger_find_by_id(const Ledger *ledger, int id);
size_t ledger_search(const Ledger *ledger, const char *keyword,
                     Record *out, size_t out_capacity);
void ledger_sort_by_amount(Ledger *ledger, int descending);
void ledger_sort_by_date(Ledger *ledger, int descending);
int ledger_load_csv(Ledger *ledger, const char *path);
int ledger_save_csv(const Ledger *ledger, const char *path);

#endif /* LEDGER_H */
