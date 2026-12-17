#include "ui.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ANSI 顏色代碼：預算使用率警告用 */
#define UI_COLOR_RED    "\033[31m"
#define UI_COLOR_YELLOW "\033[33m"
#define UI_COLOR_RESET  "\033[0m"

/* 長條圖最大寬度（ASCII '#' 字元數） */
#define UI_BAR_MAX_WIDTH 40

/* 分類統計上限（分類名最多 32 字元，實務上遠少於此數） */
#define UI_MAX_CATEGORIES 64

typedef struct {
    char name[32];
    double total;
} CategoryTotal;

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

void ui_print_menu(void)
{
    printf("\n===== SmartLedger-C =====\n");
    printf("1. 新增帳目\n");
    printf("2. 查詢帳目\n");
    printf("3. 修改帳目\n");
    printf("4. 刪除帳目\n");
    printf("5. 瀏覽所有帳目\n");
    printf("6. 消費長條圖\n");
    printf("7. AI 財務健檢\n");
    printf("0. 結束\n");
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

void ui_print_records(const Ledger *ledger)
{
    size_t i;

    if (ledger == NULL || ledger->count == 0) {
        printf("目前沒有帳目紀錄。\n");
        return;
    }

    printf("\n%-4s  %-10s  %-4s  %-10s  %12s  %s\n",
           "ID", "日期", "類型", "分類", "金額", "備註");
    printf("---------------------------------------------------------------------------\n");

    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        printf("%-4d  %-10s  %-4s  %-10s  %12.2f  %s\n",
               r->id, r->date,
               r->type == TYPE_INCOME ? "收入" : "支出",
               r->category, r->amount, r->note);
    }
}

void ui_print_category_chart(const Ledger *ledger, double budget)
{
    CategoryTotal cats[UI_MAX_CATEGORIES];
    size_t cat_count = 0;
    size_t i;
    size_t k;
    double total_expense = 0.0;

    if (ledger == NULL) {
        return;
    }

    /* 彙整各分類支出金額 */
    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        size_t j;

        if (r->type != TYPE_EXPENSE) {
            continue;
        }
        total_expense += r->amount;

        for (j = 0; j < cat_count; j++) {
            if (strcmp(cats[j].name, r->category) == 0) {
                cats[j].total += r->amount;
                break;
            }
        }
        if (j == cat_count && cat_count < UI_MAX_CATEGORIES) {
            snprintf(cats[cat_count].name, sizeof(cats[cat_count].name),
                     "%s", r->category);
            cats[cat_count].total = r->amount;
            cat_count++;
        }
    }

    printf("\n===== 分類支出長條圖 =====\n");
    if (total_expense <= 0.0) {
        printf("目前沒有支出紀錄。\n");
        return;
    }

    /* 依金額由大到小排序（簡易選擇排序，分類數少故可接受） */
    for (i = 0; i + 1 < cat_count; i++) {
        for (k = i + 1; k < cat_count; k++) {
            if (cats[k].total > cats[i].total) {
                CategoryTotal tmp = cats[i];
                cats[i] = cats[k];
                cats[k] = tmp;
            }
        }
    }

    for (i = 0; i < cat_count; i++) {
        double pct = cats[i].total / total_expense * 100.0;
        int width = (int)(pct / 100.0 * UI_BAR_MAX_WIDTH + 0.5);
        int b;

        if (width < 1) {
            width = 1; /* 確保極小金額仍可見 */
        }

        printf("%-10s %10.2f %6.1f%%  ", cats[i].name, cats[i].total, pct);
        for (b = 0; b < width; b++) {
            putchar('#');
        }
        putchar('\n');
    }

    printf("---------------------------------------------------------------------------\n");
    printf("支出總計：%.2f\n", total_expense);

    if (budget > 0.0) {
        double usage = total_expense / budget * 100.0;
        const char *color = "";

        if (usage >= 100.0) {
            color = UI_COLOR_RED;
        } else if (usage >= 80.0) {
            color = UI_COLOR_YELLOW;
        }

        if (color[0] != '\0') {
            printf("預算：%.2f  使用率：%s%.1f%%%s\n",
                   budget, color, usage, UI_COLOR_RESET);
        } else {
            printf("預算：%.2f  使用率：%.1f%%\n", budget, usage);
        }

        if (usage >= 100.0) {
            printf("%s警告：已超出預算！%s\n", UI_COLOR_RED, UI_COLOR_RESET);
        } else if (usage >= 80.0) {
            printf("%s警告：已接近預算上限！%s\n", UI_COLOR_YELLOW, UI_COLOR_RESET);
        }
    } else {
        printf("未設定預算。\n");
    }
}

void ui_print_advice(const char *advice)
{
    if (advice != NULL) {
        printf("%s\n", advice);
    }
}