#ifndef WHEEL_H
#define WHEEL_H

/* 決策轉盤：可自訂選項清單，以 C 語言實作核心random選取邏輯。
   選項以純文字檔 data/wheel_options.txt 儲存（一行一個），
   便於 CLI 與 Web 版（經 subprocess 呼叫本程式）共用。 */

#define WHEEL_MAX_OPTIONS 20   /* 轉盤最多選項數 */
#define WHEEL_MAX_LEN     64   /* 單一選項最長位元組數（UTF-8） */

/* 預設選項：未建立選項檔或重設時使用 */
#define WHEEL_DEFAULT_COUNT 6
extern const char *WHEEL_DEFAULTS[WHEEL_DEFAULT_COUNT];

/* 載入選項：優先讀 data/wheel_options.txt，
   檔案不存在或內容非法時改用預設選項（回傳 0）。
   *count 輸出實際選項數（≤ WHEEL_MAX_OPTIONS）。 */
int wheel_load(char options[][WHEEL_MAX_LEN], int *count);

/* 將選項清單寫回 data/wheel_options.txt（失敗回非 0）。 */
int wheel_save(char options[][WHEEL_MAX_LEN], int count);

/* 以 '|' 分隔的參數字串解析選項（供非互動模式 spin 使用），
   回傳選項數；超過上限或單項過長時截斷／忽略。 */
int wheel_parse_inline(const char *raw,
                       char options[][WHEEL_MAX_LEN], int max);

/* 隨機選出一個選項的索引（0 ≤ idx < count）。 */
int wheel_spin(int count);

#endif /* WHEEL_H */