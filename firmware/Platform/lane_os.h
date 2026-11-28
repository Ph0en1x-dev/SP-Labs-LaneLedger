#ifndef LANE_OS_H
#define LANE_OS_H
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
/* The port's alias is private to its translation unit. */
#undef SysTick_Handler
void lane_os_systick(void);
void lane_os_init(void);
void lane_os_report(void);
unsigned lane_os_load(void);
void lane_os_register(TaskHandle_t,TaskHandle_t,TaskHandle_t);
void lane_os_diagnostic(void);
uint16_t lane_short_timer(void);
#endif
