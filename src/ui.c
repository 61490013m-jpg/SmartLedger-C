/* 嚴格 -std=c11 下 glibc 預設隱藏 POSIX 宣告（本檔 isatty/STDOUT_FILENO 依賴之），
   須於任何系統標頭前定義 _DEFAULT_SOURCE 以取得其原型，否則 -Werror 失敗。 */
#define _DEFAULT_SOURCE
#include "ui.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h> /* isatty */

/* ====================================================================== */
/* 色彩控制：僅當 stdout 是終端機時才輸出 ANSI 色彩；                     */
/* 設定 NO_COLOR 環境變數可強制關閉（相容管線輸入與自動測試）。            */
/* ====================================================================== */

#define UI_COLOR_RED    "\033[31m"
#define UI_COLOR_GREEN  "\033[32m"
#define UI_COLOR_YELLOW "\033[33m"
#define UI_COLOR_CYAN   "\033[36m"
#define UI_COLOR_BOLD   "\033[1m"
#define UI_COLOR_DIM    "\033[2m"
#define UI_COLOR_RESET  "\033[0m"

static int ui_color_cache = -1;

static int ui_color_on(void)
{
    if (ui_color_cache < 0) {
        ui_color_cache = (isatty(STDOUT_FILENO) != 0 &&
                          getenv("NO_COLOR") == NULL) ? 1 : 0;
    }
    return ui_color_cache;
}

/* 色彩開啟時傳回 ANSI 代碼，否則傳回空字串 */
static const char *ui_c(const char *code)
{
    return ui_color_on() ? code : "";
}

/* ====================================================================== */
/* UTF-8 顯示寬度：CJK 等全形字計 2 欄、組合字計 0 欄，                    */
/* 讓含中文的表格與圖表也能正確對齊。                                      */
/* ====================================================================== */

static int utf8_seq_len(unsigned char b)
{
    if (b < 0x80) {
        return 1;
    }
    if ((b & 0xE0) == 0xC0) {
        return 2;
    }
    if ((b & 0xF0) == 0xE0) {
        return 3;
    }
    if ((b & 0xF8) == 0xF0) {
        return 4;
    }
    return 0; /* 非法起始位元組 */
}

/* 解碼 s[i] 起始的 UTF-8 字元，回傳碼位並輸出 Consumed 位元組數 */
static unsigned long utf8_decode(const char *s, size_t i, int *len_out)
{
    const unsigned char *p = (const unsigned char *)s + i;
    int len = utf8_seq_len(p[0]);
    unsigned long cp;
    int k;

    *len_out = len;
    if (len == 0) {
        return 0xFFFD; /* 非法位元組以取代字元呈現 */
    }
    switch (len) {
    case 1:  cp = p[0] & 0x7Fu;       break;
    case 2:  cp = p[0] & 0x1Fu;       break;
    case 3:  cp = p[0] & 0x0Fu;       break;
    default: cp = p[0] & 0x07u;       break;
    }
    for (k = 1; k < len; k++) {
        if ((p[k] & 0xC0) != 0x80) {
            return 0xFFFD;
        }
        cp = (cp << 6) | (p[k] & 0x3Fu);
    }
    return cp;
}

/* 單一碼位的Terminal 顯示寬度 */
static int cp_width(unsigned long cp)
{
    if (cp == 0) {
        return 0;
    }
    /* 組合符號（如發音符號）：不占欄位 */
    if (cp >= 0x0300 && cp <= 0x036F) {
        return 0;
    }
    /* 常見全形／CJK 範圍：占 2 欄 */
    if ((cp >= 0x1100 && cp <= 0x115F) ||
        (cp >= 0x2E80 && cp <= 0x303E) ||
        (cp >= 0x3041 && cp <= 0x33FF) ||
        (cp >= 0x3400 && cp <= 0x4DBF) ||
        (cp >= 0x4E00 && cp <= 0x9FFF) ||
        (cp >= 0xA000 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F300 && cp <= 0x1F64F) ||
        (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

size_t ui_display_width(const char *s)
{
    size_t i = 0;
    size_t width = 0;
    int len;

    if (s == NULL) {
        return 0;
    }
    while (s[i] != '\0') {
        unsigned long cp = utf8_decode(s, i, &len);
        if (len <= 0) {
            /* 非法起始位元組：跳過一個位元組續解析 */
            i += 1;
            continue;
        }
        width += (size_t)cp_width(cp);
        i += (size_t)len;
    }
    return width;
}

/* ---------- 對齊與截斷小工具 ---------- */

/* 輸出字串並 right-pad 至指定顯示寬度 */
static void ui_pad_right(const char *s, size_t field)
{
    size_t w = ui_display_width(s);
    fputs(s, stdout);
    while (w < field) {
        putchar(' ');
        w++;
    }
}

/* 輸出字串並 left-pad 至指定顯示寬度 */
static void ui_pad_left(const char *s, size_t field)
{
    size_t w = ui_display_width(s);
    size_t i;
    for (i = w; i < field; i++) {
        putchar(' ');
    }
    fputs(s, stdout);
}

/* 依顯示寬度截斷輸出；超長時以「…」收尾 */
static void ui_print_clip(const char *s, size_t maxw)
{
    size_t i = 0;
    size_t used = 0;
    int len;

    if (maxw == 0) {
        return;
    }
    while (s[i] != '\0') {
        unsigned long cp = utf8_decode(s, i, &len);
        size_t cw;
        if (len <= 0) {
            /* 非法起始位元組：跳過一個位元組續解析 */
            i += 1;
            continue;
        }
        cw = (size_t)cp_width(cp);
        if (used + cw > maxw) {
            break;
        }
        fwrite(s + i, 1, (size_t)len, stdout);
        used += cw;
        i += (size_t)len;
    }
    if (s[i] != '\0' && maxw >= 1) {
        fputs("...", stdout);
    }
}

/* ---------- 金額格式化：千分位 + 兩位小數（例：30,000.00） ---------- */

/* 將金額格式化（含千分位）寫入 out；供直接輸出與表格對齊共用 */
static void ui_format_amount(double value, char *out, size_t size)
{
    char buf[80];
    size_t len, i, o = 0, digits, start;
    const char *frac;

    snprintf(buf, sizeof(buf), "%.2f", value);
    frac = strchr(buf, '.');
    if (frac == NULL || strlen(buf) + 1 > size) {
        snprintf(out, size, "%s", buf); /* 超長數字：直接原樣輸出 */
        return;
    }
    len = (size_t)(frac - buf); /* 整數部分長度（含可能的負號） */
    start = (buf[0] == '-') ? 1 : 0;
    digits = len - start;

    if (start != 0) {
        out[o++] = '-';
    }
    /* 由左而右輸出整數部分，每 3 位（自右向左數）插入千分位逗號 */
    for (i = 0; i < digits; i++) {
        out[o++] = buf[start + i];
        if ((digits - 1 - i) % 3 == 0 && i + 1 < digits) {
            out[o++] = ',';
        }
    }
    memcpy(out + o, frac, strlen(frac) + 1); /* 小數點與小數部分 */
}

static void ui_print_amount(double value)
{
    char out[96];
    ui_format_amount(value, out, sizeof(out));
    fputs(out, stdout);
}

/* ====================================================================== */
/* 安全輸入函式                                                            */
/* ====================================================================== */

static void trim_newline(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
}

/*
 * 輸入超過緩衝區容量時，fgets 只讀到 size-1 個字元，
 * 剩餘字元會殘留在 stdin 污染下一次讀取。
 * 此函式把殘留字元全部排掉（直到換行或 EOF），確保每次輸入乾淨。
 */
static void drain_stdin_line(void)
{
    int c;
    do {
        c = getchar();
    } while (c != '\n' && c != EOF);
}

int ui_read_line(const char *prompt, char *buffer, size_t size)
{
    if (buffer == NULL || size == 0) {
        return -1;
    }

    if (prompt != NULL) {
        printf("%s", prompt);
        fflush(stdout);
    }

    if (fgets(buffer, (int)size, stdin) == NULL) {
        return -1;
    }

    /* 若最後一個字元不是換行，代表輸入超過緩衝區容量，排掉殘留字元 */
    {
        size_t len = strlen(buffer);
        if (len > 0 && buffer[len - 1] != '\n') {
            drain_stdin_line();
        }
    }

    trim_newline(buffer);
    return 0;
}

int ui_read_int(const char *prompt, int *out)
{
    char buffer[64];
    char *end = NULL;
    long value;

    if (out == NULL || ui_read_line(prompt, buffer, sizeof(buffer)) != 0) {
        return -1;
    }

    /* strtol 解析後若仍有殘留字元（尾端垃圾輸入），一律拒絕 */
    errno = 0;
    value = strtol(buffer, &end, 10);
    if (errno != 0 || end == buffer || *end != '\0' ||
        value < INT_MIN || value > INT_MAX) {
        return -1;
    }

    *out = (int)value;
    return 0;
}

int ui_read_double(const char *prompt, double *out)
{
    char buffer[64];
    char *end = NULL;
    double value;

    if (out == NULL || ui_read_line(prompt, buffer, sizeof(buffer)) != 0) {
        return -1;
    }

    /* strtod 解析後若仍有殘留字元（尾端垃圾輸入），一律拒絕 */
    errno = 0;
    value = strtod(buffer, &end);
    if (errno != 0 || end == buffer || *end != '\0') {
        return -1;
    }

    *out = value;
    return 0;
}

/* 含預設值的整數讀取：空白輸入直接採用 fallback */
int ui_read_int_default(const char *prompt, int fallback, int *out)
{
    char buffer[64];

    if (out == NULL) {
        return -1;
    }
    for (;;) {
        if (ui_read_line(prompt, buffer, sizeof(buffer)) != 0) {
            return -1;
        }
        if (buffer[0] == '\0') {
            *out = fallback;
            return 0;
        }
        {
            char *end = NULL;
            long value;
            errno = 0;
            value = strtol(buffer, &end, 10);
            if (errno == 0 && end != buffer && *end == '\0' &&
                value >= INT_MIN && value <= INT_MAX) {
                *out = (int)value;
                return 0;
            }
        }
        printf("%s輸入無效，請重新輸入（空白＝使用預設值）。%s\n",
               ui_c(UI_COLOR_YELLOW), ui_c(UI_COLOR_RESET));
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }
}

/* 含預設值的浮點數讀取：空白輸入直接採用 fallback */
int ui_read_double_default(const char *prompt, double fallback, double *out)
{
    char buffer[64];

    if (out == NULL) {
        return -1;
    }
    for (;;) {
        if (ui_read_line(prompt, buffer, sizeof(buffer)) != 0) {
            return -1;
        }
        if (buffer[0] == '\0') {
            *out = fallback;
            return 0;
        }
        {
            char *end = NULL;
            double value;
            errno = 0;
            value = strtod(buffer, &end);
            if (errno == 0 && end != buffer && *end == '\0') {
                *out = value;
                return 0;
            }
        }
        printf("%s輸入無效，請重新輸入（空白＝使用預設值）。%s\n",
               ui_c(UI_COLOR_YELLOW), ui_c(UI_COLOR_RESET));
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }
}

/* yes/no 確認：空白輸入以 default_yes 為準 */
int ui_confirm(const char *prompt, int default_yes)
{
    char buffer[8];
    const char *hint = default_yes ? "(Y/n)" : "(y/N)";

    for (;;) {
        char q[256];
        snprintf(q, sizeof(q), "%s %s：", prompt, hint);
        if (ui_read_line(q, buffer, sizeof(buffer)) != 0) {
            return -1;
        }
        if (buffer[0] == '\0') {
            return default_yes;
        }
        if (buffer[0] == 'y' || buffer[0] == 'Y') {
            return 1;
        }
        if (buffer[0] == 'n' || buffer[0] == 'N') {
            return 0;
        }
        printf("%s請輸入 y 或 n（空白＝預設）。%s\n",
               ui_c(UI_COLOR_YELLOW), ui_c(UI_COLOR_RESET));
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }
}

/* ====================================================================== */
/* 顯示層：橫幅、儀表板、選單                                              */
/* ====================================================================== */

void ui_print_banner(void)
{
    const char *cyan = ui_c(UI_COLOR_CYAN);
    const char *dim = ui_c(UI_COLOR_DIM);
    const char *reset = ui_c(UI_COLOR_RESET);

    printf("\n%s============================================================%s\n",
           cyan, reset);
    printf("%s        SmartLedger-C  智慧終端機記帳本%s\n", cyan, reset);
    printf("%s   自然語言記帳・AI 財務健檢・分類消費圖表%s\n", dim, reset);
    printf("%s============================================================%s\n",
           cyan, reset);
}

void ui_print_dashboard(const Ledger *ledger)
{
    double income = 0.0;
    double expense = 0.0;
    size_t i;
    size_t top_idx = (size_t)-1;
    double top_total = 0.0;
    const char *green = ui_c(UI_COLOR_GREEN);
    const char *red = ui_c(UI_COLOR_RED);
    const char *reset = ui_c(UI_COLOR_RESET);

    if (ledger == NULL) {
        return;
    }

    for (i = 0; i < ledger->count; i++) {
        if (ledger->items[i].type == TYPE_INCOME) {
            income += ledger->items[i].amount;
        } else {
            expense += ledger->items[i].amount;
        }
    }

    /* 找出支出金額最大的分類（帳本規模小，O(n^2) 可接受） */
    for (i = 0; i < ledger->count; i++) {
        double sum = 0.0;
        size_t j;
        if (ledger->items[i].type != TYPE_EXPENSE) {
            continue;
        }
        for (j = 0; j < ledger->count; j++) {
            if (ledger->items[j].type == TYPE_EXPENSE &&
                strcmp(ledger->items[j].category,
                       ledger->items[i].category) == 0) {
                sum += ledger->items[j].amount;
            }
        }
        if (sum > top_total) {
            top_total = sum;
            top_idx = i;
        }
    }

    printf("%s── 帳本總覽 ──────────────────────────────────────%s\n",
           ui_c(UI_COLOR_DIM), reset);
    printf("  筆數：%zu 筆", ledger->count);
    printf("  收入：");
    printf("%s", green);
    ui_print_amount(income);
    printf("%s", reset);
    printf("  支出：");
    printf("%s", red);
    ui_print_amount(expense);
    printf("%s", reset);
    printf("  結餘：");
    ui_print_amount(income - expense);
    printf("\n");

    if (ledger->count == 0) {
        printf("  尚無紀錄，從「1 新增帳目」開始記帳吧！\n");
    } else if (top_idx != (size_t)-1 && expense > 0.0) {
        printf("  最大支出分類：%s（%.2f，占支出 %.1f%%）\n",
               ledger->items[top_idx].category, top_total,
               top_total / expense * 100.0);
    }
}

void ui_print_menu(void)
{
    printf("\n%s── 主選單 ──────────────────────────────────────%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
    printf("  1) ");
    ui_pad_right("新增帳目", 14);
    printf(" 2) ");
    ui_pad_right("查詢帳目", 14);
    printf(" 3) ");
    ui_pad_right("修改帳目", 14);
    printf("\n");
    printf("  4) ");
    ui_pad_right("刪除帳目", 14);
    printf(" 5) ");
    ui_pad_right("瀏覽全部", 14);
    printf(" 6) ");
    ui_pad_right("消費圖表", 14);
    printf("\n");
    printf("  7) ");
    ui_pad_right("AI 財務健檢", 14);
    printf(" 8) ");
    ui_pad_right("月度統計", 14);
    printf(" 9) ");
    ui_pad_right("匯出報表", 14);
    printf("\n");
    printf("  10) ");
    ui_pad_right("分類管理", 14);
    printf("  11) ");
    ui_pad_right("幣別換算", 14);
    printf("  12) ");
    ui_pad_right("決策轉盤", 14);
    printf("\n");
    printf("  0) ");
    ui_pad_right("離開並儲存", 14);
    printf("\n");
}

/* ====================================================================== */
/* 分類快速選單與帳目表格                                                   */
/* ====================================================================== */

int ui_pick_category(const char *const *categories, size_t count,
                     char *out, size_t size)
{
    int choice;
    size_t i;

    if (out == NULL || size == 0) {
        return -1;
    }
    if (categories == NULL) {
        count = 0;
    }

    /* 每列顯示 4 個分類，編號 1..count；0 保留給自訂分類 */
    for (i = 0; i < count; i++) {
        printf(" %2zu) ", i + 1);
        ui_pad_right(categories[i], 10);
        if ((i + 1) % 4 == 0 || i + 1 == count) {
            printf("\n");
        }
    }
    printf("  0) 自訂分類\n");

    for (;;) {
        if (ui_read_int("  請選擇分類：", &choice) != 0) {
            if (feof(stdin) || ferror(stdin)) {
                return -1;
            }
            printf("%s  輸入無效，請重新選擇。%s\n",
                   ui_c(UI_COLOR_YELLOW), ui_c(UI_COLOR_RESET));
            continue;
        }
        if (choice >= 1 && (size_t)choice <= count) {
            snprintf(out, size, "%s", categories[choice - 1]);
            return 0;
        }
        if (choice == 0) {
            for (;;) {
                if (ui_read_line("  請輸入自訂分類：", out, size) != 0) {
                    return -1;
                }
                if (out[0] != '\0') {
                    return 0;
                }
                printf("  分類不可空白。\n");
                if (feof(stdin) || ferror(stdin)) {
                    return -1;
                }
            }
        }
        printf("%s  輸入無效，請選擇 0-%zu。%s\n",
               ui_c(UI_COLOR_YELLOW), count, ui_c(UI_COLOR_RESET));
    }
}

int ui_pick_payment(char *out, size_t size, const char *def)
{
    static const char *const k_payments[3] = {"現金", "銀行", "信用卡"};

    if (out == NULL || size == 0) {
        return -1;
    }

    printf("  1) 現金  2) 銀行  3) 信用卡（空白＝%s）\n", def);

    for (;;) {
        char line[32];
        if (ui_read_line("  請選擇付款方式：", line, sizeof(line)) != 0) {
            return -1;
        }
        if (line[0] == '\0') {
            snprintf(out, size, "%s", def);
            return 0;
        }
        /* 編號 1-3 或直接輸入名稱皆可 */
        if (strcmp(line, "1") == 0 || strcmp(line, k_payments[0]) == 0) {
            snprintf(out, size, "%s", k_payments[0]);
            return 0;
        }
        if (strcmp(line, "2") == 0 || strcmp(line, k_payments[1]) == 0) {
            snprintf(out, size, "%s", k_payments[1]);
            return 0;
        }
        if (strcmp(line, "3") == 0 || strcmp(line, k_payments[2]) == 0) {
            snprintf(out, size, "%s", k_payments[2]);
            return 0;
        }
        printf("%s  輸入無效，請輸入 1-3 或付款方式名稱。%s\n",
               ui_c(UI_COLOR_YELLOW), ui_c(UI_COLOR_RESET));
        if (feof(stdin) || ferror(stdin)) {
            return -1;
        }
    }
}

void ui_print_records(const Ledger *ledger)
{
    static const int rule_width = 85;
    size_t i;
    int k;

    if (ledger == NULL || ledger->count == 0) {
        printf("（目前沒有帳目紀錄）\n");
        return;
    }

    printf("%s", ui_c(UI_COLOR_DIM));
    printf("  ");
    printf("%5s ", "ID");
    ui_pad_right("日期", 11);
    ui_pad_right("類型", 5);
    ui_pad_right("分類", 17);
    ui_pad_left("金額", 12);
    printf("  ");
    ui_pad_right("付款方式", 8);
    printf("  備註\n");
    for (k = 0; k < rule_width; k++) {
        putchar('-');
    }
    printf("%s\n", ui_c(UI_COLOR_RESET));

    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        char amt[96];
        const char *col = (r->type == TYPE_INCOME)
                          ? UI_COLOR_GREEN : UI_COLOR_RED;

        ui_format_amount(r->amount, amt, sizeof(amt));

        printf("  ");
        printf("%5d ", r->id);
        printf("%-11s", r->date);
        ui_pad_right(r->type == TYPE_INCOME ? "收入" : "支出", 4);
        putchar(' ');
        ui_pad_right(r->category, 16);
        putchar(' ');
        printf("%s", ui_c(col));
        ui_pad_left(amt, 12);
        printf("%s", ui_c(UI_COLOR_RESET));
        printf("  ");
        ui_pad_right(r->payment[0] != '\0' ? r->payment : "現金", 8);
        printf("  ");
        ui_print_clip(r->note, 20);
        printf("\n");
    }

    printf("%s  共 %zu 筆%s\n", ui_c(UI_COLOR_DIM), ledger->count,
           ui_c(UI_COLOR_RESET));
}

/* ====================================================================== */
/* 消費長條圖（含預算超支警告）與 AI 健檢、單筆預覽                          */
/* ====================================================================== */

#define UI_CHART_MAX_CATS 64
#define UI_BAR_MAX_WIDTH 30

typedef struct {
    char name[32];
    double total;
} UiCatTotal;

void ui_print_category_chart(const Ledger *ledger, double budget)
{
    UiCatTotal cats[UI_CHART_MAX_CATS];
    size_t ncats = 0;
    double total_expense = 0.0;
    size_t i;
    size_t k;

    if (ledger == NULL) {
        return;
    }

    for (i = 0; i < ledger->count; i++) {
        if (ledger->items[i].type == TYPE_EXPENSE) {
            total_expense += ledger->items[i].amount;
        }
    }

    if (total_expense <= 0.0) {
        printf("（目前沒有支出紀錄，無法繪製圖表）\n");
        return;
    }

    /* 依分類彙整；分類數超過上限時併入「其他」，確保總和不變 */
    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        size_t j;
        if (r->type != TYPE_EXPENSE) {
            continue;
        }
        for (j = 0; j < ncats; j++) {
            if (strcmp(cats[j].name, r->category) == 0) {
                break;
            }
        }
        if (j < ncats) {
            cats[j].total += r->amount;
        } else if (ncats < UI_CHART_MAX_CATS) {
            snprintf(cats[ncats].name, sizeof(cats[ncats].name),
                     "%s", r->category);
            cats[ncats].total = r->amount;
            ncats++;
        } else {
            for (j = 0; j < ncats; j++) {
                if (strcmp(cats[j].name, "其他") == 0) {
                    break;
                }
            }
            if (j < ncats) {
                cats[j].total += r->amount;
            }
        }
    }

    /* 依金額由大到小排序（選擇排序，分類數少故可接受） */
    for (i = 0; i + 1 < ncats; i++) {
        size_t max_j = i;
        for (k = i + 1; k < ncats; k++) {
            if (cats[k].total > cats[max_j].total) {
                max_j = k;
            }
        }
        if (max_j != i) {
            UiCatTotal tmp = cats[i];
            cats[i] = cats[max_j];
            cats[max_j] = tmp;
        }
    }

    printf("%s── 各分類支出佔比 ──────────────────────────────%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
    for (k = 0; k < ncats; k++) {
        double pct = cats[k].total / total_expense * 100.0;
        int bar = (int)(pct / 100.0 * UI_BAR_MAX_WIDTH + 0.5);
        char amt[96];
        int t;

        if (bar < 1) {
            bar = 1; /* 有金額至少顯示 1 格，避免佔比過小時看不見 */
        }
        ui_format_amount(cats[k].total, amt, sizeof(amt));

        printf("  ");
        ui_pad_right(cats[k].name, 16);
        printf("%s", ui_c(UI_COLOR_CYAN));
        for (t = 0; t < bar; t++) {
            putchar('=');
        }
        printf("%s", ui_c(UI_COLOR_RESET));
        printf(" %5.1f%%  ", pct);
        ui_pad_left(amt, 12);
        printf("\n");
    }
    printf("  支出總計：");
    ui_print_amount(total_expense);
    printf("\n");

    if (budget > 0.0) {
        double usage = total_expense / budget * 100.0;
        const char *color = NULL;
        const char *level = NULL;

        if (usage >= 100.0) {
            color = UI_COLOR_RED;
            level = "已超支";
        } else if (usage >= 80.0) {
            color = UI_COLOR_YELLOW;
            level = "接近上限";
        }

        printf("  預算：");
        ui_print_amount(budget);
        printf("  使用率：");
        if (color != NULL) {
            printf("%s%.1f%%%s %s%s%s\n", ui_c(color), usage,
                   ui_c(UI_COLOR_RESET), ui_c(color), level,
                   ui_c(UI_COLOR_RESET));
        } else {
            printf("%.1f%%\n", usage);
        }
    }
}

void ui_print_advice(const char *advice)
{
    if (advice == NULL) {
        return;
    }
    printf("%s── AI 財務健檢 ─────────────────────────────────%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
    printf("%s\n", advice);
}

void ui_print_monthly_stats(const MonthlyStat *stats, size_t count)
{
    size_t i;

    if (stats == NULL || count == 0) {
        printf("（尚無資料可統計）\n");
        return;
    }

    printf("%s── 月度統計 ────────────────────────────────────%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
    printf("  ");
    ui_pad_right("月份", 10);
    ui_pad_left("收入", 14);
    ui_pad_left("支出", 14);
    ui_pad_left("結餘", 14);
    printf("\n");
    printf("%s  ", ui_c(UI_COLOR_DIM));
    ui_pad_right("----------", 10);
    ui_pad_left("--------------", 14);
    ui_pad_left("--------------", 14);
    ui_pad_left("--------------", 14);
    printf("%s\n", ui_c(UI_COLOR_RESET));

    for (i = 0; i < count; i++) {
        char income[96];
        char expense[96];
        char balance[96];

        ui_format_amount(stats[i].income, income, sizeof(income));
        ui_format_amount(stats[i].expense, expense, sizeof(expense));
        ui_format_amount(stats[i].income - stats[i].expense,
                         balance, sizeof(balance));

        printf("  ");
        ui_pad_right(stats[i].month, 10);
        printf("%s", ui_c(UI_COLOR_GREEN));
        ui_pad_left(income, 14);
        printf("%s", ui_c(UI_COLOR_RED));
        ui_pad_left(expense, 14);
        printf("%s", ui_c(UI_COLOR_RESET));
        ui_pad_left(balance, 14);
        printf("\n");
    }
}

void ui_print_categories(const char *const *categories, size_t count)
{
    size_t i;

    if (categories == NULL || count == 0) {
        printf("  （目前沒有分類）\n");
        return;
    }

    for (i = 0; i < count; i++) {
        printf("  %2zu) %s\n", i + 1, categories[i]);
    }
}

void ui_print_record_preview(const char *date, int type,
                             const char *category, double amount,
                             const char *note, const char *payment)
{
    char amt[96];
    const char *green = ui_c(UI_COLOR_GREEN);
    const char *red = ui_c(UI_COLOR_RED);
    const char *reset = ui_c(UI_COLOR_RESET);

    ui_format_amount(amount, amt, sizeof(amt));

    printf("%s┌────────── 帳目預覽 ──────────┐%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
    printf("  日期：%-11s\n", date);
    printf("  類型：");
    if (type == TYPE_INCOME) {
        printf("%s收入%s\n", green, reset);
    } else {
        printf("%s支出%s\n", red, reset);
    }
    printf("  分類：");
    ui_pad_right(category, 16);
    printf("\n");
    printf("  金額：%s%s%s\n",
           type == TYPE_INCOME ? green : red, amt, reset);
    printf("  付款方式：");
    ui_pad_right(payment != NULL ? payment : "現金", 8);
    printf("\n");
    printf("  備註：");
    ui_print_clip(note, 24);
    printf("\n");
    printf("%s└──────────────────────────────┘%s\n",
           ui_c(UI_COLOR_DIM), ui_c(UI_COLOR_RESET));
}
