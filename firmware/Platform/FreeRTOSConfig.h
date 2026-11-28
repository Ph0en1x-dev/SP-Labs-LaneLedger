#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H
#include <stdint.h>
extern uint32_t SystemCoreClock;
void lane_assert(const char *, unsigned);
void lane_trace(void *);
uint32_t lane_runtime(void);
#define configCPU_CLOCK_HZ SystemCoreClock
#define configTICK_RATE_HZ LANE_TICK_HZ
#define configENABLE_MPU 0
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configMAX_PRIORITIES 5
#define configMINIMAL_STACK_SIZE 128
#define configMAX_TASK_NAME_LEN 12
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD 1
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 0
#define configUSE_COUNTING_SEMAPHORES 0
#define configQUEUE_REGISTRY_SIZE 0
#define configUSE_TIMERS 0
#ifdef LANE_QP
#define configSTACK_DEPTH_TYPE uint32_t
#define configKERNEL_PROVIDED_STATIC_MEMORY 0
#define configSUPPORT_STATIC_ALLOCATION 1
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#else
#define configSUPPORT_STATIC_ALLOCATION 0
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#endif
#ifndef LANE_HEAP_BYTES
#if LANE_DIAG == 6
#define LANE_HEAP_BYTES 128
#else
#define LANE_HEAP_BYTES 5632
#endif
#endif
#define configTOTAL_HEAP_SIZE LANE_HEAP_BYTES
#define configUSE_NEWLIB_REENTRANT 0
#define configUSE_MALLOC_FAILED_HOOK 1
#ifndef LANE_STACK_CHECK
#if LANE_DIAG == 5
#define LANE_STACK_CHECK 0
#else
#define LANE_STACK_CHECK 2
#endif
#endif
#define configCHECK_FOR_STACK_OVERFLOW LANE_STACK_CHECK
#define configUSE_IDLE_HOOK 0
#ifdef LANE_QP
#define configUSE_TICK_HOOK 1
#else
#define configUSE_TICK_HOOK 0
#endif
#define configUSE_TRACE_FACILITY 1
#define configGENERATE_RUN_TIME_STATS 1
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() ((void)0)
#define portGET_RUN_TIME_COUNTER_VALUE() lane_runtime()
#define traceTASK_SWITCHED_IN() lane_trace((void *)pxCurrentTCB)
#define configASSERT(x) do { if (!(x)) lane_assert(__FILE__,__LINE__); } while (0)
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_vTaskSuspend 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetSchedulerState 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_vTaskPrioritySet 1
/* Keep our 1 kHz HAL tick; dispatch this renamed kernel handler at tick rate. */
#define SysTick_Handler lane_kernel_tick
#endif
