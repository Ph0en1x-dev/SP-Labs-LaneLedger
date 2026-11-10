#ifndef LANE_PASSAGE_H
#define LANE_PASSAGE_H
#include <stdbool.h>
#include <stdint.h>
typedef enum { PASS_COMPLETE=1, PASS_AMBIGUOUS, PASS_RETURN, PASS_ECHO,
               PASS_TIMEOUT, PASS_SEQUENCE } PassageKind;
typedef struct {
    uint32_t id, a_ms, b_ms, transit_ms;
    uint8_t direction, valid, kind;
} Passage;
typedef struct {
    uint32_t began_ms, a_ms, b_ms, ab_count, ba_count;
    uint8_t phase, previous, valid;
    bool armed;
} PassageTracker;
bool passage_observe(PassageTracker *, uint32_t now_ms, bool known,
                     uint8_t occupied_mask, Passage *);
const char *passage_kind(unsigned);
#endif
