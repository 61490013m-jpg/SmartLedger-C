#include "ledger.h"
#include "ui.h"

#include <stdio.h>

int main(void)
{
    Ledger ledger;
    int running = 1;

    ledger_init(&ledger);
    (void)ledger_load_csv(&ledger, "data/sample.csv");

    while (running) {
        int choice = 0;

        ui_print_menu();
        if (ui_read_int("請選擇操作：", &choice) != 0) {
            break;
        }

        switch (choice) {
        case 0:
            running = 0;
            break;
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
            printf("[main] 功能尚未實作，目前為可編譯骨架。\n");
            break;
        default:
            printf("[main] 無效選項，請重新輸入。\n");
            break;
        }
    }

    (void)ledger_save_csv(&ledger, "data/records.csv");
    ledger_free(&ledger);
    return 0;
}
