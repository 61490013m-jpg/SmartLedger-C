/* wheel.c — 決策轉盤核心邏輯（選項載入／儲存／解析／隨機選取） */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>

#include "wheel.h"

#define WHEEL_OPTIONS_PATH "data/wheel_options.txt"

/* 預設選項：未建立選項檔時使用 */
const char *WHEEL_DEFAULTS[WHEEL_DEFAULT_COUNT] = {
    "披薩", "壽司", "拉麵", "炸雞", "漢堡", "火鍋"
};

int wheel_load(char options[][WHEEL_MAX_LEN], int *count)
{
    FILE *fp;
    char line[256];
    int n = 0;

    fp = fopen(WHEEL_OPTIONS_PATH, "r");
    if (!fp) {
        /* 尚無選項檔：使用預設選項 */
        for (n = 0; n < WHEEL_DEFAULT_COUNT; n++) {
            snprintf(options[n], WHEEL_MAX_LEN, "%s", WHEEL_DEFAULTS[n]);
        }
        *count = WHEEL_DEFAULT_COUNT;
        return 0;
    }

    while (fgets(line, sizeof(line), fp) && n < WHEEL_MAX_OPTIONS) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (line[0] == '\0') {
            continue;   /* 忽略空行 */
        }
        /* 以 %.*s 限制輸出上限為 WHEEL_MAX_LEN-1，讓 GCC 可推導不截斷
           （line 緩衝區可達 255 bytes，直接 %s 會觸發 -Wformat-truncation） */
        snprintf(options[n], WHEEL_MAX_LEN, "%.*s", WHEEL_MAX_LEN - 1, line);
        n++;
    }
    fclose(fp);

    if (n == 0) {
        /* 檔案內容全為空行：退回預設選項 */
        for (n = 0; n < WHEEL_DEFAULT_COUNT; n++) {
            snprintf(options[n], WHEEL_MAX_LEN, "%s", WHEEL_DEFAULTS[n]);
        }
    }
    *count = n;
    return 0;
}

int wheel_save(char options[][WHEEL_MAX_LEN], int count)
{
    FILE *fp;
    int i;

    fp = fopen(WHEEL_OPTIONS_PATH, "w");
    if (!fp) {
        return 1;
    }
    for (i = 0; i < count; i++) {
        fprintf(fp, "%s\n", options[i]);
    }
    fclose(fp);
    return 0;
}

int wheel_parse_inline(const char *raw, char options[][WHEEL_MAX_LEN], int max)
{
    const char *p = raw;
    int n = 0;

    if (max > WHEEL_MAX_OPTIONS) {
        max = WHEEL_MAX_OPTIONS;
    }
    while (*p && n < max) {
        const char *sep = strchr(p, '|');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        char buf[WHEEL_MAX_LEN];
        size_t i;

        /* 去掉前後空白後複製這一段 */
        while (len > 0 && isspace((unsigned char)*p)) {
            p++;
            len--;
        }
        while (len > 0 && isspace((unsigned char)p[len - 1])) {
            len--;
        }
        if (len == 0) {
            if (!sep) break;
            p = sep + 1;
            continue;   /* 忽略空選項 */
        }
        if (len >= WHEEL_MAX_LEN) {
            len = WHEEL_MAX_LEN - 1;
        }
        for (i = 0; i < len; i++) {
            buf[i] = p[i];
        }
        buf[len] = '\0';
        snprintf(options[n], WHEEL_MAX_LEN, "%s", buf);
        n++;
        if (!sep) break;
        p = sep + 1;
    }
    return n;
}

int wheel_spin(int count)
{
    if (count <= 1) {
        return 0;
    }
    /* 以時間為種子，確保每次執行結果不同 */
    srand((unsigned)time(NULL));
    return rand() % count;
}