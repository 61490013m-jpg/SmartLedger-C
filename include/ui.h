#ifndef UI_H
#define UI_H

#include "ledger.h"

void ui_print_menu(void);
int ui_read_line(const char *prompt, char *buffer, size_t size);
int ui_read_int(const char *prompt, int *out);
int ui_read_double(const char *prompt, double *out);
void ui_print_records(const Ledger *ledger);
void ui_print_category_chart(const Ledger *ledger, double budget);
void ui_print_advice(const char *advice);

#endif /* UI_H */
