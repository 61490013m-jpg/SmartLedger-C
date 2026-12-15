#include "cJSON.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *cjson_strdup(const char *s)
{
    size_t len;
    char *copy;

    if (s == NULL) {
        return NULL;
    }
    len = strlen(s) + 1;
    copy = (char *)malloc(len);
    if (copy != NULL) {
        memcpy(copy, s, len);
    }
    return copy;
}

static cJSON *cjson_new_item(void)
{
    return (cJSON *)calloc(1, sizeof(cJSON));
}

static void cjson_append(cJSON *object, cJSON *item)
{
    cJSON *last;

    if (object->child == NULL) {
        object->child = item;
        return;
    }

    last = object->child;
    while (last->next != NULL) {
        last = last->next;
    }
    last->next = item;
    item->prev = last;
}

cJSON *cJSON_CreateObject(void)
{
    cJSON *item = cjson_new_item();
    if (item != NULL) {
        item->type = cJSON_Object;
    }
    return item;
}

cJSON *cJSON_CreateArray(void)
{
    cJSON *item = cjson_new_item();
    if (item != NULL) {
        item->type = cJSON_Array;
    }
    return item;
}

cJSON *cJSON_CreateString(const char *string)
{
    cJSON *item = cjson_new_item();

    if (item == NULL) {
        return NULL;
    }
    item->type = cJSON_String;
    item->valuestring = cjson_strdup(string != NULL ? string : "");
    if (item->valuestring == NULL) {
        free(item);
        return NULL;
    }
    return item;
}

cJSON *cJSON_CreateNumber(double number)
{
    cJSON *item = cjson_new_item();

    if (item == NULL) {
        return NULL;
    }
    item->type = cJSON_Number;
    item->valuedouble = number;
    item->valueint = (int)number;
    return item;
}

void cJSON_AddItemToObject(cJSON *object, const char *string, cJSON *item)
{
    char *name;

    if (object == NULL || item == NULL) {
        return;
    }

    name = cjson_strdup(string != NULL ? string : "");
    if (name == NULL) {
        return;
    }

    free(item->string);
    item->string = name;
    cjson_append(object, item);
}

void cJSON_AddItemToArray(cJSON *array, cJSON *item)
{
    if (array == NULL || item == NULL) {
        return;
    }
    cjson_append(array, item);
}

int cJSON_GetArraySize(const cJSON *array)
{
    const cJSON *child;
    int size = 0;

    if (array == NULL) {
        return 0;
    }

    child = array->child;
    while (child != NULL) {
        size++;
        child = child->next;
    }
    return size;
}

cJSON *cJSON_GetArrayItem(const cJSON *array, int index)
{
    cJSON *child;
    int i;

    if (array == NULL || index < 0) {
        return NULL;
    }

    child = array->child;
    for (i = 0; child != NULL && i < index; i++) {
        child = child->next;
    }
    return child;
}

cJSON *cJSON_GetObjectItem(const cJSON *object, const char *string)
{
    cJSON *child;

    if (object == NULL || string == NULL) {
        return NULL;
    }

    child = object->child;
    while (child != NULL) {
        if (child->string != NULL && strcmp(child->string, string) == 0) {
            return child;
        }
        child = child->next;
    }
    return NULL;
}

void cJSON_Delete(cJSON *item)
{
    cJSON *next;

    while (item != NULL) {
        next = item->next;
        if (item->child != NULL) {
            cJSON_Delete(item->child);
        }
        free(item->valuestring);
        free(item->string);
        free(item);
        item = next;
    }
}

typedef struct {
    const char *content;
    size_t length;
    size_t offset;
    int depth; /* 目前巢狀深度，防止惡意超深 JSON 造成堆疊溢位 */
} cjson_parse_ctx;

/* 巢狀深度上限：超過視為格式錯誤，避免遞迴解析時堆疊溢位 */
#define CJSON_MAX_DEPTH 100

static void skip_ws(cjson_parse_ctx *ctx)
{
    while (ctx->offset < ctx->length &&
           isspace((unsigned char)ctx->content[ctx->offset])) {
        ctx->offset++;
    }
}

/* 將 Unicode 碼點編碼為 UTF-8，寫入 out（至少 4 Bytes 空間），回傳寫入長度 */
static int utf8_encode(unsigned int cp, char *out)
{
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/* 讀取 4 位十六進位數字（\uXXXX），失敗回傳 0 */
static int parse_hex4(cjson_parse_ctx *ctx, unsigned int *out)
{
    unsigned int value = 0;
    int i;

    if (ctx->offset + 4 > ctx->length) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        char c = ctx->content[ctx->offset + (size_t)i];
        unsigned int digit;

        if (c >= '0' && c <= '9') {
            digit = (unsigned int)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = (unsigned int)(c - 'a' + 10u);
        } else if (c >= 'A' && c <= 'F') {
            digit = (unsigned int)(c - 'A' + 10u);
        } else {
            return 0;
        }
        value = value * 16u + digit;
    }
    ctx->offset += 4;
    *out = value;
    return 1;
}

static int parse_string(cjson_parse_ctx *ctx, char **out)
{
    size_t start;
    size_t pos = 0;
    char *buffer;

    if (ctx->offset >= ctx->length || ctx->content[ctx->offset] != '"') {
        return 0;
    }
    ctx->offset++;
    start = ctx->offset;

    buffer = (char *)malloc(ctx->length - start + 1);
    if (buffer == NULL) {
        return 0;
    }

    while (ctx->offset < ctx->length) {
        char c = ctx->content[ctx->offset++];

        if (c == '"') {
            buffer[pos] = '\0';
            *out = buffer;
            return 1;
        }

        /* JSON 字串內不可包含原始控制字元（U+0000 ~ U+001F） */
        if ((unsigned char)c < 0x20u) {
            goto fail;
        }

        if (c == '\\') {
            if (ctx->offset >= ctx->length) {
                break;
            }
            c = ctx->content[ctx->offset++];
            switch (c) {
            case '"':  buffer[pos++] = '"';  break;
            case '\\': buffer[pos++] = '\\'; break;
            case '/':  buffer[pos++] = '/';  break;
            case 'b':  buffer[pos++] = '\b'; break;
            case 'f':  buffer[pos++] = '\f'; break;
            case 'n':  buffer[pos++] = '\n'; break;
            case 'r':  buffer[pos++] = '\r'; break;
            case 't':  buffer[pos++] = '\t'; break;
            case 'u': {
                unsigned int cp;
                char utf8[4];
                int n;
                int i;

                if (!parse_hex4(ctx, &cp)) {
                    goto fail;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    /* 高代理項：必須緊接 \uDC00-\uDFFF 的低代理項 */
                    unsigned int lo;

                    if (ctx->offset + 6 > ctx->length ||
                        ctx->content[ctx->offset] != '\\' ||
                        ctx->content[ctx->offset + 1] != 'u') {
                        goto fail;
                    }
                    ctx->offset += 2;
                    if (!parse_hex4(ctx, &lo) ||
                        lo < 0xDC00u || lo > 0xDFFFu) {
                        goto fail;
                    }
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    goto fail; /* 孤立的低代理項 */
                }
                n = utf8_encode(cp, utf8);
                for (i = 0; i < n; i++) {
                    buffer[pos++] = utf8[i];
                }
                break;
            }
            default:
                goto fail; /* 未知的跳脫序列，依 JSON 規格視為格式錯誤 */
            }
        } else {
            buffer[pos++] = c;
        }
    }

fail:
    free(buffer);
    return 0;
}

static int parse_number(cjson_parse_ctx *ctx, double *out)
{
    size_t start = ctx->offset;
    size_t i = ctx->offset;
    char *end;
    double value;

    /* 負號（可選） */
    if (i < ctx->length && ctx->content[i] == '-') {
        i++;
    }

    /* 整數部：0 或 [1-9][0-9]*（禁止前導零，如 01） */
    if (i >= ctx->length) {
        return 0;
    }
    if (ctx->content[i] == '0') {
        i++;
    } else if (ctx->content[i] >= '1' && ctx->content[i] <= '9') {
        while (i < ctx->length && ctx->content[i] >= '0' && ctx->content[i] <= '9') {
            i++;
        }
    } else {
        return 0;
    }

    /* 小數部（可選）：. 後面至少一位數字 */
    if (i < ctx->length && ctx->content[i] == '.') {
        i++;
        if (i >= ctx->length || ctx->content[i] < '0' || ctx->content[i] > '9') {
            return 0;
        }
        while (i < ctx->length && ctx->content[i] >= '0' && ctx->content[i] <= '9') {
            i++;
        }
    }

    /* 指數部（可選）：e/E 後可帶正負號，至少一位數字 */
    if (i < ctx->length && (ctx->content[i] == 'e' || ctx->content[i] == 'E')) {
        i++;
        if (i < ctx->length && (ctx->content[i] == '+' || ctx->content[i] == '-')) {
            i++;
        }
        if (i >= ctx->length || ctx->content[i] < '0' || ctx->content[i] > '9') {
            return 0;
        }
        while (i < ctx->length && ctx->content[i] >= '0' && ctx->content[i] <= '9') {
            i++;
        }
    }

    errno = 0;
    value = strtod(ctx->content + start, &end);
    /* 文法驗證通過後 strtod 必須恰好消耗相同長度；ERANGE 代表溢位，一併拒絕 */
    if (end != ctx->content + i || errno == ERANGE) {
        return 0;
    }

    ctx->offset = i;
    *out = value;
    return 1;
}

static int parse_literal(cjson_parse_ctx *ctx, const char *literal)
{
    size_t len = strlen(literal);

    if (ctx->offset + len > ctx->length) {
        return 0;
    }
    if (memcmp(ctx->content + ctx->offset, literal, len) != 0) {
        return 0;
    }

    ctx->offset += len;
    return 1;
}

static cJSON *parse_value(cjson_parse_ctx *ctx);
static cJSON *parse_object(cjson_parse_ctx *ctx);
static cJSON *parse_array(cjson_parse_ctx *ctx);

static cJSON *parse_object(cjson_parse_ctx *ctx)
{
    cJSON *object = cJSON_CreateObject();
    int ok = 0;

    if (object == NULL || ctx->depth >= CJSON_MAX_DEPTH) {
        cJSON_Delete(object);
        return NULL;
    }
    ctx->depth++;

    ctx->offset++; /* '{' */
    skip_ws(ctx);

    if (ctx->offset < ctx->length && ctx->content[ctx->offset] == '}') {
        ctx->offset++;
        ok = 1;
    } else {
        for (;;) {
            char *key = NULL;
            cJSON *value = NULL;

            skip_ws(ctx);
            if (!parse_string(ctx, &key)) {
                goto done;
            }

            skip_ws(ctx);
            if (ctx->offset >= ctx->length || ctx->content[ctx->offset] != ':') {
                free(key);
                goto done;
            }
            ctx->offset++;
            skip_ws(ctx);

            value = parse_value(ctx);
            if (value == NULL) {
                free(key);
                goto done;
            }

            value->string = key;
            cjson_append(object, value);

            skip_ws(ctx);
            if (ctx->offset >= ctx->length) {
                goto done;
            }
            if (ctx->content[ctx->offset] == ',') {
                ctx->offset++;
                continue;
            }
            if (ctx->content[ctx->offset] == '}') {
                ctx->offset++;
                ok = 1;
            }
            goto done;
        }
    }

done:
    ctx->depth--;
    if (!ok) {
        cJSON_Delete(object);
        return NULL;
    }
    return object;
}

static cJSON *parse_array(cjson_parse_ctx *ctx)
{
    cJSON *array = cJSON_CreateArray();
    int ok = 0;

    if (array == NULL || ctx->depth >= CJSON_MAX_DEPTH) {
        cJSON_Delete(array);
        return NULL;
    }
    ctx->depth++;

    ctx->offset++; /* '[' */
    skip_ws(ctx);

    if (ctx->offset < ctx->length && ctx->content[ctx->offset] == ']') {
        ctx->offset++;
        ok = 1;
    } else {
        for (;;) {
            cJSON *value;

            skip_ws(ctx);
            value = parse_value(ctx);
            if (value == NULL) {
                goto done;
            }
            cjson_append(array, value);

            skip_ws(ctx);
            if (ctx->offset >= ctx->length) {
                goto done;
            }
            if (ctx->content[ctx->offset] == ',') {
                ctx->offset++;
                continue;
            }
            if (ctx->content[ctx->offset] == ']') {
                ctx->offset++;
                ok = 1;
            }
            goto done;
        }
    }

done:
    ctx->depth--;
    if (!ok) {
        cJSON_Delete(array);
        return NULL;
    }
    return array;
}

/* 解析任何型別的 JSON 值（物件、陣列、字串、數字、true/false/null） */
static cJSON *parse_value(cjson_parse_ctx *ctx)
{
    if (ctx->offset >= ctx->length) {
        return NULL;
    }

    switch (ctx->content[ctx->offset]) {
    case '"': {
        char *text = NULL;
        cJSON *item;

        if (!parse_string(ctx, &text)) {
            return NULL;
        }
        item = cJSON_CreateString(text);
        free(text);
        return item;
    }
    case '-':
    case '0': case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8': case '9': {
        double number;
        cJSON *item;

        if (!parse_number(ctx, &number)) {
            return NULL;
        }
        item = cJSON_CreateNumber(number);
        return item;
    }
    case '{':
        return parse_object(ctx);
    case '[':
        return parse_array(ctx);
    case 't':
        if (parse_literal(ctx, "true")) {
            cJSON *item = cjson_new_item();
            if (item != NULL) {
                item->type = cJSON_True;
            }
            return item;
        }
        return NULL;
    case 'f':
        if (parse_literal(ctx, "false")) {
            cJSON *item = cjson_new_item();
            if (item != NULL) {
                item->type = cJSON_False;
            }
            return item;
        }
        return NULL;
    case 'n':
        if (parse_literal(ctx, "null")) {
            cJSON *item = cjson_new_item();
            if (item != NULL) {
                item->type = cJSON_NULL;
            }
            return item;
        }
        return NULL;
    default:
        return NULL;
    }
}

cJSON *cJSON_Parse(const char *value)
{
    cjson_parse_ctx ctx;
    cJSON *item;

    if (value == NULL) {
        return NULL;
    }

    ctx.content = value;
    ctx.length = strlen(value);
    ctx.offset = 0;
    ctx.depth = 0;

    skip_ws(&ctx);
    item = parse_value(&ctx);
    if (item == NULL) {
        return NULL;
    }

    skip_ws(&ctx);
    if (ctx.offset != ctx.length) {
        cJSON_Delete(item);
        return NULL;
    }
    return item;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} cjson_buf;

static int buf_reserve(cjson_buf *buf, size_t extra)
{
    size_t needed;
    size_t new_cap;
    char *tmp;

    if (extra > (size_t)-1 - buf->len - 1) {
        return 0;
    }
    needed = buf->len + extra + 1;
    if (needed <= buf->cap) {
        return 1;
    }

    new_cap = (buf->cap == 0) ? 64 : buf->cap;
    while (new_cap < needed) {
        if (new_cap > (size_t)-1 / 2) {
            new_cap = needed;
            break;
        }
        new_cap *= 2;
    }

    tmp = (char *)realloc(buf->data, new_cap);
    if (tmp == NULL) {
        return 0;
    }
    buf->data = tmp;
    buf->cap = new_cap;
    return 1;
}

static int buf_append(cjson_buf *buf, const char *text, size_t len)
{
    if (!buf_reserve(buf, len)) {
        return 0;
    }
    memcpy(buf->data + buf->len, text, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return 1;
}

static int print_string(cjson_buf *buf, const char *text)
{
    const unsigned char *p;
    char escaped[8];

    if (!buf_append(buf, "\"", 1)) {
        return 0;
    }

    for (p = (const unsigned char *)text; *p != '\0'; ++p) {
        switch (*p) {
        case '"':
            if (!buf_append(buf, "\\\"", 2)) return 0;
            break;
        case '\\':
            if (!buf_append(buf, "\\\\", 2)) return 0;
            break;
        case '\n':
            if (!buf_append(buf, "\\n", 2)) return 0;
            break;
        case '\r':
            if (!buf_append(buf, "\\r", 2)) return 0;
            break;
        case '\t':
            if (!buf_append(buf, "\\t", 2)) return 0;
            break;
        case '\b':
            if (!buf_append(buf, "\\b", 2)) return 0;
            break;
        case '\f':
            if (!buf_append(buf, "\\f", 2)) return 0;
            break;
        default:
            if (*p < 0x20) {
                int n = snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned int)*p);
                if (n < 0 || (size_t)n >= sizeof(escaped)) {
                    return 0;
                }
                if (!buf_append(buf, escaped, (size_t)n)) return 0;
            } else if (!buf_append(buf, (const char *)p, 1)) {
                return 0;
            }
            break;
        }
    }

    return buf_append(buf, "\"", 1);
}

static int print_item(cjson_buf *buf, const cJSON *item)
{
    cJSON *child;
    int first;

    if (item == NULL) {
        return buf_append(buf, "null", 4);
    }

    switch (item->type) {
    case cJSON_NULL:
        return buf_append(buf, "null", 4);
    case cJSON_False:
        return buf_append(buf, "false", 5);
    case cJSON_True:
        return buf_append(buf, "true", 4);
    case cJSON_Number: {
        char number[64];
        int n = snprintf(number, sizeof(number), "%g", item->valuedouble);
        if (n < 0 || (size_t)n >= sizeof(number)) {
            return 0;
        }
        return buf_append(buf, number, (size_t)n);
    }
    case cJSON_String:
        return print_string(buf, item->valuestring != NULL ? item->valuestring : "");
    case cJSON_Array:
        if (!buf_append(buf, "[", 1)) return 0;
        child = item->child;
        first = 1;
        while (child != NULL) {
            if (!first && !buf_append(buf, ",", 1)) return 0;
            first = 0;
            if (!print_item(buf, child)) return 0;
            child = child->next;
        }
        return buf_append(buf, "]", 1);
    case cJSON_Object:
        if (!buf_append(buf, "{", 1)) return 0;
        child = item->child;
        first = 1;
        while (child != NULL) {
            if (!first && !buf_append(buf, ",", 1)) return 0;
            first = 0;
            if (!print_string(buf, child->string != NULL ? child->string : "")) return 0;
            if (!buf_append(buf, ":", 1)) return 0;
            if (!print_item(buf, child)) return 0;
            child = child->next;
        }
        return buf_append(buf, "}", 1);
    default:
        return buf_append(buf, "null", 4);
    }
}

char *cJSON_Print(const cJSON *item)
{
    cjson_buf buf = {NULL, 0, 0};

    if (!print_item(&buf, item)) {
        free(buf.data);
        return NULL;
    }
    return buf.data;
}
