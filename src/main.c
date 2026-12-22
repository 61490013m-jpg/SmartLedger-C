/*
 * SmartLedger-C 主程式：狀態機迴圈。
 * 串接三大模組：ledger（帳務核心與 CSV）、ai_bridge（本地 AI）、ui（終端機介面）。
 * 所有輸入一律經由 ui 的安全讀取函式（fgets＋strtol/strtod），避免裸 scanf。
 */
/* 嚴格 -std=c11 下 glibc 預設隱藏 POSIX 宣告（本檔 usleep 依賴之），
   須於任何系統標頭前定義 _DEFAULT_SOURCE 以取得其原型，否則 -Werror 失敗。 */
#define _DEFAULT_SOURCE
#include "ledger.h"
#include "ui.h"
#include "ai_bridge.h"
#include "currency.h"
#include "wheel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <ctype.h>
#include <unistd.h>

/* AI 財務健檢文字緩衝區大小 */
#define AI_ADVICE_BUF_SIZE 1024

/* 資料檔案路徑 */
#define RECORDS_CSV "data/records.csv"
#define SAMPLE_CSV  "data/sample.csv"
#define CATEGORIES_TXT "data/categories.txt"
#define DEFAULT_REPORT_TXT "data/report.txt"

/* 分類管理上限（與 Record.category 緩衝區一致） */
#define MAX_CATEGORIES 32
#define CATEGORY_NAME_LEN 32

/* 預設分類：data/categories.txt 不存在或為空時使用 */
static const char *const k_default_categories[] = {
    "飲食", "交通", "娛樂", "居住",
    "醫療", "購物", "薪資", "其他"
};
#define DEFAULT_CATEGORY_COUNT \
    (sizeof(k_default_categories) / sizeof(k_default_categories[0]))

/* 目前使用的分類清單（啟動時自 data/categories.txt 載入） */
static char g_categories[MAX_CATEGORIES][CATEGORY_NAME_LEN];
static size_t g_category_count = 0;

/* 供「字串指標陣列」介面（save/ui 系列函式）使用的平行指標陣列；
   g_categories 為二維陣列，不能直接轉型為 char** ，須逐列取指標。 */
static const char *g_cat_ptrs[MAX_CATEGORIES];

/* 同步指標陣列：任何對 g_categories 的增刪改之後都必須呼叫。 */
static void categories_sync_ptrs(void)
{
    size_t i;
    for (i = 0; i < g_category_count; i++) {
        g_cat_ptrs[i] = g_categories[i];
    }
}

/* ---------------------------------------------------------------------- */
/* 內部輔助函式                                                            */
/* ---------------------------------------------------------------------- */

/* 回傳目前最大流水號 +1（空帳本從 1 開始）。 */
static int next_id(const Ledger *ledger)
{
    int max_id = 0;
    size_t i;
    for (i = 0; i < ledger->count; i++) {
        if (ledger->items[i].id > max_id) {
            max_id = ledger->items[i].id;
        }
    }
    return max_id + 1;
}

/* 檢查 YYYY-MM-DD 字貌（不驗證曆法）。 */
static int is_valid_date(const char *s)
{
    size_t i;
    if (strlen(s) != 10) {
        return 0;
    }
    for (i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (s[i] != '-') {
                return 0;
            }
        } else if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
    }
    return 1;
}

/* 取得今日日期字串（YYYY-MM-DD）。 */
static void get_today(char *out, size_t size)
{
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    if (tm_info != NULL && strftime(out, size, "%Y-%m-%d", tm_info) > 0) {
        return;
    }
    strcpy(out, "unknown");
}

/* ---------------------------------------------------------------------- */
/* 分類清單管理                                                            */
/* ---------------------------------------------------------------------- */

/* 載入分類清單：data/categories.txt 不存在或為空時改用預設分類。 */
static void categories_load(void)
{
    g_category_count = ledger_load_categories(CATEGORIES_TXT, g_categories,
                                              MAX_CATEGORIES);
    if (g_category_count == 0) {
        size_t i;
        size_t n = DEFAULT_CATEGORY_COUNT;
        if (n > MAX_CATEGORIES) {
            n = MAX_CATEGORIES;
        }
        for (i = 0; i < n; i++) {
            snprintf(g_categories[i], CATEGORY_NAME_LEN, "%s",
                     k_default_categories[i]);
        }
        g_category_count = n;
    }
    categories_sync_ptrs();
}

/* 儲存分類清單至 data/categories.txt（失敗僅警告，不中斷操作）。 */
static void categories_save(void)
{
    if (ledger_save_categories(CATEGORIES_TXT, g_cat_ptrs,
                               g_category_count) != 0) {
        printf("警告：無法儲存 %s，變更僅在本次執行期間有效。\n",
               CATEGORIES_TXT);
    }
}

/* ---------------------------------------------------------------------- */
/* 手動輸入與新增帳目                                                      */
/* ---------------------------------------------------------------------- */

/*
 * 手動輸入一筆帳目（AI 解析失敗或快速記帳時的輸入流程）。
 * base 不為 NULL 時（修改帳目），各欄位以 base 的值為預設值，
 * 直接按 Enter 即保留原值；base 為 NULL 時日期預設今天、類型預設支出。
 * 成功回傳 0，讀取失敗（EOF）回傳 -1。
 */
static int manual_input_record(Record *rec, const Record *base)
{
    char today[12];
    RecordType default_type = (base != NULL) ? base->type : TYPE_EXPENSE;
    double default_amount = (base != NULL) ? base->amount : 0.0;

    get_today(today, sizeof(today));

    /* 日期：空白取預設（修改時為原日期、新增時為今天） */
    for (;;) {
        const char *date_default = (base != NULL) ? base->date : today;
        if (ui_read_line("日期（YYYY-MM-DD，直接按 Enter 取預設）：",
                         rec->date, sizeof(rec->date)) != 0) {
            return -1;
        }
        if (rec->date[0] == '\0') {
            snprintf(rec->date, sizeof(rec->date), "%s", date_default);
            break;
        }
        if (is_valid_date(rec->date)) {
            break;
        }
        printf("日期格式有誤，請使用 YYYY-MM-DD。\n");
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }

    /* 類型：1 收入、0 支出；空白取預設 */
    for (;;) {
        char line[16];
        printf("類型（1 收入、0 支出，空白＝%s）：",
               default_type == TYPE_INCOME ? "收入" : "支出");
        if (ui_read_line(NULL, line, sizeof(line)) != 0) {
            return -1;
        }
        if (line[0] == '\0') {
            rec->type = default_type;
            break;
        }
        if (strcmp(line, "1") == 0) {
            rec->type = TYPE_INCOME;
            break;
        }
        if (strcmp(line, "0") == 0) {
            rec->type = TYPE_EXPENSE;
            break;
        }
        printf("輸入無效，請輸入 1（收入）或 0（支出）。\n");
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }

    /* 分類：快速選單（目前分類清單、0 自訂） */
    if (ui_pick_category(g_cat_ptrs, g_category_count,
                         rec->category, sizeof(rec->category)) != 0) {
        return -1;
    }

    /* 付款方式：1 現金、2 銀行、3 信用卡；空白取預設（修改時為原值） */
    {
        char def_payment[16];
        if (base != NULL && base->payment[0] != '\0') {
            snprintf(def_payment, sizeof(def_payment), "%s", base->payment);
        } else {
            snprintf(def_payment, sizeof(def_payment), "%s", "現金");
        }
        if (ui_pick_payment(rec->payment, sizeof(rec->payment),
                            def_payment) != 0) {
            return -1;
        }
    }

    /* 金額：必須大於 0；空白取預設（修改時為原金額） */
    for (;;) {
        char line[64];
        char *end = NULL;
        double value;
        if (ui_read_line("金額：", line, sizeof(line)) != 0) {
            return -1;
        }
        if (line[0] == '\0') {
            if (default_amount > 0.0) {
                rec->amount = default_amount;
                break;
            }
            printf("金額不可空白，請輸入大於 0 的數字。\n");
            continue;
        }
        errno = 0;
        value = strtod(line, &end);
        if (errno == 0 && end != line && *end == '\0' && value > 0.0) {
            rec->amount = value;
            break;
        }
        printf("金額必須為大於 0 的數字。\n");
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }

    /* 備註：選填 */
    if (ui_read_line("備註（可空白）：", rec->note, sizeof(rec->note)) != 0) {
        return -1;
    }

    /* 幣別：CLI 暫不提供選擇，沿用原值（修改時）或預設 TWD */
    if (base != NULL && base->currency[0] != '\0') {
        snprintf(rec->currency, sizeof(rec->currency), "%s", base->currency);
    } else {
        snprintf(rec->currency, sizeof(rec->currency), "%s", "TWD");
    }
    return 0;
}

/* 選單 1：新增帳目——先試 AI 自然語言解析，失敗退回手動輸入；入帳前預覽確認。 */
static void handle_add(Ledger *ledger)
{
    char text[512];
    ParsedRecord parsed;
    Record rec;
    int ok;

    printf("\n-- 新增帳目 --\n");
    printf("可直接輸入自然語言（例：今天午餐花 120 元）。\n");
    if (ui_read_line("請輸入記帳內容（直接按 Enter 改手動輸入）：",
                     text, sizeof(text)) != 0) {
        return;
    }

    memset(&rec, 0, sizeof(rec));
    rec.id = next_id(ledger);

    if (text[0] != '\0' && ai_parse_natural_language(text, &parsed) == 0) {
        snprintf(rec.date, sizeof(rec.date), "%s", parsed.date);
        rec.type = parsed.type;
        snprintf(rec.category, sizeof(rec.category), "%s", parsed.category);
        rec.amount = parsed.amount;
        snprintf(rec.note, sizeof(rec.note), "%s", parsed.note);
        /* AI 解析不含付款方式與幣別，預設「現金」「TWD」（可於預覽後修改帳目調整） */
        snprintf(rec.payment, sizeof(rec.payment), "%s", "現金");
        snprintf(rec.currency, sizeof(rec.currency), "%s", "TWD");
        printf("AI 解析成功，已代入以下帳目。\n");
    } else {
        if (text[0] != '\0') {
            printf("改用手動輸入。\n");
        }
        if (manual_input_record(&rec, NULL) != 0) {
            return;
        }
    }

    ui_print_record_preview(rec.date, rec.type, rec.category,
                            rec.amount, rec.note, rec.payment);
    ok = ui_confirm("確認新增這筆帳目？", 1);
    if (ok < 0) {
        return; /* 輸入結束 */
    }
    if (ok == 0) {
        printf("已取消新增。\n");
        return;
    }

    if (ledger_add(ledger, &rec) != 0) {
        printf("新增失敗（記憶體配置失敗或 ID 重複）。\n");
        return;
    }
    printf("已新增：ID=%d 的帳目。\n", rec.id);
}

/* ---------------------------------------------------------------------- */
/* 查詢、修改、刪除                                                        */
/* ---------------------------------------------------------------------- */

/* 選單 2：查詢帳目——依關鍵字比對分類、備註、日期。 */
static void handle_search(const Ledger *ledger)
{
    char keyword[64];
    Record *results;
    Ledger view;
    size_t found;

    if (ledger->count == 0) {
        printf("目前沒有帳目紀錄。\n");
        return;
    }

    if (ui_read_line("請輸入查詢關鍵字（空白＝顯示全部）：",
                     keyword, sizeof(keyword)) != 0) {
        return;
    }

    results = malloc(ledger->count * sizeof(*results));
    if (results == NULL) {
        printf("記憶體配置失敗。\n");
        return;
    }

    found = ledger_search(ledger, keyword, results, ledger->count);
    if (found == 0) {
        printf("找不到符合「%s」的帳目。\n", keyword);
        free(results);
        return;
    }

    printf("找到 %zu 筆符合的帳目：\n", found);
    view.items = results;
    view.count = found;
    view.capacity = ledger->count;
    ui_print_records(&view);
    free(results);
}

/* 選單 3：修改帳目——先顯示原紀錄，各欄位以原值為預設（流水號保留）。 */
static void handle_update(Ledger *ledger)
{
    int id;
    const Record *old;
    Record updated;
    int ok;

    if (ui_read_int("請輸入要修改的帳目 ID：", &id) != 0) {
        return;
    }

    old = ledger_find_by_id(ledger, id);
    if (old == NULL) {
        printf("找不到 ID %d 的帳目。\n", id);
        return;
    }

    ui_print_record_preview(old->date, old->type, old->category,
                            old->amount, old->note, old->payment);

    memset(&updated, 0, sizeof(updated));
    updated.id = id;
    snprintf(updated.photo, sizeof(updated.photo), "%s", old->photo); /* 保留既有照片 */
    if (manual_input_record(&updated, old) != 0) {
        return;
    }

    ui_print_record_preview(updated.date, updated.type, updated.category,
                            updated.amount, updated.note, updated.payment);
    ok = ui_confirm("確認套用修改？", 1);
    if (ok < 0) {
        return; /* 輸入結束 */
    }
    if (ok == 0) {
        printf("已取消修改。\n");
        return;
    }

    if (ledger_update_by_id(ledger, id, &updated) != 0) {
        printf("修改失敗。\n");
        return;
    }
    printf("修改完成。\n");
}

/* 選單 4：刪除帳目——先顯示該筆預覽，刪除前需確認（預設不刪除）。 */
static void handle_delete(Ledger *ledger)
{
    int id;
    const Record *r;

    if (ui_read_int("請輸入要刪除的帳目 ID：", &id) != 0) {
        return;
    }
    r = ledger_find_by_id(ledger, id);
    if (r == NULL) {
        printf("找不到 ID %d 的帳目。\n", id);
        return;
    }

    ui_print_record_preview(r->date, r->type, r->category,
                            r->amount, r->note, r->payment);
    if (ui_confirm("確定要刪除這筆帳目？", 0) != 1) {
        printf("已取消刪除。\n");
        return;
    }

    if (ledger_delete_by_id(ledger, id) != 0) {
        printf("刪除失敗。\n");
        return;
    }
    printf("已刪除 ID %d 的帳目。\n", id);
}

/* ---------------------------------------------------------------------- */
/* 報表：瀏覽、長條圖、AI 健檢                                            */
/* ---------------------------------------------------------------------- */

/* 選單 5：瀏覽所有帳目——可選擇是否依金額或日期排序。 */
static void handle_browse(Ledger *ledger)
{
    int sort_choice;

    if (ledger->count == 0) {
        ui_print_records(ledger);
        return;
    }

    printf("\n排序方式：0 不排序、1 依金額、2 依日期\n");
    if (ui_read_int("請選擇：", &sort_choice) != 0) {
        return;
    }

    if (sort_choice == 1 || sort_choice == 2) {
        int descending;
        if (ui_read_int("排序方向（0 由小到大、1 由大到小）：", &descending) != 0) {
            return;
        }
        if (sort_choice == 1) {
            ledger_sort_by_amount(ledger, descending);
        } else {
            ledger_sort_by_date(ledger, descending);
        }
    }

    ui_print_records(ledger);
}

/* 選單 6：消費長條圖——先輸入本月預算（直接按 Enter 或 0 代表不設定）。 */
static void handle_chart(const Ledger *ledger)
{
    double budget = 0.0;

    for (;;) {
        double value;
        if (ui_read_double_default("請輸入本月預算（直接按 Enter 不設定）：",
                                   0.0, &value) != 0) {
            return;
        }
        if (value >= 0.0) {
            budget = value;
            break;
        }
        printf("預算不可為負數。\n");
    }

    ui_print_category_chart(ledger, budget);
}

/* 選單 7：AI 財務健檢——AI 離線時改以在地端摘要收支。 */
static void handle_advice(const Ledger *ledger)
{
    char advice[AI_ADVICE_BUF_SIZE];
    double total_income = 0.0;
    double total_expense = 0.0;
    size_t i;

    if (ai_financial_advice(ledger, advice, sizeof(advice)) == 0) {
        ui_print_advice(advice);
        return;
    }

    /* 離線 fallback：在地端彙整收入、支出與結餘（失敗原因已由 ai_bridge 印出）。 */
    for (i = 0; i < ledger->count; i++) {
        if (ledger->items[i].type == TYPE_INCOME) {
            total_income += ledger->items[i].amount;
        } else {
            total_expense += ledger->items[i].amount;
        }
    }

    if (ledger->count == 0) {
        snprintf(advice, sizeof(advice), "尚無帳目紀錄，開始記帳後即可分析。");
    } else if (total_expense > total_income) {
        snprintf(advice, sizeof(advice),
                 "總收入 %.2f、總支出 %.2f、結餘 %.2f。支出高於收入，請檢視是否有非必要開銷。",
                 total_income, total_expense, total_income - total_expense);
    } else {
        snprintf(advice, sizeof(advice),
                 "總收入 %.2f、總支出 %.2f、結餘 %.2f。收入高於支出，請持續保持良好紀錄。",
                 total_income, total_expense, total_income - total_expense);
    }
    ui_print_advice(advice);
}

/* ---------------------------------------------------------------------- */
/* 月度統計、報表匯出、分類管理                                            */
/* ---------------------------------------------------------------------- */

/* 選單 8：月度統計——依月份彙整收入與支出。 */
static void handle_monthly_stats(const Ledger *ledger)
{
    MonthlyStat *stats;
    size_t count;

    if (ledger->count == 0) {
        printf("目前沒有帳目紀錄，無法彙整月度統計。\n");
        return;
    }

    /* 月份數最多不會超過帳目筆數，以此為輸出緩衝上限 */
    stats = malloc(ledger->count * sizeof(*stats));
    if (stats == NULL) {
        printf("記憶體配置失敗。\n");
        return;
    }

    count = ledger_monthly_stats(ledger, stats, ledger->count);
    ui_print_monthly_stats(stats, count);
    free(stats);
}

/* 選單 9：匯出報表——寫入文字檔（空白輸入取預設路徑）。 */
static void handle_export_report(const Ledger *ledger)
{
    char path[160];

    printf("\n-- 匯出報表 --\n");
    printf("報表內容：總覽、月度統計、分類支出與全部帳目明細。\n");
    if (ui_read_line("匯出路徑（直接按 Enter 取預設 data/report.txt）：",
                     path, sizeof(path)) != 0) {
        return;
    }
    if (path[0] == '\0') {
        snprintf(path, sizeof(path), "%s", DEFAULT_REPORT_TXT);
    }

    if (ledger_export_report(ledger, path) == 0) {
        printf("報表已匯出至 %s。\n", path);
    } else {
        printf("匯出失敗：無法寫入 %s。\n", path);
    }
}

/* 選單 10：分類管理——新增、刪除、重設預設；異動即時存回檔案。 */
static void handle_categories(const Ledger *ledger)
{
    for (;;) {
        int choice;

        printf("\n-- 分類管理 --\n");
        ui_print_categories(g_cat_ptrs, g_category_count);
        printf("  1) 新增分類  2) 刪除分類  3) 重設為預設  0) 返回\n");

        if (ui_read_int("請選擇：", &choice) != 0) {
            if (feof(stdin) || ferror(stdin)) {
                return;
            }
            printf("輸入無效，請重新選擇。\n");
            continue;
        }
        if (choice == 0) {
            return;
        }

        if (choice == 1) {
            char name[CATEGORY_NAME_LEN];
            size_t i;
            int duplicate = 0;

            if (ui_read_line("請輸入新分類名稱：", name,
                             sizeof(name)) != 0) {
                return;
            }
            if (name[0] == '\0') {
                printf("分類名稱不可空白。\n");
                continue;
            }
            if (g_category_count >= MAX_CATEGORIES) {
                printf("已達分類上限 %d 個，請先刪除再新增。\n",
                       MAX_CATEGORIES);
                continue;
            }
            for (i = 0; i < g_category_count; i++) {
                if (strcmp(g_categories[i], name) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (duplicate) {
                printf("分類「%s」已存在。\n", name);
                continue;
            }
            snprintf(g_categories[g_category_count], CATEGORY_NAME_LEN,
                     "%s", name);
            g_category_count++;
            categories_sync_ptrs();
            categories_save();
            printf("已新增分類「%s」。\n", name);
        } else if (choice == 2) {
            int idx;
            size_t used = 0;
            size_t i;

            if (ui_read_int("請輸入要刪除的分類編號：", &idx) != 0) {
                continue;
            }
            if (idx < 1 || (size_t)idx > g_category_count) {
                printf("編號無效，請輸入 1-%zu。\n", g_category_count);
                continue;
            }
            if (g_category_count <= 1) {
                printf("至少須保留一個分類，無法刪除。\n");
                continue;
            }

            /* 提醒：既有帳目仍保有原分類字串，不受刪除影響 */
            for (i = 0; i < ledger->count; i++) {
                if (strcmp(ledger->items[i].category,
                           g_categories[idx - 1]) == 0) {
                    used++;
                }
            }
            if (used > 0) {
                printf("注意：已有 %zu 筆帳目使用「%s」，\n",
                       used, g_categories[idx - 1]);
                printf("      刪除分類後這些帳目的分類名稱維持不變。\n");
            }

            /* 往前平移覆蓋欲刪除的分類 */
            memmove(&g_categories[idx - 1], &g_categories[idx],
                    (g_category_count - (size_t)idx) *
                    CATEGORY_NAME_LEN);
            g_category_count--;
            categories_sync_ptrs();
            categories_save();
            printf("已刪除分類。\n");
        } else if (choice == 3) {
            size_t i;
            size_t n = DEFAULT_CATEGORY_COUNT;

            if (ui_confirm("確定重設為預設分類？自訂分類將被清除。",
                           0) != 1) {
                continue;
            }
            if (n > MAX_CATEGORIES) {
                n = MAX_CATEGORIES;
            }
            for (i = 0; i < n; i++) {
                snprintf(g_categories[i], CATEGORY_NAME_LEN, "%s",
                         k_default_categories[i]);
            }
            g_category_count = n;
            categories_sync_ptrs();
            categories_save();
            printf("已重設為預設分類。\n");
        } else {
            printf("輸入無效，請重新選擇。\n");
        }
    }
}

/* 幣別選單：顯示編號＋代碼＋繁中名稱，回傳索引；非法輸入回傳 -1。 */
static int currency_pick(const char *prompt, int *out)
{
    int i;

    printf("\n支援幣別：\n");
    for (i = 0; i < CURRENCY_COUNT; i++) {
        printf("  %2d) %-4s %s\n", i + 1,
               CURRENCY_CODES[i], CURRENCY_NAMES[i]);
    }
    if (ui_read_int(prompt, out) != 0) {
        return -1;
    }
    if (*out < 1 || *out > CURRENCY_COUNT) {
        printf("無效編號，請輸入 1-%d。\n", CURRENCY_COUNT);
        return -1;
    }
    *out -= 1;
    return 0;
}

/* 選單 11：幣別換算——即時匯率（USD 基準），離線時退回本機快取。 */
static void handle_currency(void)
{
    RateTable tbl;
    double amount;
    int from = 0, to = 0;
    double result;

    printf("\n-- 幣別換算 --\n");
    if (currency_load(&tbl) != 0) {
        printf("無法取得匯率（線上與本機快取皆失敗），請稍後再試。\n");
        return;
    }
    printf("匯率來源：%s\n",
           strcmp(tbl.source, "live") == 0 ? "線上即時" : "本機快取");
    printf("（1 美元 = %s %.4f / %s %.4f）\n",
           CURRENCY_CODES[0], tbl.rates[0],
           CURRENCY_CODES[1], tbl.rates[1]);

    if (ui_read_double("請輸入金額：", &amount) != 0) {
        return;
    }
    if (amount <= 0.0) {
        printf("金額必須為正數。\n");
        return;
    }
    if (currency_pick("請選擇來源幣別：", &from) != 0) {
        return;
    }
    if (currency_pick("請選擇目標幣別：", &to) != 0) {
        return;
    }

    if (currency_convert(&tbl, amount, CURRENCY_CODES[from],
                         CURRENCY_CODES[to], &result) != 0) {
        printf("此幣別匯率暫不可用，請稍後再試。\n");
        return;
    }

    printf("\n%.2f %s（%s）＝ %.2f %s（%s）\n",
           amount, CURRENCY_NAMES[from], CURRENCY_CODES[from],
           result, CURRENCY_NAMES[to], CURRENCY_CODES[to]);
}

/* ---------------------------------------------------------------------- */
/* 決策轉盤（選單 12）：可自訂選項，核心隨機邏輯在 src/wheel.c            */
/* ---------------------------------------------------------------------- */

/* 將選項字串以 JSON 安全方式輸出（逸出雙引號、反斜線與控制字元）。 */
static void wheel_json_print_string(const char *s)
{
    const unsigned char *p;

    putchar('"');
    for (p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') {
            printf("\\%c", *p);
        } else if (*p < 0x20) {
            printf("\\u00%02x", *p);
        } else {
            putchar(*p);
        }
    }
    putchar('"');
}

/* 轉盤動畫：選項在單行內快速輪播後停在結果上。 */
static void wheel_animate(char options[][WHEEL_MAX_LEN], int count, int winner)
{
    int step;

    printf("\n");
    for (step = 0; step < 16; step++) {
        int idx = (winner + count - (16 - step)) % count;
        printf("\r  轉動中... %s        ", options[idx]);
        fflush(stdout);
        usleep(90000);   /* 90ms */
    }
    printf("\r  結果出爐！                                        \n");
}

/* 選單 12：決策轉盤——轉動、新增／刪除選項、重設預設。 */
static void handle_wheel(void)
{
    static char options[WHEEL_MAX_OPTIONS][WHEEL_MAX_LEN];
    int count = 0;
    int i;

    wheel_load(options, &count);

    for (;;) {
        int choice;

        printf("\n-- 決策轉盤 --\n");
        if (count == 0) {
            printf("（目前沒有選項）\n");
        } else {
            for (i = 0; i < count; i++) {
                printf("  %2d) %s\n", i + 1, options[i]);
            }
        }
        printf("  1) 轉動  2) 新增選項  3) 刪除選項  4) 重設為預設  0) 返回\n");

        if (ui_read_int("請選擇：", &choice) != 0) {
            if (feof(stdin) || ferror(stdin)) {
                return;
            }
            printf("輸入無效，請重新選擇。\n");
            continue;
        }
        if (choice == 0) {
            return;
        }

        if (choice == 1) {
            int winner;

            if (count == 0) {
                printf("請先新增選項。\n");
                continue;
            }
            winner = wheel_spin(count);
            wheel_animate(options, count, winner);
            printf("  ★ %s ★\n", options[winner]);
        } else if (choice == 2) {
            char name[WHEEL_MAX_LEN];
            int duplicate = 0;

            if (ui_read_line("請輸入新選項：", name, sizeof(name)) != 0) {
                return;
            }
            if (name[0] == '\0') {
                printf("選項不可空白。\n");
                continue;
            }
            if (count >= WHEEL_MAX_OPTIONS) {
                printf("已達選項上限 %d 個，請先刪除再新增。\n",
                       WHEEL_MAX_OPTIONS);
                continue;
            }
            for (i = 0; i < count; i++) {
                if (strcmp(options[i], name) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (duplicate) {
                printf("選項「%s」已存在。\n", name);
                continue;
            }
            snprintf(options[count], WHEEL_MAX_LEN, "%s", name);
            count++;
            if (wheel_save(options, count) != 0) {
                printf("無法儲存選項（%s）。\n", "data/wheel_options.txt");
                count--;
                continue;
            }
            printf("已新增選項「%s」。\n", name);
        } else if (choice == 3) {
            int idx;

            if (count == 0) {
                printf("沒有可刪除的選項。\n");
                continue;
            }
            if (ui_read_int("請輸入要刪除的選項編號：", &idx) != 0) {
                continue;
            }
            if (idx < 1 || idx > count) {
                printf("無效編號，請輸入 1-%d。\n", count);
                continue;
            }
            printf("已刪除選項「%s」。\n", options[idx - 1]);
            for (i = idx - 1; i < count - 1; i++) {
                memcpy(options[i], options[i + 1], WHEEL_MAX_LEN);
            }
            count--;
            if (wheel_save(options, count) != 0) {
                printf("警告：選項已更新但無法寫入檔案。\n");
            }
        } else if (choice == 4) {
            for (i = 0; i < WHEEL_DEFAULT_COUNT; i++) {
                snprintf(options[i], WHEEL_MAX_LEN, "%s",
                         WHEEL_DEFAULTS[i]);
            }
            count = WHEEL_DEFAULT_COUNT;
            wheel_save(options, count);
            printf("已重設為預設選項。\n");
        } else {
            printf("無效選項，請重新輸入。\n");
        }
    }
}

/* ---------------------------------------------------------------------- */
/* 主程式                                                                  */
/* ---------------------------------------------------------------------- */

/* 依帳本名稱組出帳本檔案路徑：僅允許英數字、底線與連字號，最長 32 字元。
   成功回傳 0，名稱非法回傳 -1（避免路徑穿越與非法字元）。 */
static int build_ledger_path(const char *name, char *out, size_t size)
{
    size_t i;

    if (name == NULL || name[0] == '\0' || strlen(name) > 32) {
        return -1;
    }
    for (i = 0; name[i] != '\0'; i++) {
        unsigned char c = (unsigned char)name[i];
        if (isalnum(c) == 0 && c != '_' && c != '-') {
            return -1;
        }
    }
    snprintf(out, size, "data/%s.csv", name);
    return 0;
}

int main(int argc, char **argv)
{
    Ledger ledger;
    int running = 1;
    char csv_path[160];

    /* 非互動模式（供 Web 後端以 subprocess 呼叫）：
       ./smartledger convert <金額> <來源幣別> <目標幣別>
       成功輸出單行 JSON，失敗輸出 {"ok":false,...} 並以非零碼結束。
       ./smartledger rates → 輸出完整匯率表（USD 基準）。 */
    if (argc == 5 && strcmp(argv[1], "convert") == 0) {
        RateTable tbl;
        double amount, result;

        if (sscanf(argv[2], "%lf", &amount) != 1 || amount <= 0.0) {
            printf("{\"ok\":false,\"error\":\"invalid_amount\"}\n");
            return 1;
        }
        if (currency_load(&tbl) != 0) {
            printf("{\"ok\":false,\"error\":\"rates_unavailable\"}\n");
            return 1;
        }
        if (currency_convert(&tbl, amount, argv[3], argv[4],
                             &result) != 0) {
            printf("{\"ok\":false,\"error\":\"unsupported_currency\"}\n");
            return 1;
        }
        printf("{\"ok\":true,\"source\":\"%s\",\"amount\":%.2f,"
               "\"from\":\"%s\",\"to\":\"%s\",\"result\":%.2f}\n",
               tbl.source, amount, argv[3], argv[4], result);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "rates") == 0) {
        RateTable tbl;
        int i;

        if (currency_load(&tbl) != 0) {
            printf("{\"ok\":false,\"error\":\"rates_unavailable\"}\n");
            return 1;
        }
        printf("{\"ok\":true,\"source\":\"%s\",\"rates\":{", tbl.source);
        for (i = 0; i < CURRENCY_COUNT; i++) {
            printf("%s\"%s\":%.6f", i ? "," : "",
                   CURRENCY_CODES[i], tbl.rates[i]);
        }
        printf("}}\n");
        return 0;
    }
    /* 決策轉盤非互動模式（供 Web 後端以 subprocess 呼叫）：
       ./smartledger spin                → 使用已儲存／預設選項
       ./smartledger spin "A|B|C"       → 使用 '|' 分隔的自訂選項
       成功輸出 {"ok":true,"winner":"…","options":[…]}。 */
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "spin") == 0) {
        char options[WHEEL_MAX_OPTIONS][WHEEL_MAX_LEN];
        int count = 0;
        int winner;
        int i;

        if (argc == 3) {
            count = wheel_parse_inline(argv[2], options,
                                       WHEEL_MAX_OPTIONS);
        }
        if (count == 0) {
            wheel_load(options, &count);   /* 未給選項：改用已儲存／預設 */
        }
        if (count == 0) {
            printf("{\"ok\":false,\"error\":\"no_options\"}\n");
            return 1;
        }
        winner = wheel_spin(count);
        printf("{\"ok\":true,\"winner\":");
        wheel_json_print_string(options[winner]);
        printf(",\"options\":[");
        for (i = 0; i < count; i++) {
            printf("%s", i ? "," : "");
            wheel_json_print_string(options[i]);
        }
        printf("]}\n");
        return 0;
    }
    /* 儲存轉盤選項：./smartledger save_options "A|B|C" */
    if (argc == 3 && strcmp(argv[1], "save_options") == 0) {
        char options[WHEEL_MAX_OPTIONS][WHEEL_MAX_LEN];
        int count = wheel_parse_inline(argv[2], options, WHEEL_MAX_OPTIONS);

        if (count == 0) {
            printf("{\"ok\":false,\"error\":\"no_options\"}\n");
            return 1;
        }
        if (wheel_save(options, count) != 0) {
            printf("{\"ok\":false,\"error\":\"write_failed\"}\n");
            return 1;
        }
        printf("{\"ok\":true,\"count\":%d}\n", count);
        return 0;
    }

    /* 多帳本支援：./smartledger [帳本名稱] → data/<帳本名稱>.csv；
       未帶參數時使用預設的 data/records.csv。 */
    if (argc > 1) {
        if (build_ledger_path(argv[1], csv_path, sizeof(csv_path)) != 0) {
            fprintf(stderr,
                    "帳本名稱「%s」非法：僅限英數字、底線與連字號，"
                    "最長 32 字元。\n", argv[1]);
            return 1;
        }
    } else {
        snprintf(csv_path, sizeof(csv_path), "%s", RECORDS_CSV);
    }

    ledger_init(&ledger);
    categories_load();

    /* 開機載入帳本檔案；預設帳本首次不存在時以 sample.csv 種子，
       命名帳本則直接以空帳本啟動。 */
    if (ledger_load_csv(&ledger, csv_path) != 0) {
        if (strcmp(csv_path, RECORDS_CSV) == 0) {
            if (ledger_load_csv(&ledger, SAMPLE_CSV) != 0) {
                printf("警告：無法讀取資料檔，以空帳本啟動。\n");
            }
            /* 種子載入成功時由儀表板呈現，不額外印過渡訊息 */
        } else {
            printf("帳本「%s」尚不存在，以新帳本啟動。\n", csv_path);
        }
    }

    ui_print_banner();
    printf("目前帳本：%s\n", csv_path);
    ui_print_dashboard(&ledger);

    while (running) {
        int choice = 0;

        ui_print_menu();
        if (ui_read_int("請選擇操作：", &choice) != 0) {
            if (feof(stdin) || ferror(stdin)) {
                break; /* 輸入結束（EOF）：正常離開 */
            }
            printf("無效選項，請重新輸入。\n");
            continue;
        }

        switch (choice) {
        case 0:
            running = 0;
            break;
        case 1:
            handle_add(&ledger);
            break;
        case 2:
            handle_search(&ledger);
            break;
        case 3:
            handle_update(&ledger);
            break;
        case 4:
            handle_delete(&ledger);
            break;
        case 5:
            handle_browse(&ledger);
            break;
        case 6:
            handle_chart(&ledger);
            break;
        case 7:
            handle_advice(&ledger);
            break;
        case 8:
            handle_monthly_stats(&ledger);
            break;
        case 9:
            handle_export_report(&ledger);
            break;
        case 10:
            handle_categories(&ledger);
            break;
        case 11:
            handle_currency();
            break;
        case 12:
            handle_wheel();
            break;
        default:
            printf("無效選項，請重新輸入。\n");
            break;
        }

        /* 異動後重新整理總覽，確保畫面數據為最新 */
        if (choice != 0) {
            ui_print_dashboard(&ledger);
        }
    }

    /* 結束時存回帳本檔案並釋放資源。 */
    if (ledger_save_csv(&ledger, csv_path) != 0) {
        fprintf(stderr, "無法儲存 %s。\n", csv_path);
    }
    ledger_free(&ledger);
    printf("\n資料已儲存至 %s，再見！\n", csv_path);
    return 0;
}