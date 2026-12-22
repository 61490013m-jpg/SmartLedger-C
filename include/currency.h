#ifndef CURRENCY_H
#define CURRENCY_H

/* ======================================================================
 * 多幣別匯率換算模組
 *
 * 匯率來源：open.er-api.com（免費、免金鑰），以 USD 為基準。
 * 離線安全：線上取得失敗時退回本機快取 data/rates_cache.json；
 *           兩者皆失敗回傳 -1，呼叫端须提示使用者，嚴禁崩潰。
 * ====================================================================== */

#define CURRENCY_COUNT 10

typedef struct {
    double rates[CURRENCY_COUNT]; /* 每 1 美元可換得的各幣別單位；0.0＝不可用 */
    char source[8];               /* "live"＝線上取得、"cache"＝本機快取 */
    int ok;                       /* 1＝資料可用 */
} RateTable;

/* 支援的幣別代碼與繁中名稱（固定順序，索引即 rates 的索引） */
extern const char *CURRENCY_CODES[CURRENCY_COUNT];
extern const char *CURRENCY_NAMES[CURRENCY_COUNT];

/* 載入匯率：先試線上取得並更新快取，失敗時改用本機快取。
   成功回傳 0（含快取 fallback），失敗回傳 -1。 */
int currency_load(RateTable *tbl);

/* 依幣別代碼（大小寫不拘）查索引；找不到回傳 -1 */
int currency_find(const char *code);

/* 將 amount 由 from_code 換算為 to_code，結果存入 out。
   成功回傳 0；幣別不支援或匯率不可用回傳 -1。 */
int currency_convert(const RateTable *tbl, double amount,
                     const char *from_code, const char *to_code,
                     double *out);

/* 將匯率寫入本機快取 data/rates_cache.json（線上成功後自動呼叫） */
int currency_save_cache(const double rates[CURRENCY_COUNT]);

#endif /* CURRENCY_H */