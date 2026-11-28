#ifndef LANE_JOURNAL_H
#define LANE_JOURNAL_H
#include "passage.h"
#include <stddef.h>
#define JOURNAL_BYTES 4096U
#define JOURNAL_RECORD_BYTES 32U
#define JOURNAL_SLOTS (JOURNAL_BYTES/JOURNAL_RECORD_BYTES)
typedef struct {
    void *ctx;
    bool (*read)(void *, unsigned offset, uint8_t *, size_t);
    bool (*program)(void *, unsigned offset, const uint8_t *, size_t);
} JournalIO;
typedef struct {
    JournalIO io;
    uint32_t next_id;
    unsigned next_slot, count, damaged;
} Journal;
uint32_t journal_crc(const uint8_t *, size_t);
bool journal_open(Journal *, JournalIO);
bool journal_prepare(Journal *, Passage *, uint8_t bytes[32], unsigned *slot);
bool journal_append(Journal *, Passage *);
bool journal_get(const Journal *, unsigned slot, Passage *);
#endif
