#include "zones.h"

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c)
{
    if (a > b) { uint16_t tmp = a; a = b; b = tmp; }
    if (b > c) b = c;
    return a > b ? a : b;
}

void zones_offer_threshold(LaneZones *z, uint16_t mm)
{
    z->proposed_mm = mm;
    if (!z->locked) z->active_mm = mm;
}

void zones_sample(LaneZones *z, unsigned side, bool valid, uint16_t mm)
{
    LaneZone *s = &z->side[side];
    if (!valid) {
        s->count = s->next = 0;
        s->state = ZONE_UNKNOWN;
        s->filtered = 0;
        return;
    }
    s->history[s->next] = mm;
    s->next = (uint8_t)((s->next + 1U) % 3U);
    if (s->count < 3U) ++s->count;
    if (s->count < 3U) return;
    s->filtered = median3(s->history[0], s->history[1], s->history[2]);
    if (s->filtered <= z->active_mm) s->latched = true;
    else if (s->filtered >= z->active_mm + 80U) s->latched = false;
    s->state = s->latched ? ZONE_PRESENT : ZONE_FREE;

    if (s->state == ZONE_PRESENT) z->locked = true;
    if (z->side[0].state == ZONE_FREE && z->side[1].state == ZONE_FREE) {
        z->locked = false;
        z->active_mm = z->proposed_mm;
    }
}

const char *zone_name(ZoneState state)
{
    return state == ZONE_PRESENT ? "present" : state == ZONE_FREE ? "free" : "unknown";
}
