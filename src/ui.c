#include "ui.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trim_newline(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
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
    (void)ledger;
    printf("[ui] 帳目列表尚未實作。\n");
}

void ui_print_category_chart(const Ledger *ledger, double budget)
{
    (void)ledger;
    (void)budget; /* TODO: ANSI 80% 黃字、100% 紅字長條圖 */
    printf("[ui] 消費長條圖尚未實作。\n");
}

void ui_print_advice(const char *advice)
{
    if (advice != NULL) {
        printf("%s\n", advice);
    }
}
