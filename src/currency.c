/* 嚴格 -std=c11 下 glibc 預設隱藏 POSIX 宣告（本檔 strcasecmp 依賴之），
   須於任何系統標頭前定義 _DEFAULT_SOURCE 以取得其原型，否則 -Werror 失敗。 */
#define _DEFAULT_SOURCE
#include "currency.h"
#include "cJSON.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#define RATE_API_URL   "https://open.er-api.com/v6/latest/USD"
#define RATE_CACHE_PATH "data/rates_cache.json"
#define RATE_TIMEOUT   5L

const char *CURRENCY_CODES[CURRENCY_COUNT] = {
    "TWD", "USD", "JPY", "EUR", "CNY",
    "KRW", "HKD", "GBP", "SGD", "THB"
};

const char *CURRENCY_NAMES[CURRENCY_COUNT] = {
    "台幣", "美元", "日圓", "歐元", "人民幣",
    "韓元", "港幣", "英鎊", "新加坡幣", "泰銖"
};

/*
 * curl 寫入回調：將回應數據追加到緩衝區，滿了則中止。
 */
typedef struct {
    char *buf;
    size_t buf_size;
    size_t len;
} RateBuffer;

static size_t rate_write_cb(char *data, size_t size, size_t nmemb, void *userp)
{
    RateBuffer *rb = (RateBuffer *)userp;
    size_t chunk = size * nmemb;

    if (rb == NULL || rb->buf == NULL || chunk == 0) {
        return 0;
    }
    if (rb->len + chunk >= rb->buf_size) {
        return 0; /* 緩衝區已滿，中止接收 */
    }
    memcpy(rb->buf + rb->len, data, chunk);
    rb->len += chunk;
    rb->buf[rb->len] = '\0';
    return chunk;
}

/*
 * 取得線上匯率並填入 tbl。成功回傳 0，失敗回傳 -1。
 */
static int currency_fetch_live(RateTable *tbl)
{
    CURL *curl = NULL;
    CURLcode res;
    char buf[8192];
    RateBuffer rb;
    cJSON *root = NULL, *rates = NULL, *item = NULL;
    int i;

    rb.buf = buf;
    rb.buf_size = sizeof(buf);
    rb.len = 0;

    curl = curl_easy_init();
    if (curl == NULL) {
        return -1;
    }

    curl_easy_setopt(curl, CURLOPT_URL, RATE_API_URL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, rate_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &rb);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, RATE_TIMEOUT);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, RATE_TIMEOUT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_PROXY, "");

    res = curl_easy_perform(curl);
    if (res == CURLE_OK) {
        long http_code = 0;

        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        if (http_code < 200 || http_code >= 300) {
            res = CURLE_FAILED_INIT;
        }
    }
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        return -1;
    }

    root = cJSON_Parse(buf);
    if (root == NULL) {
        return -1;
    }

    rates = cJSON_GetObjectItem(root, "rates");
    if (rates == NULL || rates->type != cJSON_Object) {
        cJSON_Delete(root);
        return -1;
    }

    for (i = 0; i < CURRENCY_COUNT; i++) {
        item = cJSON_GetObjectItem(rates, CURRENCY_CODES[i]);
        if (item != NULL && item->type == cJSON_Number &&
            item->valuedouble > 0.0) {
            tbl->rates[i] = item->valuedouble;
        }
    }
    cJSON_Delete(root);

    snprintf(tbl->source, sizeof(tbl->source), "live");
    return 0;
}

/*
 * 從本機快取檔讀取匯率。成功回傳 0，失敗回傳 -1。
 */
static int currency_load_cache(RateTable *tbl)
{
    FILE *fp;
    char buf[8192];
    size_t n;
    cJSON *root = NULL, *rates = NULL, *item = NULL;
    int i;

    fp = fopen(RATE_CACHE_PATH, "rb");
    if (fp == NULL) {
        return -1;
    }

    n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    if (n == 0) {
        return -1;
    }
    buf[n] = '\0';

    root = cJSON_Parse(buf);
    if (root == NULL) {
        return -1;
    }

    rates = cJSON_GetObjectItem(root, "rates");
    if (rates == NULL || rates->type != cJSON_Object) {
        cJSON_Delete(root);
        return -1;
    }

    for (i = 0; i < CURRENCY_COUNT; i++) {
        item = cJSON_GetObjectItem(rates, CURRENCY_CODES[i]);
        if (item != NULL && item->type == cJSON_Number &&
            item->valuedouble > 0.0) {
            tbl->rates[i] = item->valuedouble;
        }
    }
    cJSON_Delete(root);

    snprintf(tbl->source, sizeof(tbl->source), "cache");
    return 0;
}

/*
 * 將匯率寫入本機快取（線上成功後自動呼叫，失敗不影響主流程）。
 */
int currency_save_cache(const double rates[CURRENCY_COUNT])
{
    cJSON *root = NULL, *rates_obj = NULL;
    char *text = NULL;
    FILE *fp;
    int i;

    if (rates == NULL) {
        return -1;
    }

    root = cJSON_CreateObject();
    rates_obj = cJSON_CreateObject();
    if (root == NULL || rates_obj == NULL) {
        cJSON_Delete(root);
        return -1;
    }
    for (i = 0; i < CURRENCY_COUNT; i++) {
        if (rates[i] > 0.0) {
            cJSON_AddItemToObject(rates_obj, CURRENCY_CODES[i],
                                  cJSON_CreateNumber(rates[i]));
        }
    }
    cJSON_AddItemToObject(root, "rates", rates_obj);

    text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text == NULL) {
        return -1;
    }

    fp = fopen(RATE_CACHE_PATH, "wb");
    if (fp == NULL) {
        free(text);
        return -1;
    }
    fputs(text, fp);
    fclose(fp);
    free(text);
    return 0;
}

/*
 * 載入匯率表：先試線上，失敗退回本機快取；皆失敗回傳 -1。
 */
int currency_load(RateTable *tbl)
{
    if (tbl == NULL) {
        return -1;
    }
    memset(tbl, 0, sizeof(*tbl));

    if (currency_fetch_live(tbl) == 0) {
        currency_save_cache(tbl->rates); /* 更新快取，失敗忽略 */
        tbl->ok = 1;
        return 0;
    }
    if (currency_load_cache(tbl) == 0) {
        tbl->ok = 1;
        return 0;
    }
    return -1;
}

/*
 * 依幣別代碼查索引（大小寫不拘）；找不到回傳 -1。
 */
int currency_find(const char *code)
{
    int i;

    if (code == NULL) {
        return -1;
    }
    for (i = 0; i < CURRENCY_COUNT; i++) {
        if (strcasecmp(code, CURRENCY_CODES[i]) == 0) {
            return i;
        }
    }
    return -1;
}

/*
 * 幣別換算：先換成美元再換成目標幣別。
 * 成功回傳 0；幣別不支援或匯率不可用回傳 -1。
 */
int currency_convert(const RateTable *tbl, double amount,
                     const char *from_code, const char *to_code,
                     double *out)
{
    int from, to;

    if (tbl == NULL || out == NULL) {
        return -1;
    }
    from = currency_find(from_code);
    to = currency_find(to_code);
    if (from < 0 || to < 0) {
        return -1;
    }
    /* USD 索引固定為 1；來源或目標匯率不可用即失敗 */
    if (tbl->rates[1] <= 0.0 || tbl->rates[from] <= 0.0 || tbl->rates[to] <= 0.0) {
        return -1;
    }

    /* 來源幣別換美元，再換目標幣別 */
    *out = amount / tbl->rates[from] * tbl->rates[to];
    return 0;
}
