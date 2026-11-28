#include "lane_os.h"
#include "main.h"
#include <stdio.h>
#ifdef LANE_QP
#include "lane_text.h"
#define printf lane_print
#endif
static volatile uint32_t switches, tick_calls;
static volatile unsigned scheduler_started;
static void *last_task;
static TaskStatus_t report_tasks[8];
static TaskHandle_t zone_handle,bmp_handle,output_handle;
void lane_os_register(TaskHandle_t zones,TaskHandle_t bmp,TaskHandle_t io)
{ zone_handle=zones;bmp_handle=bmp;output_handle=io; }
uint32_t lane_runtime(void) { return HAL_GetTick(); }
uint16_t lane_short_timer(void) { return (uint16_t)TIM3->CNT; }
void lane_trace(void *task)
{
    ++switches;
#if LANE_DIAG == 0
    unsigned tag=task==zone_handle?1:task==bmp_handle?2:task==output_handle?3:0;
    uint32_t mask=GPIO_PIN_3|GPIO_PIN_6|GPIO_PIN_7;
    uint32_t bits=((tag&1U)?GPIO_PIN_3:0)|((tag&2U)?GPIO_PIN_6:0);
    GPIOB->BSRR=((mask&~bits)<<16)|bits;
#else
    if (task!=last_task) { GPIOB->ODR^=GPIO_PIN_6;last_task=task; }
#endif
}
void lane_os_init(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();
    TIM3->PSC=47;TIM3->ARR=65535;TIM3->EGR=TIM_EGR_UG;TIM3->CR1=TIM_CR1_CEN;
    GPIO_InitTypeDef pins={.Pin=GPIO_PIN_3|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7,
        .Mode=GPIO_MODE_OUTPUT_PP,.Pull=GPIO_NOPULL,.Speed=GPIO_SPEED_FREQ_HIGH};
    HAL_GPIO_Init(GPIOB,&pins);
}
/* Override port setup without changing the HAL frequency or SysTick-us baseline. */
void vPortSetupTimerInterrupt(void)
{
    SysTick->LOAD=SystemCoreClock/1000U-1U;SysTick->VAL=0;
    SysTick->CTRL=SysTick_CTRL_CLKSOURCE_Msk|SysTick_CTRL_TICKINT_Msk|SysTick_CTRL_ENABLE_Msk;
    scheduler_started=1;
}
void lane_os_systick(void)
{
    extern void lane_kernel_tick(void);
    static unsigned divider;
    if (!scheduler_started) return;
    if (++divider>=1000U/configTICK_RATE_HZ) {
        divider=0;++tick_calls;GPIOB->BSRR=GPIO_PIN_5;
        lane_kernel_tick();GPIOB->BSRR=(uint32_t)GPIO_PIN_5<<16;
    }
}
unsigned lane_os_load(void)
{
    TaskStatus_t *tasks=report_tasks;uint32_t total=0,idle=0;
    UBaseType_t count=uxTaskGetSystemState(tasks,8,&total);
    for (unsigned i=0;i<count;++i) if (tasks[i].uxBasePriority==0) idle+=tasks[i].ulRunTimeCounter;
    return total?(unsigned)(((uint64_t)(total-idle)*1000U)/total):0;
}
void lane_os_report(void)
{
    TaskStatus_t *tasks=report_tasks;
    uint32_t total=0;
    UBaseType_t count=uxTaskGetSystemState(tasks,8,&total);
    for (unsigned i=0;i<count;++i)
        printf("TASK name=%s priority=%lu state=%u runtime_ms=%lu free_words=%u total_ms=%lu\r\n",
            tasks[i].pcTaskName,(unsigned long)tasks[i].uxCurrentPriority,
            (unsigned)tasks[i].eCurrentState,(unsigned long)tasks[i].ulRunTimeCounter,
            (unsigned)tasks[i].usStackHighWaterMark,(unsigned long)total);
#ifdef LANE_QP
    printf("OS tick_hz=%u tick_calls=%lu switches=%lu heap_total=0 heap_free=0 heap_min=0\r\n",
        (unsigned)configTICK_RATE_HZ,(unsigned long)tick_calls,(unsigned long)switches);
#else
    printf("OS tick_hz=%u tick_calls=%lu switches=%lu heap_total=%u heap_free=%u heap_min=%u\r\n",
        (unsigned)configTICK_RATE_HZ,(unsigned long)tick_calls,(unsigned long)switches,
        (unsigned)configTOTAL_HEAP_SIZE,(unsigned)xPortGetFreeHeapSize(),
        (unsigned)xPortGetMinimumEverFreeHeapSize());
#endif
}
void lane_assert(const char *file,unsigned line)
{
    (void)file;printf("FATAL assert line=%u\r\n",line);taskDISABLE_INTERRUPTS();for (;;) {}
}
void vApplicationStackOverflowHook(TaskHandle_t task,char *name)
{
    (void)task;printf("FATAL stack name=%s\r\n",name);taskDISABLE_INTERRUPTS();for (;;) {}
}
void vApplicationMallocFailedHook(void)
{
    printf("FATAL malloc heap=%u free=%u\r\n",(unsigned)configTOTAL_HEAP_SIZE,
        (unsigned)xPortGetFreeHeapSize());taskDISABLE_INTERRUPTS();for (;;) {}
}
