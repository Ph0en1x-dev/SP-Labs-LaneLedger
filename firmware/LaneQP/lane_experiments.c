/* Isolated harness. Resource tenure and CPU load match the Lab 4 diagnostic.
 * All timestamps are taken on the MCU. The product never links this file. */
#include "main.h"
#include "lane_board.h"
#include "lane_os.h"
#include "lane_text.h"
#include "qpc.h"
#include <string.h>

enum { ROUND=Q_USER_SIG, HOLD, WANT, COMPUTE, READ_REQ, READ_DONE, POLL, ALARM, END_WRITE,
       BURST, LATE, DEADLINE, ENOUGH };
typedef struct {
    QActive super;
    QTimeEvt timer;
    unsigned cycles, accepted, rejected, late, matches, stale;
    uint32_t begin, longest, epoch;
} Probe;
static Probe logger, sensor, middle, bus;
static QEvt const hold=QEVT_INITIALIZER(HOLD), want=QEVT_INITIALIZER(WANT);
static QEvt const work=QEVT_INITIALIZER(COMPUTE), read_req=QEVT_INITIALIZER(READ_REQ);
static QEvt const done=QEVT_INITIALIZER(READ_DONE), burst=QEVT_INITIALIZER(BURST);
static QEvt const alarm=QEVT_INITIALIZER(ALARM);
static QEvt const late=QEVT_INITIALIZER(LATE);
static QEvtPtr qlog[12], qsens[12], qmid[8], qbus[12];
static StackType_t slog[240], ssens[224], smid[192], sbus[208];
static StaticSemaphore_t mutex_mem;
static SemaphoreHandle_t mutex;
static QF_MPOOL_EL(QEvt) pool[1];
static volatile unsigned timer_probes, irq_accept, irq_reject, pool_accept, pool_reject;
static uint32_t lower_steps, lower_before, alarm_due, self_start, self_posts;
static UART_HandleTypeDef *serial;
static void busy(unsigned ms)
{
    uint32_t start=HAL_GetTick();
    while (HAL_GetTick()-start<ms) __NOP();
}
int lane_putchar(UART_HandleTypeDef *u,int c)
{
    uint8_t v=c;return HAL_UART_Transmit(u,&v,1,50)==HAL_OK?c:-1;
}
static void report(char const *kind,unsigned index,uint32_t dt)
{
    lane_print("PROBE kind=%s i=%u elapsed_ms=%lu t_ms=%lu\r\n",kind,index,
      (unsigned long)dt,(unsigned long)HAL_GetTick());
}
static void close_run(char const *name)
{
    lane_os_report();lane_print("DIAG done %s\r\n",name);
}
void vApplicationTickHook(void)
{
    BaseType_t wake=pdFALSE;
    QF_TICK_FROM_ISR(&wake,0);
    if (timer_probes) {
        timer_probes=0;
        if (LANE_EXPERIMENT==4 || LANE_EXPERIMENT==5) {
            for (unsigned i=0;i<50;++i) {
                if (LANE_EXPERIMENT==5) QACTIVE_POST_FROM_ISR(&logger.super,&burst,&wake,0);
                else if (QACTIVE_POST_X_FROM_ISR(&logger.super,&burst,1,&wake,0)) ++irq_accept;
                else ++irq_reject;
            }
        } else if (LANE_EXPERIMENT==6) {
            QEvt *first,*second;
            Q_NEW_X_FROM_ISR(first,QEvt,0,BURST);
            Q_NEW_X_FROM_ISR(second,QEvt,0,BURST);
            pool_accept=(first!=NULL)+(second!=NULL);pool_reject=2-pool_accept;
            if (first) QACTIVE_POST_FROM_ISR(&logger.super,first,&wake,0);
            if (second) QACTIVE_POST_FROM_ISR(&logger.super,second,&wake,0);
        }
    }
    portYIELD_FROM_ISR(wake);
}
void QF_onStartup(void) {}
void QF_onCleanup(void) {}
_Noreturn void Q_onError(char const *module,int_t id)
{
    lane_print("FATAL qp=%s id=%d\r\n",module,id);
    taskDISABLE_INTERRUPTS();for (;;) {}
}
static QState logger_run(Probe *,QEvt const *);
static QState sensor_run(Probe *,QEvt const *);
static QState medium_run(Probe *,QEvt const *);
static QState bus_run(Probe *,QEvt const *);
static QState logger_init(Probe *me,void const *p)
{
    (void)p;QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(150),0);return Q_TRAN(&logger_run);
}
static QState sensor_init(Probe *me,void const *p) { (void)p;return Q_TRAN(&sensor_run); }
static QState medium_init(Probe *me,void const *p) { (void)p;return Q_TRAN(&medium_run); }
static QState bus_init(Probe *me,void const *p) { (void)p;return Q_TRAN(&bus_run); }
static QState logger_run(Probe *me,QEvt const *e)
{
    switch (e->sig) {
    case ROUND:
        if (++me->cycles>30U && (LANE_EXPERIMENT<=3 || LANE_EXPERIMENT>=8)) {
            close_run("samples");return Q_HANDLED();
        }
        if (LANE_EXPERIMENT<=3) {
            if (LANE_EXPERIMENT==2) {
                xSemaphoreTake(mutex,portMAX_DELAY);
                vTaskSuspendAll();QACTIVE_POST(&middle.super,&work,me);QACTIVE_POST(&sensor.super,&want,me);
                (void)xTaskResumeAll();busy(80);xSemaphoreGive(mutex);
            } else {
                QACTIVE_POST(&bus.super,&hold,me);
                vTaskSuspendAll();QACTIVE_POST(&middle.super,&work,me);QACTIVE_POST(&sensor.super,&want,me);
                (void)xTaskResumeAll();
            }
            QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(350),0);
        } else if (LANE_EXPERIMENT==4 || LANE_EXPERIMENT==5 || LANE_EXPERIMENT==6) {
            timer_probes=1;
        } else if (LANE_EXPERIMENT==7) {
            QEvt *first=Q_NEW(QEvt,BURST);
            QEvt *second=Q_NEW(QEvt,BURST);
            QACTIVE_POST(&me->super,first,me);QACTIVE_POST(&me->super,second,me);
        } else if (LANE_EXPERIMENT==8 || LANE_EXPERIMENT==9) {
            me->begin=HAL_GetTick();lower_before=lower_steps;
            QTimeEvt_armX(&sensor.timer,pdMS_TO_TICKS(5),0);
            QACTIVE_POST(&sensor.super,&want,me);
            QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(100),0);
        } else if (LANE_EXPERIMENT==10 || LANE_EXPERIMENT==11) {
            QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(100),0);
            QACTIVE_POST(&sensor.super,&want,me);
        } else if (LANE_EXPERIMENT==16) {
            self_start=HAL_GetTick(); self_posts=0; lower_before=lower_steps;
            QEvt const static progress=QEVT_INITIALIZER(END_WRITE);
            QACTIVE_POST(&me->super,&progress,me);
            QACTIVE_POST(&sensor.super,&want,me);
            QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(100),0);
        } else if (LANE_EXPERIMENT==12 || LANE_EXPERIMENT==13) {
            me->begin=HAL_GetTick();alarm_due=me->begin+5;
            QTimeEvt_armX(&bus.timer,pdMS_TO_TICKS(5),0);
            if (LANE_EXPERIMENT==12) {
                while (HAL_GetTick()-me->begin<80) vTaskDelay(1);
                report("log_done",me->cycles,HAL_GetTick()-me->begin);
            } else QTimeEvt_armX(&sensor.timer,pdMS_TO_TICKS(80),0);
            QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(120),0);
        }
        return Q_HANDLED();
    case ALARM:
        report("alarm_wait",me->cycles,HAL_GetTick()-alarm_due);
        lane_print("ALARM pending=%u\r\n",1U+(unsigned)uxQueueMessagesWaiting(me->super.eQueue));return Q_HANDLED();
    case BURST:
        ++me->accepted;
        if ((LANE_EXPERIMENT==4 && me->accepted==irq_accept) || LANE_EXPERIMENT==6) {
            lane_print("LIMIT irq_accept=%u irq_reject=%u pool_accept=%u pool_reject=%u pool_min=%u\r\n",
              irq_accept,irq_reject,pool_accept,pool_reject,QF_getPoolMin(1));
            close_run("limit");
        }
        return Q_HANDLED();
    case END_WRITE:
        ++lower_steps;return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
static QState sensor_run(Probe *me,QEvt const *e)
{
    switch (e->sig) {
    case WANT:
        me->begin=HAL_GetTick();GPIOB->BSRR=GPIO_PIN_7;
        if (LANE_EXPERIMENT==2) {
            xSemaphoreTake(mutex,portMAX_DELAY);xSemaphoreGive(mutex);
            QACTIVE_POST(&me->super,&done,me);
        } else if (LANE_EXPERIMENT<=3) QACTIVE_POST(&bus.super,&read_req,me);
        else if (LANE_EXPERIMENT==8) {
            QEvt const static progress=QEVT_INITIALIZER(END_WRITE);
            QACTIVE_POST(&logger.super,&progress,me);busy(30);
            report("lower_runs_during_30ms",me->cycles,lower_steps-lower_before);
        } else if (LANE_EXPERIMENT==9) {
            /* Nonblocking operation: completion arrives after the timeout. */
            me->epoch=1;QTimeEvt_armX(&bus.timer,pdMS_TO_TICKS(30),0);
        } else if (LANE_EXPERIMENT==16) {
            ++self_posts;
            if (HAL_GetTick()-self_start<200) QACTIVE_POST(&me->super,&want,me);
            else lane_print("STARVE ms=%lu posts=%lu lower_runs=%lu\r\n",
              (unsigned long)(HAL_GetTick()-self_start),(unsigned long)self_posts,
              (unsigned long)(lower_steps-lower_before));
        } else if (LANE_EXPERIMENT==10 || LANE_EXPERIMENT==11) {
            lane_print("STACK sample=%u free_words=%u\r\n",++me->cycles,
                       (unsigned)uxTaskGetStackHighWaterMark(NULL));
        }
        return Q_HANDLED();
    case READ_DONE:
        GPIOB->BSRR=(uint32_t)GPIO_PIN_7<<16;
        report("resource",++me->cycles,HAL_GetTick()-me->begin);return Q_HANDLED();
    case DEADLINE:
        if (LANE_EXPERIMENT==13) { report("log_done",++me->cycles,HAL_GetTick()-alarm_due+5U);return Q_HANDLED(); }
        me->epoch=0;
        report("timeout_service",++me->cycles,HAL_GetTick()-me->begin-5);return Q_HANDLED();
    case LATE:
        if (!me->epoch) ++me->stale;
        lane_print("LATE ignored=%u accepted=%u\r\n",me->stale,me->matches);return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
static QState medium_run(Probe *me,QEvt const *e)
{
    if (e->sig==COMPUTE) { busy(200);return Q_HANDLED(); }
    return Q_SUPER(&QHsm_top);
}
static QState bus_run(Probe *me,QEvt const *e)
{
    switch (e->sig) {
    case HOLD:
        QTimeEvt_armX(&me->timer,pdMS_TO_TICKS(80),0);return Q_HANDLED();
    case READ_REQ:
        if (LANE_EXPERIMENT==3) vTaskDelay(pdMS_TO_TICKS(5));
        QACTIVE_POST(&sensor.super,&done,me);return Q_HANDLED();
    case POLL:
        if (LANE_EXPERIMENT==12 || LANE_EXPERIMENT==13) QACTIVE_POST(&logger.super,&alarm,me);
        if (LANE_EXPERIMENT==9) QACTIVE_POST(&sensor.super,&late,me);
        return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
void lane_run(UART_HandleTypeDef *uart)
{
    serial=uart;(void)serial;
    lane_os_init();QF_init();
    lane_print("BOOT product=LaneLedger lab=5 experiment=%u build=%s\r\n",LANE_EXPERIMENT,FW_SOURCE);
    QF_poolInit(pool,sizeof pool,sizeof pool[0]);
    QActive_ctor(&logger.super,Q_STATE_CAST(&logger_init));QActive_ctor(&sensor.super,Q_STATE_CAST(&sensor_init));
    QActive_ctor(&middle.super,Q_STATE_CAST(&medium_init));QActive_ctor(&bus.super,Q_STATE_CAST(&bus_init));
    QTimeEvt_ctorX(&logger.timer,&logger.super,ROUND,0);
    QTimeEvt_ctorX(&sensor.timer,&sensor.super,DEADLINE,0);
    QTimeEvt_ctorX(&bus.timer,&bus.super,POLL,0);
    mutex=xSemaphoreCreateMutexStatic(&mutex_mem);configASSERT(mutex);
    QActive_setAttr(&logger.super,TASK_NAME_ATTR,"logger");QActive_setAttr(&middle.super,TASK_NAME_ATTR,"medium");
    QActive_setAttr(&sensor.super,TASK_NAME_ATTR,"sensor");QActive_setAttr(&bus.super,TASK_NAME_ATTR,"bus");
    QActive_start(&logger.super,1,qlog,12,slog,sizeof slog,NULL);
    QActive_start(&middle.super,2,qmid,8,smid,sizeof smid,NULL);
    QActive_start(&sensor.super,3,qsens,12,LANE_EXPERIMENT==11?ssens+96:ssens,LANE_EXPERIMENT==11?256:(LANE_EXPERIMENT==10?384:sizeof ssens),NULL);
    QActive_start(&bus.super,4,qbus,12,sbus,sizeof sbus,NULL);
    lane_os_register(sensor.super.thread,middle.super.thread,logger.super.thread);
    (void)QF_run();
}
void vApplicationGetIdleTaskMemory(StaticTask_t **t,StackType_t **s,uint32_t *n)
{
    static StaticTask_t idle;static StackType_t stack[128];*t=&idle;*s=stack;*n=128;
}
