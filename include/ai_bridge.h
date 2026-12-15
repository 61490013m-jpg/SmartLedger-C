#ifndef AI_BRIDGE_H
#define AI_BRIDGE_H

#include "ledger.h"

typedef struct {
    char date[12];
    RecordType type;
    char category[32];
    double amount;
    char note[128];
} ParsedRecord;

int ai_parse_natural_language(const char *text, ParsedRecord *out);
int ai_financial_advice(const Ledger *ledger, char *out, size_t out_size);

#endif /* AI_BRIDGE_H */
