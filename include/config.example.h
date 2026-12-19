#ifndef CONFIG_EXAMPLE_H
#define CONFIG_EXAMPLE_H

/*
 * 本地端 OpenAI 相容 API 設定範本。
 * 使用方式：cp include/config.example.h include/config.h
 * 然後依實際環境修改以下巨集。
 */
#define AI_API_BASE_URL "http://127.0.0.1:8080/v1/chat/completions"
#define AI_MODEL_NAME   "local-model"
#define AI_TIMEOUT_SECONDS 5L
/* API 金鑰（預設空字串＝不送 Authorization 標頭，供本機免驗證模型使用）。
 * 若老師／單位的模型服務需要金鑰，請填入金鑰字串（僅放 config.h，勿提交）。 */
#define AI_API_KEY ""

#endif /* CONFIG_EXAMPLE_H */
