/*
 * SmartLedger-C 主程式：狀態機迴圈。
 * 串接三大模組：ledger（帳務核心與 CSV）、ai_bridge（本地 AI）、ui（終端機介面）。
 * 所有輸入一律經由 ui 的安全讀取函式（fgets＋strtol/strtod），避免裸 scanf。
 */
#include "ledger.h"
#include "ui.h"
#include "ai_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>

/* AI 財務健檢文字緩衝區大小 */
#define AI_ADVICE_BUF_SIZE 1024

/* 資料檔案路徑 */
#define RECORDS_CSV "data/records.csv"
#define SAMPLE_CSV  "data/sample.csv"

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

    /* 分類：快速選單（1-8 常見分類、0 自訂） */
    if (ui_pick_category(rec->category, sizeof(rec->category)) != 0) {
        return -1;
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
                            rec.amount, rec.note);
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
                            old->amount, old->note);

    memset(&updated, 0, sizeof(updated));
    updated.id = id;
    if (manual_input_record(&updated, old) != 0) {
        return;
    }

    ui_print_record_preview(updated.date, updated.type, updated.category,
                            updated.amount, updated.note);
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
                            r->amount, r->note);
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
/* 主程式                                                                  */
/* ---------------------------------------------------------------------- */

int main(void)
{
    Ledger ledger;
    int running = 1;

    ledger_init(&ledger);

    /* 開機載入 records.csv；首次不存在時以 sample.csv 種子。 */
    if (ledger_load_csv(&ledger, RECORDS_CSV) != 0) {
        if (ledger_load_csv(&ledger, SAMPLE_CSV) != 0) {
            printf("警告：無法讀取資料檔，以空帳本啟動。\n");
        }
        /* 種子載入成功時由儀表板呈現，不額外印過渡訊息 */
    }

    ui_print_banner();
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
        default:
            printf("無效選項，請重新輸入。\n");
            break;
        }

        /* 異動後重新整理總覽，確保畫面數據為最新 */
        if (choice != 0) {
            ui_print_dashboard(&ledger);
        }
    }

    /* 結束時存回 records.csv 並釋放資源。 */
    if (ledger_save_csv(&ledger, RECORDS_CSV) != 0) {
        fprintf(stderr, "無法儲存 %s。\n", RECORDS_CSV);
    }
    ledger_free(&ledger);
    printf("\n資料已儲存至 %s，再見！\n", RECORDS_CSV);
    return 0;
}