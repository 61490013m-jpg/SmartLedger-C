#ifndef UI_H
#define UI_H

#include <stddef.h>

#include "ledger.h"

/* ---- 橫幅與總覽 ---- */
void ui_print_banner(void);
void ui_print_dashboard(const Ledger *ledger);
void ui_print_menu(void);

/* ---- 安全輸入（一律 fgets + strtol/strtod，嚴禁裸 scanf） ---- */
int ui_read_line(const char *prompt, char *buffer, size_t size);
int ui_read_int(const char *prompt, int *out);
int ui_read_double(const char *prompt, double *out);
/* 含預設值版本：空白輸入直接採用 fallback；無效輸入提示重試；
   成功回傳 0，EOF 回傳 -1 */
int ui_read_int_default(const char *prompt, int fallback, int *out);
int ui_read_double_default(const char *prompt, double fallback, double *out);
/* yes/no 確認：空白輸入以 default_yes 為準；
   回傳 1（是）、0（否）、-1（EOF） */
int ui_confirm(const char *prompt, int default_yes);

/* 分類快速選單（依傳入的分類清單編號、0 自訂）；成功回傳 0，EOF 回傳 -1 */
int ui_pick_category(const char *const *categories, size_t count,
                     char *out, size_t size);
/* 付款方式選單（1 現金、2 銀行、3 信用卡，亦可直接輸入名稱）；
   空白輸入採用 def；成功回傳 0，EOF 回傳 -1 */
int ui_pick_payment(char *out, size_t size, const char *def);

/* ---- 顯示 ---- */
void ui_print_records(const Ledger *ledger);
void ui_print_category_chart(const Ledger *ledger, double budget);
void ui_print_advice(const char *advice);
/* 月度統計表（月份、收入、支出、結餘） */
void ui_print_monthly_stats(const MonthlyStat *stats, size_t count);
/* 分類清單（含編號，供分類管理選單顯示） */
void ui_print_categories(const char *const *categories, size_t count);
/* 單筆紀錄預覽（快速記帳確認用） */
void ui_print_record_preview(const char *date, int type,
                             const char *category, double amount,
                             const char *note, const char *payment);

/* ---- 工具：UTF-8 顯示寬度（CJK 全形字計 2 欄），供對齊與截斷 ---- */
size_t ui_display_width(const char *s);

#endif /* UI_H */
