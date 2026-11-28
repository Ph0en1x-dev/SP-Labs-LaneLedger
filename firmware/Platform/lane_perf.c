#include "lane_perf.h"
#include "main.h"
uint32_t lane_now_us(void)
{
#ifdef LANE_RTOS
    return HAL_GetTick()*1000U; /* Atomic ms; sub-ms truth is native VCD. */
#else
    uint32_t before,after,ticks;
    do { before=HAL_GetTick(); ticks=SysTick->VAL; after=HAL_GetTick(); }
    while (before!=after);
    return before*1000U + (SysTick->LOAD-ticks)/((SysTick->LOAD+1U)/1000U);
#endif
}
void lane_stat_add(LaneStat *s,uint32_t value)
{
    if (!s->n || value<s->min) s->min=value;
    if (value>s->max) s->max=value;
    ++s->n; s->sum+=value;
}
void lane_release(LanePeriod *s,uint32_t now,uint32_t period)
{
    if (s->last) {
        uint32_t dt=now-s->last;
        lane_stat_add(&s->interval,dt);
        if (dt>period && dt-period>s->late_max) s->late_max=dt-period;
        if (dt>=2U*period) s->missed+=dt/period-1U;
    }
    s->last=now;
}
extern uint32_t _estack,_Min_Stack_Size;
void lane_stack_paint(void)
{
    uint32_t *p=(uint32_t *)((uintptr_t)&_estack-(uintptr_t)&_Min_Stack_Size);
    uint32_t *limit=(uint32_t *)__get_MSP()-32;
    while (p<limit) *p++=0xdeadbeefU;
}
uint32_t lane_stack_used(void)
{
    uint32_t *p=(uint32_t *)((uintptr_t)&_estack-(uintptr_t)&_Min_Stack_Size);
    while (p<&_estack && *p==0xdeadbeefU) ++p;
    return (uintptr_t)&_estack-(uintptr_t)p;
}
