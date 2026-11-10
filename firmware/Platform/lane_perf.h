#ifndef LANE_PERF_H
#define LANE_PERF_H
#include <stdint.h>
typedef struct { uint32_t n,min,max; uint64_t sum; } LaneStat;
typedef struct { uint32_t last,late_max,missed; LaneStat interval; } LanePeriod;
uint32_t lane_now_us(void);
void lane_stat_add(LaneStat *,uint32_t);
void lane_release(LanePeriod *,uint32_t now,uint32_t period_us);
void lane_stack_paint(void);
uint32_t lane_stack_used(void);
#endif
