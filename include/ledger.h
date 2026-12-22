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
    char payment[16];       // 付款方式：現金、銀行、信用卡（舊格式帳目預設「現金」）
    char currency[8];       // 幣別代碼：TWD、USD 等（舊格式帳目預設「TWD」）
    char photo[64];         // 照片檔名（存於 data/photos/，空字串代表無照片）
} Record;

typedef struct {
    Record *items;          // 動態陣列指標
    size_t count;           // 目前筆數
    size_t capacity;        // 目前配置容量（滿了自動 realloc 兩倍）
} Ledger;

/* 月度統計摘要（依月份 YYYY-MM 彙整） */
typedef struct {
    char month[8];          // 月份：YYYY-MM
    double income;          // 當月收入合計
    double expense;         // 當月支出合計
} MonthlyStat;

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

/* 月度統計：彙整每月收入與支出，結果依月份由舊到新排序寫入 out；
   回傳實際寫入的月份數（最多 out_capacity 筆）。 */
size_t ledger_monthly_stats(const Ledger *ledger, MonthlyStat *out,
                            size_t out_capacity);

/* 報表匯出：將摘要、月度統計、分類支出明細與全部帳目寫入文字檔；
   成功回傳 0，失敗回傳 -1。 */
int ledger_export_report(const Ledger *ledger, const char *path);

/* 分類清單讀寫（data/categories.txt，一行一個分類）。
   載入：檔案不存在或為空回傳 0（由呼叫端改用預設分類）；
   儲存：成功回傳 0，失敗回傳 -1。 */
size_t ledger_load_categories(const char *path, char categories[][32],
                              size_t max_categories);
int ledger_save_categories(const char *path, const char *const *categories,
                           size_t count);

#endif /* LEDGER_H */
