#include "ledger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

    /* 幣別空白時補預設 TWD，確保存檔欄位完整。 */
    Record copy = *record;
    if (copy.currency[0] == '\0') {
        snprintf(copy.currency, sizeof(copy.currency), "%s", "TWD");
    }
    ledger->items[ledger->count++] = copy;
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
    if (updated.currency[0] == '\0') {  /* 幣別空白時補預設 TWD */
        snprintf(updated.currency, sizeof(updated.currency), "%s", "TWD");
    }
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
        /* 比對分類、備註、日期、付款方式四個欄位，任一含關鍵字即符合。 */
        if (contains_ignore_case(r->category, keyword) ||
            contains_ignore_case(r->note, keyword) ||
            contains_ignore_case(r->date, keyword) ||
            contains_ignore_case(r->payment, keyword)) {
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

        /* 格式：id,date,type,category,amount,note[,payment[,currency]]
         * 前 5 個欄位不含逗號，直接以逗號切分；其餘為 note，
         * 尾端可能附加付款方式與幣別（以引號外的逗號分隔）。
         * 向後相容：舊格式列沒有 payment／currency 欄位，
         * 載入時分別預設「現金」與「TWD」。 */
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

        char *rest = trim(p);

        /* 收集所有引號外的逗號位置：note 內部（含引號包裹）的逗號
         * 不算欄位分隔。最後三逗號分別為 payment／currency／photo 的
         * 分隔；兩逗號為 8 欄格式（無 photo）、一逗號為 7 欄舊格式。 */
        char *outer_commas[10];
        int comma_count = 0;
        {
            char *c = rest;
            int in_quotes = 0;
            while (*c != '\0') {
                if (*c == '"') {
                    in_quotes = !in_quotes;
                } else if (*c == ',' && !in_quotes &&
                           comma_count < (int)(sizeof(outer_commas) / sizeof(outer_commas[0]))) {
                    outer_commas[comma_count++] = c;
                }
                c++;
            }
        }

        char *note = rest;
        char *payment = NULL;
        char *currency = NULL;
        char *photo = NULL;
        if (comma_count >= 3) {
            /* 9 欄格式：note,payment,currency,photo */
            photo = trim(outer_commas[comma_count - 1] + 1);
            *outer_commas[comma_count - 1] = '\0';
            currency = trim(outer_commas[comma_count - 2] + 1);
            *outer_commas[comma_count - 2] = '\0';
            payment = trim(outer_commas[comma_count - 3] + 1);
            *outer_commas[comma_count - 3] = '\0';
            note = rest;
        } else if (comma_count == 2) {
            /* 8 欄格式：note,payment,currency */
            currency = trim(outer_commas[comma_count - 1] + 1);
            *outer_commas[comma_count - 1] = '\0';
            payment = trim(outer_commas[comma_count - 2] + 1);
            *outer_commas[comma_count - 2] = '\0';
            note = rest;
        } else if (comma_count == 1) {
            /* 7 欄格式：note,payment */
            payment = trim(outer_commas[0] + 1);
            *outer_commas[0] = '\0';
            note = rest;
        }
        /* comma_count == 0：6 欄舊格式，整段皆為 note */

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

        /* 付款方式：舊格式列無此欄位時預設「現金」 */
        if (payment != NULL && payment[0] != '\0') {
            strncpy(rec.payment, payment, sizeof(rec.payment) - 1);
            rec.payment[sizeof(rec.payment) - 1] = '\0';
            unquote_field(rec.payment);
        } else {
            snprintf(rec.payment, sizeof(rec.payment), "%s", "現金");
        }

        /* 幣別：舊格式列無此欄位時預設「TWD」 */
        if (currency != NULL && currency[0] != '\0') {
            strncpy(rec.currency, currency, sizeof(rec.currency) - 1);
            rec.currency[sizeof(rec.currency) - 1] = '\0';
            unquote_field(rec.currency);
        } else {
            snprintf(rec.currency, sizeof(rec.currency), "%s", "TWD");
        }

        /* 照片檔名：舊格式列無此欄位時留空 */
        if (photo != NULL && photo[0] != '\0') {
            strncpy(rec.photo, photo, sizeof(rec.photo) - 1);
            rec.photo[sizeof(rec.photo) - 1] = '\0';
            unquote_field(rec.photo);
        } else {
            rec.photo[0] = '\0';
        }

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

    fprintf(fp, "id,date,type,category,amount,note,payment,currency,photo\n");

    for (size_t i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        fprintf(fp, "%d,%s,%d,", r->id, r->date, (int)r->type);
        csv_write_field(fp, r->category);
        fputc(',', fp);
        fprintf(fp, "%.2f,", r->amount);
        csv_write_field(fp, r->note);
        fputc(',', fp);
        csv_write_field(fp, r->payment);
        fputc(',', fp);
        csv_write_field(fp, r->currency[0] != '\0' ? r->currency : "TWD");
        fputc(',', fp);
        csv_write_field(fp, r->photo);
        fputc('\n', fp);
    }

    fclose(fp);
    return 0;
}

/* ---------------------------------------------------------------------- */
/* 月度統計                                                                */
/* ---------------------------------------------------------------------- */

/* 月份字串（YYYY-MM）直接(strcmp)即為時序比較。 */
static int cmp_month_asc(const void *a, const void *b)
{
    const MonthlyStat *ma = (const MonthlyStat *)a;
    const MonthlyStat *mb = (const MonthlyStat *)b;
    return strcmp(ma->month, mb->month);
}

size_t ledger_monthly_stats(const Ledger *ledger, MonthlyStat *out,
                            size_t out_capacity)
{
    size_t months = 0;
    size_t i;

    if (ledger == NULL || out == NULL || out_capacity == 0) {
        return 0;
    }

    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        size_t m;
        int found = 0;

        /* 日期不足 7 字元（非 YYYY-MM-DD）者不納入統計 */
        if (strlen(r->date) < 7) {
            continue;
        }

        for (m = 0; m < months; m++) {
            if (strncmp(out[m].month, r->date, 7) == 0) {
                found = 1;
                break;
            }
        }
        if (!found) {
            if (months >= out_capacity) {
                continue; /* 輸出緩衝已滿，忽略後續月份 */
            }
            memcpy(out[months].month, r->date, 7);
            out[months].month[7] = '\0';
            out[months].income = 0.0;
            out[months].expense = 0.0;
            m = months;
            months++;
        }

        if (r->type == TYPE_INCOME) {
            out[m].income += r->amount;
        } else {
            out[m].expense += r->amount;
        }
    }

    qsort(out, months, sizeof(MonthlyStat), cmp_month_asc);
    return months;
}

/* ---------------------------------------------------------------------- */
/* 報表匯出                                                                */
/* ---------------------------------------------------------------------- */

int ledger_export_report(const Ledger *ledger, const char *path)
{
    FILE *fp;
    size_t i;
    double total_income = 0.0;
    double total_expense = 0.0;
    MonthlyStat *monthly;
    size_t month_count;
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    char timestamp[32];

    if (ledger == NULL || path == NULL) {
        return -1;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }

    if (tm_info != NULL && strftime(timestamp, sizeof(timestamp),
                                    "%Y-%m-%d %H:%M:%S", tm_info) > 0) {
        /* 成功取得時間戳記 */
    } else {
        strcpy(timestamp, "unknown");
    }

    for (i = 0; i < ledger->count; i++) {
        if (ledger->items[i].type == TYPE_INCOME) {
            total_income += ledger->items[i].amount;
        } else {
            total_expense += ledger->items[i].amount;
        }
    }

    fprintf(fp, "========================================\n");
    fprintf(fp, "  SmartLedger-C 記帳報表\n");
    fprintf(fp, "========================================\n");
    fprintf(fp, "產生時間：%s\n", timestamp);
    fprintf(fp, "\n");

    fprintf(fp, "【總覽】\n");
    fprintf(fp, "總收入：%.2f\n", total_income);
    fprintf(fp, "總支出：%.2f\n", total_expense);
    fprintf(fp, "結　餘：%.2f\n", total_income - total_expense);
    fprintf(fp, "帳目筆數：%zu\n", ledger->count);
    fprintf(fp, "\n");

    /* 月度統計 */
    month_count = (ledger->count > 0) ? ledger->count : 1;
    monthly = malloc(month_count * sizeof(*monthly));
    if (monthly != NULL) {
        size_t months = ledger_monthly_stats(ledger, monthly, month_count);
        size_t m;

        fprintf(fp, "【月度統計】\n");
        if (months == 0) {
            fprintf(fp, "（尚無資料）\n");
        }
        for (m = 0; m < months; m++) {
            fprintf(fp, "%s　收入 %.2f　支出 %.2f　結餘 %.2f\n",
                    monthly[m].month, monthly[m].income,
                    monthly[m].expense,
                    monthly[m].income - monthly[m].expense);
        }
        fprintf(fp, "\n");
        free(monthly);
    }

    /* 分類支出明細：以唯一分類彙整（帳目數量有限，線性搜尋即可） */
    {
        char names[256][32];
        double totals[256];
        size_t cat_count = 0;
        size_t c;

        for (i = 0; i < ledger->count && cat_count < 256; i++) {
            const Record *r = &ledger->items[i];
            size_t j;
            int found = 0;

            if (r->type == TYPE_INCOME) {
                continue; /* 僅統計支出 */
            }
            for (j = 0; j < cat_count; j++) {
                if (strcmp(names[j], r->category) == 0) {
                    totals[j] += r->amount;
                    found = 1;
                    break;
                }
            }
            if (!found) {
                snprintf(names[cat_count], 32, "%s", r->category);
                totals[cat_count] = r->amount;
                cat_count++;
            }
        }

        fprintf(fp, "【分類支出】\n");
        if (total_expense > 0.0) {
            for (c = 0; c < cat_count; c++) {
                fprintf(fp, "%s：%.2f（%.1f%%）\n", names[c], totals[c],
                        totals[c] / total_expense * 100.0);
            }
        } else {
            fprintf(fp, "（尚無支出資料）\n");
        }
        fprintf(fp, "\n");
    }

    /* 完整帳目明細 */
    fprintf(fp, "【帳目明細】\n");
    fprintf(fp, "ID,日期,類型,分類,金額,備註,付款方式\n");
    for (i = 0; i < ledger->count; i++) {
        const Record *r = &ledger->items[i];
        fprintf(fp, "%d,%s,%s,%s,%.2f,%s,%s\n",
                r->id, r->date,
                r->type == TYPE_INCOME ? "收入" : "支出",
                r->category, r->amount, r->note, r->payment);
    }

    fclose(fp);
    return 0;
}

/* ---------------------------------------------------------------------- */
/* 分類清單讀寫                                                            */
/* ---------------------------------------------------------------------- */

size_t ledger_load_categories(const char *path, char categories[][32],
                              size_t max_categories)
{
    FILE *fp;
    char line[64];
    size_t count = 0;

    if (path == NULL || categories == NULL || max_categories == 0) {
        return 0;
    }

    fp = fopen(path, "r");
    if (fp == NULL) {
        return 0; /* 檔案不存在：呼叫端改用預設分類 */
    }

    while (fgets(line, sizeof(line), fp) != NULL && count < max_categories) {
        /* 去除頭尾空白與換行 */
        char *s = line;
        size_t len;
        while (*s == ' ' || *s == '\t') {
            s++;
        }
        len = strlen(s);
        while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                           s[len - 1] == ' ' || s[len - 1] == '\t')) {
            s[--len] = '\0';
        }
        if (len == 0) {
            continue;
        }
        /* %.31s：明確限制最多寫入 31 字元，避免 GCC -Wformat-truncation 警告 */
        snprintf(categories[count], 32, "%.31s", s);
        count++;
    }

    fclose(fp);
    return count;
}

int ledger_save_categories(const char *path, const char *const *categories,
                           size_t count)
{
    FILE *fp;
    size_t i;

    if (path == NULL || (count > 0 && categories == NULL)) {
        return -1;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }

    for (i = 0; i < count; i++) {
        fprintf(fp, "%s\n", categories[i]);
    }

    fclose(fp);
    return 0;
}