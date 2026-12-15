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
} cjson_parse_ctx;

static void skip_ws(cjson_parse_ctx *ctx)
{
    while (ctx->offset < ctx->length &&
           isspace((unsigned char)ctx->content[ctx->offset])) {
        ctx->offset++;
    }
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
            default:   buffer[pos++] = c;    break;
            }
        } else {
            buffer[pos++] = c;
        }
    }

    free(buffer);
    return 0;
}

static int parse_number(cjson_parse_ctx *ctx, double *out)
{
    char *end;
    double value;

    errno = 0;
    value = strtod(ctx->content + ctx->offset, &end);
    if (end == ctx->content + ctx->offset || errno != 0) {
        return 0;
    }

    ctx->offset = (size_t)(end - ctx->content);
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

static cJSON *parse_object(cjson_parse_ctx *ctx)
{
    cJSON *object = cJSON_CreateObject();

    if (object == NULL) {
        return NULL;
    }

    ctx->offset++; /* '{' */
    skip_ws(ctx);

    if (ctx->offset < ctx->length && ctx->content[ctx->offset] == '}') {
        ctx->offset++;
        return object;
    }

    for (;;) {
        char *key = NULL;
        cJSON *value = NULL;
        char c;

        skip_ws(ctx);
        if (!parse_string(ctx, &key)) {
            goto fail;
        }

        skip_ws(ctx);
        if (ctx->offset >= ctx->length || ctx->content[ctx->offset] != ':') {
            free(key);
            goto fail;
        }
        ctx->offset++;
        skip_ws(ctx);

        if (ctx->offset >= ctx->length) {
            free(key);
            goto fail;
        }

        c = ctx->content[ctx->offset];
        if (c == '"') {
            char *text = NULL;
            if (!parse_string(ctx, &text)) {
                free(key);
                goto fail;
            }
            value = cJSON_CreateString(text);
            free(text);
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            double number;
            if (!parse_number(ctx, &number)) {
                free(key);
                goto fail;
            }
            value = cJSON_CreateNumber(number);
        } else if (parse_literal(ctx, "true")) {
            value = cjson_new_item();
            if (value != NULL) {
                value->type = cJSON_True;
            }
        } else if (parse_literal(ctx, "false")) {
            value = cjson_new_item();
            if (value != NULL) {
                value->type = cJSON_False;
            }
        } else if (parse_literal(ctx, "null")) {
            value = cjson_new_item();
            if (value != NULL) {
                value->type = cJSON_NULL;
            }
        } else {
            free(key);
            goto fail;
        }

        if (value == NULL) {
            free(key);
            goto fail;
        }

        value->string = key;
        cjson_append(object, value);

        skip_ws(ctx);
        if (ctx->offset >= ctx->length) {
            goto fail;
        }
        if (ctx->content[ctx->offset] == ',') {
            ctx->offset++;
            continue;
        }
        if (ctx->content[ctx->offset] == '}') {
            ctx->offset++;
            return object;
        }
        goto fail;
    }

fail:
    cJSON_Delete(object);
    return NULL;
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

    skip_ws(&ctx);
    if (ctx.offset >= ctx.length || ctx.content[ctx.offset] != '{') {
        return NULL; /* 本精簡版僅解析物件 */
    }

    item = parse_object(&ctx);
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
