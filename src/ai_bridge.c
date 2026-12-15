#include "ai_bridge.h"
#include "config.h"

#include <stdio.h>

/*
 * TODO: 未來以 libcurl 發送 HTTP POST 至 AI_API_BASE_URL，
 *       並以 cJSON 解析模型回傳的 JSON。
 *       需設定 5 秒 Timeout；失敗時退回手動輸入，不得崩潰。
 */
int ai_parse_natural_language(const char *text, ParsedRecord *out)
{
    (void)text;
    (void)out;
    (void)AI_API_BASE_URL;
    (void)AI_MODEL_NAME;
    (void)AI_TIMEOUT_SECONDS;

    fprintf(stderr, "[ai_bridge] 自然語言記帳尚未實作，請改用手動輸入。\n");
    return -1;
}

int ai_financial_advice(const Ledger *ledger, char *out, size_t out_size)
{
    (void)ledger;

    if (out != NULL && out_size > 0) {
        out[0] = '\0';
    }

    fprintf(stderr, "[ai_bridge] AI 財務健檢尚未實作。\n");
    return -1;
}
