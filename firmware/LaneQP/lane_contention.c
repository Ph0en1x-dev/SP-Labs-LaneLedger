/* Diagnostic replay of the product with and without shared bus exclusion.
 * The input and payload stay identical. No application state is duplicated. */
#include "lane_os.h"
#include "main.h"
#include "lane_sensors.h"
#include "qpc.h"
#include "lane_text.h"
static StaticSemaphore_t diagnostic_storage;
static SemaphoreHandle_t diagnostic_mutex;
static uint32_t waits, longest_wait, total_wait;
static void contention_init(void)
{
    lane_os_init();
    diagnostic_mutex=xSemaphoreCreateMutexStatic(&diagnostic_storage);
    configASSERT(diagnostic_mutex);
}
static Io timed_start(Bmp const *bmp)
{
    uint32_t begin=HAL_GetTick();
    if (LANE_EXPERIMENT==15) xSemaphoreTake(diagnostic_mutex,portMAX_DELAY);
    uint32_t dt=HAL_GetTick()-begin;
    if (dt>longest_wait) longest_wait=dt;
    ++waits;total_wait+=dt;
    Io rc=bmp_start(bmp);
    if (LANE_EXPERIMENT==15) xSemaphoreGive(diagnostic_mutex);
    return rc;
}
static void diagnostic_pin(GPIO_TypeDef *port,uint16_t pins,GPIO_PinState level)
{
    if (LANE_EXPERIMENT==15 && port==GPIOA && pins==GPIO_PIN_10 && level==GPIO_PIN_SET)
        xSemaphoreTake(diagnostic_mutex,portMAX_DELAY);
    HAL_GPIO_WritePin(port,pins,level);
    if (LANE_EXPERIMENT==15 && port==GPIOA && pins==GPIO_PIN_10 && level==GPIO_PIN_RESET)
        xSemaphoreGive(diagnostic_mutex);
}
static uint16_t contention_snapshot(uint_fast8_t p)
{
    lane_print("BUS_WAIT n=%lu max_ms=%lu sum_ms=%lu mutex=%u\r\n",
      (unsigned long)waits,(unsigned long)longest_wait,(unsigned long)total_wait,LANE_EXPERIMENT==15);
    return QF_getPoolMin(p);
}
#define lane_os_init contention_init
#define bmp_start timed_start
#define HAL_GPIO_WritePin diagnostic_pin
#define QF_getPoolMin contention_snapshot
#include "lane_qp.c"
