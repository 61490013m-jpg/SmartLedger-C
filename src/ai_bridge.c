#include "ai_bridge.h"
#include "cJSON.h"
#include "config.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <time.h>

/* 相容舊版 config.h：未定義 API 金鑰時視為不使用驗證（本機模型預設） */
#ifndef AI_API_KEY
#define AI_API_KEY ""
#endif

#define AI_RESPONSE_BUF_SIZE 16384
#define AI_PROMPT_BUF_SIZE   4096

/*
 * curl 寫入回調：將回應數據追加到緩衝區，滿了則中止。
 */
typedef struct {
    char *buf;
    size_t buf_size;
    size_t len;
} ResponseBuffer;

static size_t response_write_cb(char *data, size_t size, size_t nmemb, void *userp)
{
    ResponseBuffer *rb = (ResponseBuffer *)userp;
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
 * 發送 HTTP POST 至本地 AI API，等待回應。
 * 成功回傳 0，失敗回傳 -1。
 */
static int ai_post_chat(const char *prompt, char *response, size_t response_size)
{
    CURL *curl = NULL;
    CURLcode res;
    struct curl_slist *headers = NULL;
    cJSON *req = NULL;
    cJSON *messages = NULL;
    cJSON *msg = NULL;
    char *body = NULL;
    ResponseBuffer rb;
    long http_code = 0;

    if (prompt == NULL || response == NULL || response_size == 0) {
        return -1;
    }
    response[0] = '\0';

    req = cJSON_CreateObject();
    if (req == NULL) {
        return -1;
    }

    cJSON_AddItemToObject(req, "model", cJSON_CreateString(AI_MODEL_NAME));

    messages = cJSON_CreateArray();
    if (messages == NULL) {
        cJSON_Delete(req);
        return -1;
    }

    msg = cJSON_CreateObject();
    if (msg == NULL) {
        cJSON_Delete(req);
        return -1;
    }

    cJSON_AddItemToObject(msg, "role", cJSON_CreateString("user"));
    cJSON_AddItemToObject(msg, "content", cJSON_CreateString(prompt));
    cJSON_AddItemToArray(messages, msg);
    cJSON_AddItemToObject(req, "messages", messages);

    body = cJSON_Print(req);
    cJSON_Delete(req);
    if (body == NULL) {
        return -1;
    }

    rb.buf = response;
    rb.buf_size = response_size;
    rb.len = 0;

    curl = curl_easy_init();
    if (curl == NULL) {
        free(body);
        return -1;
    }

    curl_easy_setopt(curl, CURLOPT_URL, AI_API_BASE_URL);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, response_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &rb);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, AI_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, AI_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_PROXY, "");

    /* OpenAI 相容 API 慣例：JSON 請求必須附 Content-Type；
     * 若設定 API 金鑰，另加 Bearer 驗證標頭 */
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (AI_API_KEY[0] != '\0') {
        char auth[512];

        snprintf(auth, sizeof(auth), "Authorization: Bearer %s", AI_API_KEY);
        headers = curl_slist_append(headers, auth);
    }
    if (headers != NULL) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }

    res = curl_easy_perform(curl);

    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        if (http_code < 200 || http_code >= 300) {
            res = CURLE_FAILED_INIT;
        }
    }

    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    free(body);

    return (res == CURLE_OK) ? 0 : -1;
}

/*
 * 從 OpenAI 相容回應中提取 choices[0].message.content。
 * 回傳新分配的字符串，失敗回傳 NULL。
 */
static char *ai_strdup(const char *s)
{
    size_t len;
    char *copy;

    if (s == NULL) {
        return NULL;
    }
    len = strlen(s) + 1;
    copy = malloc(len);
    if (copy != NULL) {
        memcpy(copy, s, len);
    }
    return copy;
}

static char *ai_extract_content(const char *response)
{
    cJSON *root = NULL;
    cJSON *choices = NULL;
    cJSON *choice = NULL;
    cJSON *message = NULL;
    cJSON *content = NULL;
    char *result = NULL;

    if (response == NULL) {
        return NULL;
    }

    root = cJSON_Parse(response);
    if (root == NULL) {
        return NULL;
    }

    choices = cJSON_GetObjectItem(root, "choices");
    if (choices == NULL || choices->type != cJSON_Array || cJSON_GetArraySize(choices) <= 0) {
        cJSON_Delete(root);
        return NULL;
    }

    choice = cJSON_GetArrayItem(choices, 0);
    if (choice == NULL) {
        cJSON_Delete(root);
        return NULL;
    }

    message = cJSON_GetObjectItem(choice, "message");
    if (message == NULL) {
        cJSON_Delete(root);
        return NULL;
    }

    content = cJSON_GetObjectItem(message, "content");
    if (content == NULL || content->type != cJSON_String || content->valuestring == NULL) {
        cJSON_Delete(root);
        return NULL;
    }

    result = ai_strdup(content->valuestring);
    cJSON_Delete(root);
    return result;
}

/*
 * 從文本中提取第一個 JSON 物件（{} 範圍）。
 * 用於處理模型回應可能包含的 markdown 代碼圍欄或額外文字。
 * 回傳新分配的字符串，失敗回傳 NULL。
 */
static char *ai_extract_json_object(const char *text)
{
    const char *start = NULL;
    const char *end = NULL;
    size_t len;
    char *json;

    if (text == NULL) {
        return NULL;
    }

    start = strchr(text, '{');
    if (start == NULL) {
        return NULL;
    }

    end = strrchr(text, '}');
    if (end == NULL || end <= start) {
        return NULL;
    }

    len = (size_t)(end - start + 1);
    json = malloc(len + 1);
    if (json == NULL) {
        return NULL;
    }

    memcpy(json, start, len);
    json[len] = '\0';
    return json;
}

/*
 * 驗證日期格式 YYYY-MM-DD。
 */
static int ai_validate_date(const char *date)
{
    int month, day;

    if (date == NULL || strlen(date) != 10) {
        return -1;
    }

    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (date[i] != '-') {
                return -1;
            }
        } else if (!isdigit((unsigned char)date[i])) {
            return -1;
        }
    }

    month = (date[5] - '0') * 10 + (date[6] - '0');
    day = (date[8] - '0') * 10 + (date[9] - '0');

    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return -1;
    }

    return 0;
}

/*
 * 從 JSON 物件中提取字串欄位。
 */
static int ai_get_string_field(const cJSON *obj, const char *key, char *dst, size_t dst_size)
{
    const cJSON *item;

    if (obj == NULL || key == NULL || dst == NULL || dst_size == 0) {
        return -1;
    }

    item = cJSON_GetObjectItem(obj, key);
    if (item == NULL || item->type != cJSON_String || item->valuestring == NULL) {
        return -1;
    }

    snprintf(dst, dst_size, "%s", item->valuestring);
    return 0;
}

/*
 * 從 JSON 物件中提取金額欄位（必須為正數且有限）。
 */
static int ai_get_amount(const cJSON *obj, const char *key, double *amount)
{
    const cJSON *item;
    double v;

    if (obj == NULL || key == NULL || amount == NULL) {
        return -1;
    }

    item = cJSON_GetObjectItem(obj, key);
    if (item == NULL || item->type != cJSON_Number) {
        return -1;
    }

    v = item->valuedouble;
    if (!(v > 0.0) || !(v < 1e15)) {
        return -1;
    }

    *amount = v;
    return 0;
}

/*
 * 從 JSON 物件中提取收支類型。
 */
static int ai_get_type(const cJSON *obj, RecordType *type)
{
    const cJSON *item;

    if (obj == NULL || type == NULL) {
        return -1;
    }

    item = cJSON_GetObjectItem(obj, "type");
    if (item == NULL) {
        return -1;
    }

    if (item->type == cJSON_String && item->valuestring != NULL) {
        if (strcmp(item->valuestring, "income") == 0 ||
            strcmp(item->valuestring, "收入") == 0) {
            *type = TYPE_INCOME;
            return 0;
        }
        if (strcmp(item->valuestring, "expense") == 0 ||
            strcmp(item->valuestring, "支出") == 0) {
            *type = TYPE_EXPENSE;
            return 0;
        }
    }

    if (item->type == cJSON_Number) {
        if (item->valuedouble == 1.0) {
            *type = TYPE_INCOME;
            return 0;
        }
        if (item->valuedouble == 0.0) {
            *type = TYPE_EXPENSE;
            return 0;
        }
    }

    return -1;
}

/*
 * 自然語言記帳：將口語輸入轉換為結構化帳目記錄。
 * 成功回傳 0 並填入 out，失敗回傳 -1。
 */
int ai_parse_natural_language(const char *text, ParsedRecord *out)
{
    char prompt[1024];
    char today[12];
    time_t now;
    struct tm *tm_info;
    char *response = NULL;
    char *content = NULL;
    char *json = NULL;
    cJSON *record = NULL;
    ParsedRecord parsed;
    int ok = 0;

    if (text == NULL || out == NULL || text[0] == '\0') {
        fprintf(stderr, "[ai_bridge] 無效輸入，退回手動輸入。\n");
        return -1;
    }

    now = time(NULL);
    tm_info = localtime(&now);
    if (tm_info != NULL) {
        strftime(today, sizeof(today), "%Y-%m-%d", tm_info);
    } else {
        strcpy(today, "unknown");
    }

    snprintf(prompt, sizeof(prompt),
        "將以下記帳陳述轉換為單一 JSON 物件，僅回傳 JSON（無解釋、無代碼圍欄）。\n"
        "格式：{\"date\":\"YYYY-MM-DD\",\"type\":\"expense 或 income\",\"category\":\"分類\",\"amount\":數字,\"note\":\"備註\"}\n"
        "今日日期：%s。陳述：%s",
        today, text);

    response = malloc(AI_RESPONSE_BUF_SIZE);
    if (response == NULL) {
        fprintf(stderr, "[ai_bridge] 記憶體分配失敗，退回手動輸入。\n");
        return -1;
    }

    if (ai_post_chat(prompt, response, AI_RESPONSE_BUF_SIZE) != 0) {
        fprintf(stderr, "[ai_bridge] 無法連線本地 AI 模型 (%s)，退回手動輸入。\n", AI_API_BASE_URL);
        free(response);
        return -1;
    }

    content = ai_extract_content(response);
    free(response);
    if (content == NULL) {
        fprintf(stderr, "[ai_bridge] AI 回應格式異常，退回手動輸入。\n");
        return -1;
    }

    json = ai_extract_json_object(content);
    free(content);
    if (json == NULL) {
        fprintf(stderr, "[ai_bridge] AI 回應中未找到 JSON 物件，退回手動輸入。\n");
        return -1;
    }

    record = cJSON_Parse(json);
    free(json);
    if (record == NULL || record->type != cJSON_Object) {
        cJSON_Delete(record);
        fprintf(stderr, "[ai_bridge] AI 回傳的 JSON 解析失敗，退回手動輸入。\n");
        return -1;
    }

    memset(&parsed, 0, sizeof(parsed));

    if (ai_get_string_field(record, "date", parsed.date, sizeof(parsed.date)) == 0 &&
        ai_validate_date(parsed.date) == 0 &&
        ai_get_type(record, &parsed.type) == 0 &&
        ai_get_string_field(record, "category", parsed.category, sizeof(parsed.category)) == 0 &&
        parsed.category[0] != '\0' &&
        ai_get_amount(record, "amount", &parsed.amount) == 0) {

        if (ai_get_string_field(record, "note", parsed.note, sizeof(parsed.note)) != 0) {
            parsed.note[0] = '\0';
        }
        ok = 1;
    }

    cJSON_Delete(record);

    if (!ok) {
        fprintf(stderr, "[ai_bridge] AI 回傳的帳目資料不完整，退回手動輸入。\n");
        return -1;
    }

    *out = parsed;
    return 0;
}

/*
 * AI 財務健檢：彙整各分類消費金額，請求模型產出約 150 字繁體中文分析。
 * 成功回傳 0 並寫入 out，失敗回傳 -1。
 */
int ai_financial_advice(const Ledger *ledger, char *out, size_t out_size)
{
    char prompt[AI_PROMPT_BUF_SIZE];
    char *response = NULL;
    char *content = NULL;
    double total_income = 0.0;
    double total_expense = 0.0;
    size_t prompt_len = 0;
    int i;

    if (ledger == NULL || out == NULL || out_size == 0) {
        return -1;
    }

    out[0] = '\0';

    if (ledger->count == 0) {
        fprintf(stderr, "[ai_bridge] 無帳目記錄可供分析。\n");
        return -1;
    }

    for (i = 0; i < (int)ledger->count; i++) {
        const Record *r = &ledger->items[i];
        if (r->type == TYPE_INCOME) {
            total_income += r->amount;
        } else {
            total_expense += r->amount;
        }
    }

    prompt_len = (size_t)snprintf(prompt, sizeof(prompt),
        "以下為本月家庭財務數據：\n"
        "總收入：%.2f 元，總支出：%.2f 元。\n"
        "請撰寫約 150 字的繁體中文財務健檢分析，直接輸出分析文本，不使用 markdown 格式。",
        total_income, total_expense);

    if (prompt_len >= sizeof(prompt)) {
        prompt_len = sizeof(prompt) - 1;
    }

    for (i = 0; i < (int)ledger->count; i++) {
        const Record *r = &ledger->items[i];
        int n;

        if (r->type != TYPE_EXPENSE) {
            continue;
        }

        n = snprintf(prompt + prompt_len, sizeof(prompt) - prompt_len,
            "%s: %.2f 元\n", r->category, r->amount);

        if (n < 0) {
            break;
        }

        prompt_len += (size_t)n;
        if (prompt_len >= sizeof(prompt) - 1) {
            prompt_len = sizeof(prompt) - 1;
            break;
        }
    }

    response = malloc(AI_RESPONSE_BUF_SIZE);
    if (response == NULL) {
        fprintf(stderr, "[ai_bridge] 記憶體分配失敗。\n");
        return -1;
    }

    if (ai_post_chat(prompt, response, AI_RESPONSE_BUF_SIZE) != 0) {
        fprintf(stderr, "[ai_bridge] 無法連線本地 AI 模型 (%s)。\n", AI_API_BASE_URL);
        free(response);
        return -1;
    }

    content = ai_extract_content(response);
    free(response);
    if (content == NULL) {
        fprintf(stderr, "[ai_bridge] AI 回應格式異常。\n");
        return -1;
    }

    snprintf(out, out_size, "%s", content);
    free(content);
    return 0;
}
