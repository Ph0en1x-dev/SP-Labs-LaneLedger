#ifndef LANE_ZONES_H
#define LANE_ZONES_H
#include <stdbool.h>
#include <stdint.h>
typedef enum { ZONE_UNKNOWN, ZONE_FREE, ZONE_PRESENT } ZoneState;
typedef struct {
    uint16_t history[3];
    uint16_t filtered;
    uint8_t next, count;
    ZoneState state;
    bool latched;
} LaneZone;
typedef struct {
    LaneZone side[2];
    uint16_t proposed_mm, active_mm;
    bool locked;
} LaneZones;
void zones_offer_threshold(LaneZones *, uint16_t mm);
void zones_sample(LaneZones *, unsigned side, bool valid, uint16_t mm);
const char *zone_name(ZoneState);
#endif
