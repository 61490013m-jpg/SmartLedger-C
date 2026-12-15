#include "ledger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------- */
/* 內部輔助函式                                                            */
/* ---------------------------------------------------------------------- */

/* 回傳符合 id 的索引，找不到回傳 -1。 */
static int find_index(const Ledger *ledger, int id)
{
    if (ledger == NULL) {
        return -1;
    }
    for (size_t i = 0; i < ledger->count; i++) {
        if (ledger->items[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

/* 忽略大小寫檢查 needle 是否出現在 haystack 中。 */
static int contains_ignore_case(const char *haystack, const char *needle)
{
    size_t hlen = strlen(haystack);
    size_t nlen = strlen(needle);
    if (nlen == 0) {
        return 1; /* 空字串視為全部符合 */
    }
    if (nlen > hlen) {
        return 0;
    }
    for (size_t i = 0; i + nlen <= hlen; i++) {
        size_t j;
        for (j = 0; j < nlen; j++) {
            char hc = haystack[i + j];
            char nc = needle[j];
            if (hc >= 'A' && hc <= 'Z') {
                hc = (char)(hc - 'A' + 'a');
            }
            if (nc >= 'A' && nc <= 'Z') {
                nc = (char)(nc - 'A' + 'a');
            }
            if (hc != nc) {
                break;
            }
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------- */
/* 初始化 / 釋放 / 新增                                                    */
/* ---------------------------------------------------------------------- */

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

    /* id 為唯一流水號：拒絕與既有帳目重複的 id。 */
    if (find_index(ledger, record->id) >= 0) {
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

/* ---------------------------------------------------------------------- */
/* 依 ID 修改 / 刪除 / 查詢                                                */
/* ---------------------------------------------------------------------- */

int ledger_update_by_id(Ledger *ledger, int id, const Record *record)
{
    if (ledger == NULL || record == NULL) {
        return -1;
    }
    int idx = find_index(ledger, id);
    if (idx < 0) {
        return -1;
    }

    Record updated = *record;
    updated.id = ledger->items[idx].id; /* 保留原流水號，避免 id 被覆寫 */
    ledger->items[idx] = updated;
    return 0;
}

int ledger_delete_by_id(Ledger *ledger, int id)
{
    if (ledger == NULL) {
        return -1;
    }
    int idx = find_index(ledger, id);
    if (idx < 0) {
        return -1;
    }

    /* 將 idx 後的元素往前移一格，補上空缺。 */
    for (size_t i = (size_t)idx; i + 1 < ledger->count; i++) {
        ledger->items[i] = ledger->items[i + 1];
    }
    ledger->count--;
    return 0;
}

const Record *ledger_find_by_id(const Ledger *ledger, int id)
{
    if (ledger == NULL) {
        return NULL;
    }
    int idx = find_index(ledger, id);
    if (idx < 0) {
        return NULL;
    }
    return &ledger->items[idx];
}

/* ---------------------------------------------------------------------- */
/* 關鍵字查詢                                                              */
/* ---------------------------------------------------------------------- */

size_t ledger_search(const Ledger *ledger, const char *keyword,
                     Record *out, size_t out_capacity)
{
    if (ledger == NULL || out == NULL || out_capacity == 0) {
        return 0;
    }

    size_t found = 0;
    for (size_t i = 0; i < ledger->count && found < out_capacity; i++) {
        const Record *r = &ledger->items[i];
        /* 比對分類、備註、日期三個欄位，任一含關鍵字即符合。 */
        if (contains_ignore_case(r->category, keyword) ||
            contains_ignore_case(r->note, keyword) ||
            contains_ignore_case(r->date, keyword)) {
            out[found++] = *r;
        }
    }
    return found;
}

/* ---------------------------------------------------------------------- */
/* 排序（qsort）                                                           */
/* ---------------------------------------------------------------------- */

static int cmp_amount_asc(const void *a, const void *b)
{
    const Record *ra = (const Record *)a;
    const Record *rb = (const Record *)b;
    if (ra->amount < rb->amount) return -1;
    if (ra->amount > rb->amount) return 1;
    return 0;
}

static int cmp_amount_desc(const void *a, const void *b)
{
    return cmp_amount_asc(b, a);
}

/* 日期為 YYYY-MM-DD 字串，直接用 strcmp 即為時序比較。 */
static int cmp_date_asc(const void *a, const void *b)
{
    const Record *ra = (const Record *)a;
    const Record *rb = (const Record *)b;
    return strcmp(ra->date, rb->date);
}

static int cmp_date_desc(const void *a, const void *b)
{
    return cmp_date_asc(b, a);
}

void ledger_sort_by_amount(Ledger *ledger, int descending)
{
    if (ledger == NULL || ledger->count <= 1) {
        return;
    }
    qsort(ledger->items, ledger->count, sizeof(Record),
          descending ? cmp_amount_desc : cmp_amount_asc);
}

void ledger_sort_by_date(Ledger *ledger, int descending)
{
    if (ledger == NULL || ledger->count <= 1) {
        return;
    }
    qsort(ledger->items, ledger->count, sizeof(Record),
          descending ? cmp_date_desc : cmp_date_asc);
}

/* ---------------------------------------------------------------------- */
/* CSV 讀寫                                                                */
/* ---------------------------------------------------------------------- */

/* 寫入一個 CSV 欄位：若含逗號、引號或換行，則以雙引號包裹並跳脫內部引號。 */
static void csv_write_field(FILE *fp, const char *text)
{
    int needs_quote = 0;
    for (const char *c = text; *c; c++) {
        if (*c == ',' || *c == '"' || *c == '\n' || *c == '\r') {
            needs_quote = 1;
            break;
        }
    }

    if (!needs_quote) {
        fputs(text, fp);
        return;
    }

    fputc('"', fp);
    for (const char *c = text; *c; c++) {
        if (*c == '"') {
            fputc('"', fp); /* 以雙引號跳脫 */
        }
        fputc(*c, fp);
    }
    fputc('"', fp);
}

/* 去除字串頭尾的空白字元（原地修改）。 */
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
    return s;
}

/* 若欄位被雙引號包裹，去除外層引號並將 "" 還原為 "。 */
static void unquote_field(char *field)
{
    size_t len = strlen(field);
    if (len < 2 || field[0] != '"' || field[len - 1] != '"') {
        return;
    }

    char *dst = field;
    char *src = field + 1;
    size_t end = len - 1; /* 去掉頭尾引號後的範圍 */
    while (src < field + end) {
        if (*src == '"' && *(src + 1) == '"') {
            *dst++ = '"';
            src += 2;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

int ledger_load_csv(Ledger *ledger, const char *path)
{
    if (ledger == NULL || path == NULL) {
        return -1;
    }

    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }

    /* 重載時先清空既有資料（保留已配置記憶體以便重複使用）。 */
    ledger->count = 0;

    char line[512];
    int first_line = 1;
    while (fgets(line, sizeof(line), fp) != NULL) {
        /* 跳過空行 */
        int only_space = 1;
        for (char *c = line; *c; c++) {
            if (*c != ' ' && *c != '\t' && *c != '\n' && *c != '\r') {
                only_space = 0;
                break;
            }
        }
        if (only_space) {
            continue;
        }

        /* 跳過表頭（第一欄為 id） */
        if (first_line) {
            first_line = 0;
            char *tmp = trim(line);
            if (strncmp(tmp, "id,", 3) == 0) {
                continue;
            }
        }

        /* 格式：id,date,type,category,amount,note
         * 前 5 個欄位不含逗號，直接以逗號切分；剩下全部視為 note。 */
        char *p = line;
        char *fields[5];
        int parse_ok = 1;
        for (int i = 0; i < 5; i++) {
            char *comma = strchr(p, ',');
            if (comma == NULL) {
                parse_ok = 0;
                break;
            }
            *comma = '\0';
            fields[i] = trim(p);
            p = comma + 1;
        }
        if (!parse_ok) {
            continue; /* 欄位不足，跳過此行 */
        }

        char *note = trim(p);

        Record rec;
        rec.id = atoi(fields[0]);
        strncpy(rec.date, fields[1], sizeof(rec.date) - 1);
        rec.date[sizeof(rec.date) - 1] = '\0';
        rec.type = (RecordType)atoi(fields[2]);
        strncpy(rec.category, fields[3], sizeof(rec.category) - 1);
        rec.category[sizeof(rec.category) - 1] = '\0';
        rec.amount = strtod(fields[4], NULL);
        strncpy(rec.note, note, sizeof(rec.note) - 1);
        rec.note[sizeof(rec.note) - 1] = '\0';

        /* note 可能被引號包裹，還原跳脫 */
        unquote_field(rec.note);

        if (ledger_add(ledger, &rec) != 0) {
            fclose(fp);
            return -1;
        }
    }

    fclose(fp);
    return 0;
}

int ledger_save_csv(const Ledger *ledger, const char *path)
{
    if (ledger == NULL || path == NULL) {
        return -1;
    }

    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }

    fprintf(fp, "id,date,type,category,amount,note\n");

    for (size_t i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        fprintf(fp, "%d,%s,%d,", r->id, r->date, (int)r->type);
        csv_write_field(fp, r->category);
        fputc(',', fp);
        fprintf(fp, "%.2f,", r->amount);
        csv_write_field(fp, r->note);
        fputc('\n', fp);
    }

    fclose(fp);
    return 0;
}