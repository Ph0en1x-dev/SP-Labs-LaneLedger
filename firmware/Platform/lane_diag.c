#include "lane_os.h"
#include "main.h"
#include <stdio.h>

#if LANE_DIAG != 0
static TaskHandle_t high_task,low_task,medium_task;
static SemaphoreHandle_t resource;
static QueueHandle_t queue;
static volatile uint32_t low_progress, busy_active;
static volatile uint32_t irq_stamp;
static volatile unsigned irq_active;
void TIM3_IRQHandler(void)
{
    TIM3->SR=0;
    if (irq_active) {
        irq_stamp=HAL_GetTick();GPIOB->BSRR=GPIO_PIN_7;
        BaseType_t woken=pdFALSE;vTaskNotifyGiveFromISR(high_task,&woken);portYIELD_FROM_ISR(woken);
    }
}

static void busy_ms(uint32_t duration)
{
    uint32_t start=HAL_GetTick();
    while (HAL_GetTick()-start<duration) __NOP();
}
static void invert_low(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        xSemaphoreTake(resource,portMAX_DELAY);
        vTaskSuspendAll();xTaskNotifyGive(medium_task);xTaskNotifyGive(high_task);(void)xTaskResumeAll();
        busy_ms(80);
        xSemaphoreGive(resource);
    }
}
static void invert_medium(void *arg)
{
    (void)arg;
    for (;;) { ulTaskNotifyTake(pdTRUE,portMAX_DELAY);busy_ms(200); }
}
static void invert_high(void *arg)
{
    (void)arg;
    for (unsigned i=0;i<30;++i) {
        xTaskNotifyGive(low_task);
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        uint32_t start=HAL_GetTick();GPIOB->BSRR=GPIO_PIN_7;
        xSemaphoreTake(resource,portMAX_DELAY);
        uint32_t elapsed=HAL_GetTick()-start;
        GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;
        xSemaphoreGive(resource);
        printf("INVERSION i=%u mode=%s wait_ms=%lu\r\n",i,LANE_DIAG==2?"mutex":"binary",(unsigned long)elapsed);
        vTaskDelay(pdMS_TO_TICKS(350));
    }
    lane_os_report();puts("DIAG done inversion\r");vTaskSuspend(NULL);
}

static void progress_task(void *arg)
{
    (void)arg;
    for (;;) { ++low_progress;vTaskDelay(1); }
}
static void context_low(void *arg)
{
    (void)arg;
    for (unsigned i=0;i<30;++i) {
        irq_stamp=HAL_GetTick();GPIOB->BSRR=GPIO_PIN_7;
        xTaskNotifyGive(high_task);vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskSuspend(NULL);
}
static void context_high(void *arg)
{
    (void)arg;
    for (unsigned i=0;i<30;++i) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;
        printf("CONTEXT i=%u delta_ms=%lu\r\n",i,(unsigned long)(HAL_GetTick()-irq_stamp));
    }
    /* A timer update IRQ wakes the same task, independently of UART traffic. */
    HAL_NVIC_SetPriority(TIM3_IRQn,3,0);HAL_NVIC_EnableIRQ(TIM3_IRQn);
    TIM3->SR=0;irq_active=1;TIM3->DIER=TIM_DIER_UIE;
    for (unsigned i=0;i<30;++i) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;
        printf("ISR_NOTIFY i=%u delta_ms=%lu\r\n",i,(unsigned long)(HAL_GetTick()-irq_stamp));
    }
    irq_active=0;TIM3->DIER=0;lane_os_report();puts("DIAG done context-isr\r");
    vTaskSuspend(NULL);
}
static void starvation(void *arg)
{
    (void)arg;vTaskDelay(pdMS_TO_TICKS(1000));
    for (unsigned i=0;i<30;++i) {
        printf("RUNTIME phase=before i=%u\r\n",i);lane_os_report();
        uint32_t before=low_progress;busy_active=1;GPIOB->BSRR=GPIO_PIN_7;
        busy_ms(200);GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;busy_active=0;
        printf("STARVE i=%u before=%lu after=%lu\r\n",i,(unsigned long)before,(unsigned long)low_progress);
        lane_os_report();vTaskDelay(pdMS_TO_TICKS(100));
    }
    puts("DIAG done starvation\r");vTaskSuspend(NULL);
}
static void queue_slow(void *arg)
{
    (void)arg;uint32_t value;
    for (;;) { vTaskDelay(pdMS_TO_TICKS(500));xQueueReceive(queue,&value,0); }
}
static void queue_fast(void *arg)
{
    (void)arg;unsigned accepted=0,lost=0;
    for (uint32_t i=0;i<100;++i) {
        if (xQueueSend(queue,&i,0)==pdPASS) ++accepted;else ++lost;
    }
    uint32_t value=100,start=HAL_GetTick();
    BaseType_t blocked=xQueueSend(queue,&value,pdMS_TO_TICKS(20));
    printf("QUEUE attempts=100 accepted=%u lost=%u blocked_result=%ld wait_ms=%lu waiting=%u\r\n",
        accepted,lost,(long)blocked,(unsigned long)(HAL_GetTick()-start),(unsigned)uxQueueMessagesWaiting(queue));
    lane_os_report();puts("DIAG done queue\r");vTaskSuspend(NULL);
}
__attribute__((noinline)) static uint32_t stack_work(unsigned depth)
{
    volatile uint32_t words[32];
    for (unsigned i=0;i<32;++i) words[i]=depth+i;
    uint32_t result=depth?stack_work(depth-1):0;
    return result+words[depth&31U];
}
static void stack_task(void *arg)
{
    (void)arg;puts("STACK entering workload\r");
    uint32_t value=stack_work(2);
    printf("STACK returned value=%lu free_words=%u\r\n",(unsigned long)value,
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
    vTaskDelay(1);puts("DIAG done stack\r");vTaskSuspend(NULL);
}

void lane_os_diagnostic(void)
{
#if LANE_DIAG == 6
    puts("HEAP queue_length=256 item_bytes=4 payload_bytes=1024\r");
    (void)xQueueCreate(256, sizeof(uint32_t));
    lane_assert("heap-hook",0);
#elif LANE_DIAG == 2 || LANE_DIAG == 3
    resource=LANE_DIAG==2?xSemaphoreCreateMutex():xSemaphoreCreateBinary();configASSERT(resource);
    if (LANE_DIAG==3) xSemaphoreGive(resource);
    configASSERT(xTaskCreate(invert_low,"hold",256,NULL,1,&low_task)==pdPASS);
    configASSERT(xTaskCreate(invert_medium,"work",256,NULL,2,&medium_task)==pdPASS);
    configASSERT(xTaskCreate(invert_high,"urgent",384,NULL,3,&high_task)==pdPASS);
#elif LANE_DIAG == 4 || LANE_DIAG == 5 || LANE_DIAG == 7
    const unsigned words=LANE_DIAG==7?384:96;
    printf("STACK reserve_words=%u check=%u\r\n",words,(unsigned)configCHECK_FOR_STACK_OVERFLOW);
    configASSERT(xTaskCreate(stack_task,"stack",words,NULL,2,NULL)==pdPASS);
#elif LANE_DIAG == 8
    queue=xQueueCreate(4,sizeof(uint32_t));configASSERT(queue);
    configASSERT(xTaskCreate(queue_slow,"consumer",256,NULL,1,NULL)==pdPASS);
    configASSERT(xTaskCreate(queue_fast,"producer",384,NULL,3,NULL)==pdPASS);
#elif LANE_DIAG == 9
    configASSERT(xTaskCreate(progress_task,"progress",256,NULL,1,NULL)==pdPASS);
    configASSERT(xTaskCreate(starvation,"busy",384,NULL,3,NULL)==pdPASS);
#else
    configASSERT(xTaskCreate(context_low,"sender",256,NULL,1,&low_task)==pdPASS);
    configASSERT(xTaskCreate(context_high,"receiver",384,NULL,3,&high_task)==pdPASS);
#endif
    vTaskStartScheduler();lane_assert("diag-start",0);
}
#else
void lane_os_diagnostic(void) {}
#endif
