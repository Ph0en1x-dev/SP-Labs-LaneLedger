#include "lane_board.h"
#include "lane_sensors.h"
#include "zones.h"
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include "passage.h"
#include "journal.h"
#include "lane_flash.h"
#include "lane_perf.h"
#include "lane_os.h"
#include "qpc.h"
#include "lane_text.h"

typedef struct { GPIO_TypeDef *port; uint16_t pin; } Pin;
static const Pin trigger[2] = {{GPIOA, GPIO_PIN_6}, {GPIOB, GPIO_PIN_0}};
static const Pin echo[2] = {{GPIOA, GPIO_PIN_7}, {GPIOB, GPIO_PIN_10}};
static const Pin adc_mark = {GPIOB, GPIO_PIN_4};
static ADC_HandleTypeDef adc;

static void pin_mode(Pin pin, uint32_t mode, uint32_t pull)
{
    GPIO_InitTypeDef init = {.Pin = pin.pin, .Mode = mode, .Pull = pull,
                             .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(pin.port, &init);
}
static void put(Pin pin, GPIO_PinState state) { HAL_GPIO_WritePin(pin.port, pin.pin, state); }
static GPIO_PinState get(Pin pin) { return HAL_GPIO_ReadPin(pin.port, pin.pin); }
/* SysTick runs at HCLK with a 1 ms reload. Read across a possible IRQ. */
static uint32_t micros(void) { return lane_now_us(); }
static void short_wait(uint16_t us)
{
    uint16_t start=lane_short_timer();
    while ((uint16_t)(lane_short_timer()-start)<us) {}
}

static bool board_init(void)
{
    for (unsigned i=0; i<2; ++i) {
        put(trigger[i], GPIO_PIN_RESET);
        pin_mode(trigger[i], GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);
        pin_mode(echo[i], GPIO_MODE_INPUT, GPIO_PULLDOWN);
    }
    put(adc_mark, GPIO_PIN_RESET);
    pin_mode(adc_mark, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);
    pin_mode((Pin){GPIOA, GPIO_PIN_0}, GPIO_MODE_ANALOG, GPIO_NOPULL);
    pin_mode((Pin){GPIOB, GPIO_PIN_8 | GPIO_PIN_9}, GPIO_MODE_INPUT, GPIO_PULLUP);
    GPIOB->OTYPER |= GPIO_PIN_8 | GPIO_PIN_9;
    __HAL_RCC_ADC_CLK_ENABLE();
    adc.Instance = ADC1;
    adc.Init = (ADC_InitTypeDef){
        .ClockPrescaler=ADC_CLOCK_SYNC_PCLK_DIV4, .Resolution=ADC_RESOLUTION_12B,
        .DataAlign=ADC_DATAALIGN_RIGHT, .ScanConvMode=ADC_SCAN_DISABLE,
        .EOCSelection=ADC_EOC_SINGLE_CONV, .ExternalTrigConv=ADC_SOFTWARE_START,
        .ExternalTrigConvEdge=ADC_EXTERNALTRIGCONVEDGE_NONE,
        .Overrun=ADC_OVR_DATA_PRESERVED,
        .SamplingTimeCommon1=ADC_SAMPLETIME_39CYCLES_5,
        .SamplingTimeCommon2=ADC_SAMPLETIME_39CYCLES_5,
        .OversamplingMode=DISABLE
    };
    ADC_ChannelConfTypeDef channel = {.Channel=ADC_CHANNEL_0, .Rank=ADC_REGULAR_RANK_1,
                                      .SamplingTime=ADC_SAMPLINGTIME_COMMON_1};
    const HAL_StatusTypeDef init = HAL_ADC_Init(&adc);
    lane_print("init,adc=%u\r\n",(unsigned)init);
    const HAL_StatusTypeDef cal = init == HAL_OK ? HAL_ADCEx_Calibration_Start(&adc) : HAL_ERROR;
    lane_print("init,cal=%u\r\n",(unsigned)cal);
    return init == HAL_OK && cal == HAL_OK && HAL_ADC_ConfigChannel(&adc, &channel) == HAL_OK;
}

/* GPIO I2C for the Wokwi C031 model. Output-low and input-release
 * are explicit: the controller never drives either line high. */
enum { SCL = 8, SDA = 9 };
static void bus_line(unsigned pin, bool release)
{
    const unsigned shift = pin * 2U;
    if (!release) GPIOB->BSRR = 1UL << (pin+16U);
    GPIOB->MODER = (GPIOB->MODER & ~(3UL << shift)) |
                   ((release ? 0UL : 1UL) << shift);
}
static bool line_high(unsigned pin) { return (GPIOB->IDR & (1UL << pin)) != 0U; }
static void hold_bus(void)
{
    short_wait(5);
}
static Io release_clock(void)
{
    bus_line(SCL,true);
    hold_bus();
    return line_high(SCL) ? IO_OK : IO_TIMEOUT;
}
static Io start_bus(void)
{
    bus_line(SDA,true);
    hold_bus();
    Io rc=release_clock();
    if (rc != IO_OK) return rc;
    hold_bus();
    if (!line_high(SDA)) return IO_FAULT;
    bus_line(SDA,false);
    hold_bus();
    bus_line(SCL,false);
    return IO_OK;
}
static Io stop_bus(void)
{
    bus_line(SCL,false);
    bus_line(SDA,false);
    hold_bus();
    Io rc=release_clock();
    hold_bus();
    bus_line(SDA,true);
    hold_bus();
    return rc;
}
static Io clock_bit(bool released, bool *sample)
{
    bus_line(SDA,released);
    hold_bus();
    Io rc=release_clock();
    if (rc != IO_OK) return rc;
    hold_bus();
    if (sample != NULL) *sample=line_high(SDA);
    bus_line(SCL,false);
    return IO_OK;
}
static Io send_byte(uint8_t value)
{
    for (unsigned bit=0; bit<8U; ++bit) {
        Io rc=clock_bit((value & (0x80U >> bit)) != 0U,NULL);
        if (rc != IO_OK) return rc;
    }
    bool no_ack=false;
    Io rc=clock_bit(true,&no_ack);
    return rc != IO_OK ? rc : no_ack ? IO_NACK : IO_OK;
}
static Io recv_byte(uint8_t *value, bool last)
{
    uint8_t byte=0;
    for (unsigned bit=0; bit<8U; ++bit) {
        bool high=false;
        Io rc=clock_bit(true,&high);
        if (rc != IO_OK) return rc;
        byte=(uint8_t)((byte << 1) | (high ? 1U : 0U));
    }
    *value=byte;
    return clock_bit(last,NULL);
}
static Io begin_reg(uint8_t addr,uint8_t reg)
{
    Io rc=start_bus();
    if (rc == IO_OK) rc=send_byte((uint8_t)(addr << 1));
    if (rc == IO_OK) rc=send_byte(reg);
    return rc;
}
static Io read_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t *p, size_t len)
{
    (void)ctx;
    Io rc=begin_reg(addr,reg);
    if (rc == IO_OK) rc=start_bus();
    if (rc == IO_OK) rc=send_byte((uint8_t)((addr << 1) | 1U));
    for (size_t i=0; i<len && rc==IO_OK; ++i)
        rc=recv_byte(&p[i],i+1U==len);
    Io stop=stop_bus();
    return rc == IO_OK ? stop : rc;
}
static Io write_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t value)
{
    (void)ctx;
    Io rc=begin_reg(addr,reg);
    if (rc == IO_OK) rc=send_byte(value);
    Io stop=stop_bus();
    return rc == IO_OK ? stop : rc;
}


enum Signal {
    TRIGGER = Q_USER_SIG, EDGE, EXPIRE, SAMPLE_ADC, READ_ADC, REQUEST_TEMP,
    CONVERTED, TEMP_RESULT, FRAME, ROUTE_RESULT, RESET_COUNTS,
    RX_LINE, SERVICE, WRITE_POLL, STATUS_DUE, PASS_EXPIRE
};
typedef struct {
    QEvt super;
    uint32_t stamp, ab, ba;
    uint16_t width[2], distance[2], active, requested, raw;
    int16_t temperature;
    uint8_t state[2], side, locked, status, id, changed, adc_rc;
} LaneEvent;
typedef struct {
    QEvt super;
    Passage pass;
} RouteEvent;
typedef struct {
    QActive super;
    QTimeEvt ping, timeout, adc_tick, adc_done, transit_timeout;
    LaneZones zones;
    PassageTracker route;

    uint32_t launched;
    uint16_t width[2], raw, requested;
    int16_t temp;
    Io adc_rc;
    uint8_t side;
    bool calibrated, converting;
} RangeAO;
typedef struct {
    QActive super;
    QTimeEvt period, ready;
    Bmp sensor;
    bool calibrated;
} ClimateAO;
typedef struct {
    QActive super;
    QTimeEvt service, status, write;
    Journal journal;
    LaneEvent latest;
    Passage recent[64], pending;
    unsigned count, next, results, errors, slot, chunk, export_pos, exported;
    unsigned export_n, export_first, export_results, erase_page;
    uint32_t started;
    uint8_t record[32];
    int16_t temperature;
    Io bmp_rc;
    uint8_t id;
    bool exporting, erasing;
} LedgerAO;
static RangeAO range;
static ClimateAO climate;
static LedgerAO ledger;
typedef QF_MPOOL_EL(LaneEvent) EventBlock;
enum { EVENT_POOL_BYTES=896, EVENT_COUNT=EVENT_POOL_BYTES / sizeof(EventBlock) };
_Static_assert(sizeof(RouteEvent)<=sizeof(EventBlock),"route must fit the event pool");
_Static_assert(EVENT_COUNT>=20,"keep at least twenty messages resident");
static EventBlock events[EVENT_COUNT];
static QEvt const reset_counts=QEVT_INITIALIZER(RESET_COUNTS);
static QEvt const rx_line=QEVT_INITIALIZER(RX_LINE);
static QEvtPtr range_q[12], climate_q[6], ledger_q[24];
static StackType_t range_stack[224], climate_stack[192], ledger_stack[384];
static volatile uint32_t rx_drop, ore, tx_faults, edge_lost;
static volatile uint16_t rx_read, rx_write, tx_read, tx_write;
static uint8_t rx[256], tx[1024];
static uint16_t rx_ms[256];
typedef struct { uint16_t width; uint32_t at; bool valid; } EchoCapture;
static volatile EchoCapture captured[2];
static uint16_t raised[2];
static uint8_t saw_rise;
static bool uart_online;
static unsigned tx_free(void);
static void qstat(void);
static unsigned peak[3];
/* One producer per measurement. Ledger copies a record under the port critical
   section so a 64-bit sum is coherent on the Cortex-M0+. */
enum Measurement { ADC_TIME, ECHO_TIME, BMP_TIME, ROUTE_TIME, STORE_TIME, CMD_TIME, LOG_TIME, SERVICE_TIME, REPLY_TIME, MEASURE_COUNT };
static LaneStat metric[MEASURE_COUNT];
static LanePeriod releases[3];
static uint32_t first_us[4];
static uint8_t first_sent, stats_line;
static const char *const metric_names[]={"adc","ping","bmp","route","store","command","log","loop","reply"};
static void observe(unsigned n,uint16_t before)
{
    lane_stat_add(&metric[n],(uint16_t)(lane_short_timer()-before));
}
static void first(unsigned which)
{
    if (!first_us[which]) first_us[which]=micros();
}
static void metrics_step(void)
{
    for (unsigned i=0;i<4;i++) {
        if (first_us[i] && !(first_sent & (1U<<i))) {
            static char const *const names[]={"A","B","bmp","adc"};
            lane_print("FIRST sensor=%s t_us=%lu\r\n",names[i],(unsigned long)first_us[i]);
            first_sent|=1U<<i;
        }
    }
    if (!stats_line || tx_free()<720U) return;
    unsigned i=stats_line++-1U;
    if (i<MEASURE_COUNT) {
        taskENTER_CRITICAL(); LaneStat v=metric[i];taskEXIT_CRITICAL();
        lane_print("STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu\r\n",
          metric_names[i],(unsigned long)v.n,(unsigned long)v.min,(unsigned long)(v.n?v.sum/v.n:0),(unsigned long)v.max);
    } else if (i<MEASURE_COUNT+3U) {
        i-=MEASURE_COUNT;
        taskENTER_CRITICAL();LanePeriod v=releases[i];taskEXIT_CRITICAL();
        lane_print("PERIOD name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu late_us=%lu missed=%lu\r\n",
          metric_names[i],(unsigned long)v.interval.n,(unsigned long)v.interval.min,
          (unsigned long)(v.interval.n?v.interval.sum/v.interval.n:0),(unsigned long)v.interval.max,
          (unsigned long)v.late_max,(unsigned long)v.missed);
    } else {
        lane_print("MEM t_ms=%lu stack=%lu stack_reserved=1024 heap_arena=0 heap_used=0 load_permille=%u rx_drop=%lu ore=%lu\r\n",
          (unsigned long)HAL_GetTick(),(unsigned long)lane_stack_used(),lane_os_load(),(unsigned long)rx_drop,(unsigned long)ore);
        lane_os_report();qstat();stats_line=0;
    }
}

static QState range_idle(RangeAO *,QEvt const *);
static QState range_wait(RangeAO *,QEvt const *);
static QState climate_idle(ClimateAO *,QEvt const *);
static QState climate_wait(ClimateAO *,QEvt const *);
static QState ledger_idle(LedgerAO *,QEvt const *);
static QState ledger_writing(LedgerAO *,QEvt const *);
#define TICKS(ms) ((uint32_t)(pdMS_TO_TICKS(ms)) ? (uint32_t)(pdMS_TO_TICKS(ms)) : 1U)
static unsigned tx_free(void) { return (tx_read-tx_write-1U)&1023U; }
int lane_putchar(UART_HandleTypeDef *uart,int ch)
{
    if (!uart_online) {
        uint8_t b=(uint8_t)ch;
        return HAL_UART_Transmit(uart,&b,1,10)==HAL_OK ? ch : EOF;
    }
    /* Ledger owns staging. USART can only see complete newline-terminated records. */
    static uint16_t staged;
    static bool dropping;
    if (!dropping) {
        uint16_t next=(staged+1U)&1023U;
        if (next!=tx_read) {
            tx[staged]=(uint8_t)ch;
            staged=next;
            if (ch=='\n') {
                __DMB();
                tx_write=staged;
                USART2->CR1 |= USART_CR1_TXEIE_TXFNFIE;
            }
            return ch;
        }
        tx_faults+=(staged-tx_write)&1023U;
        staged=tx_write;
        dropping=true;
    }
    ++tx_faults;
    if (ch=='\n') dropping=false;
    return EOF;
}
void USART2_IRQHandler(void)
{
    uint32_t flags=USART2->ISR;
    BaseType_t wake=pdFALSE;
    if (flags & USART_ISR_ORE) ++ore;
    USART2->ICR=USART_ICR_ORECF|USART_ICR_FECF|USART_ICR_NECF|USART_ICR_PECF;
    if (flags & USART_ISR_RXNE_RXFNE) {
        uint8_t ch=USART2->RDR;
        uint16_t next=(rx_write+1U)&255U;
        if (next==rx_read) ++rx_drop;
        else {
            rx[rx_write]=ch;
            if (ch=='\n') rx_ms[rx_write]=(uint16_t)HAL_GetTick();
            __DMB();rx_write=next;
            if (ch=='\n') (void)QACTIVE_POST_X_FROM_ISR(&ledger.super,&rx_line,2,&wake,0);
        }
    }
    if (flags & USART_ISR_TXE_TXFNF && USART2->CR1 & USART_CR1_TXEIE_TXFNFIE) {
        if (tx_read!=tx_write) { USART2->TDR=tx[tx_read];tx_read=(tx_read+1U)&1023U; }
        else USART2->CR1 &= ~USART_CR1_TXEIE_TXFNFIE;
    }
    portYIELD_FROM_ISR(wake);
}
void lane_echo_irq(void)
{
    uint32_t up=EXTI->RPR1,down=EXTI->FPR1;
    uint16_t now=lane_short_timer();
    for (unsigned side=0;side<2;++side) {
        uint16_t bit=echo[side].pin;
        if (up & bit) { EXTI->RPR1=bit;raised[side]=now;saw_rise|=1U<<side; }
        if (down & bit) {
            EXTI->FPR1=bit;
            if (!(saw_rise & (1U<<side))) continue;
            saw_rise &= ~(1U<<side);
            if (captured[side].valid) ++edge_lost;
            captured[side].width=(uint16_t)(now-raised[side]);
            captured[side].at=HAL_GetTick();
            __DMB();captured[side].valid=true;
        }
    }
}
static void sample_queue(QActive *ao)
{
    unsigned depth=1U+uxQueueMessagesWaiting(ao->eQueue);
    if (depth>peak[ao->prio-1]) peak[ao->prio-1]=depth;
}
static void finish_echo(RangeAO *me,Io rc,uint16_t width)
{
    unsigned side=me->side;
    uint16_t mm=0;
    if (rc==IO_OK) rc=echo_distance(width,me->temp,&mm);
    me->width[side]=width;
    if (rc==IO_OK) first(side);
    lane_stat_add(&metric[ECHO_TIME],(HAL_GetTick()-me->launched)*1000U);
    ZoneState old=me->zones.side[side].state;
    zones_sample(&me->zones,side,rc==IO_OK,mm);
    LaneEvent *frame=Q_NEW(LaneEvent,FRAME);
    frame->stamp=HAL_GetTick();frame->side=side;
    frame->active=me->zones.active_mm;frame->locked=me->zones.locked;
    frame->requested=me->requested;frame->raw=me->raw;frame->adc_rc=me->adc_rc;
    frame->changed=old!=me->zones.side[side].state;
    if (frame->changed) HAL_GPIO_TogglePin(GPIOA,GPIO_PIN_4);
    for (unsigned i=0;i<2;++i) {
        frame->state[i]=me->zones.side[i].state;frame->width[i]=me->width[i];
        frame->distance[i]=me->zones.side[i].filtered;
    }
    bool known=frame->state[0]!=ZONE_UNKNOWN && frame->state[1]!=ZONE_UNKNOWN;
    unsigned mask=(frame->state[0]==ZONE_PRESENT) | ((frame->state[1]==ZONE_PRESENT)<<1);
    Passage result;
    uint16_t began=lane_short_timer();
    uint32_t previous_start=me->route.began_ms;
    bool complete=(side==1 || rc!=IO_OK || (me->route.phase && frame->stamp-me->route.began_ms>=3000U))
        && passage_observe(&me->route,frame->stamp,known,mask,&result);
    if (complete) QTimeEvt_disarm(&me->transit_timeout);
    else if (me->route.began_ms!=previous_start) (void)QTimeEvt_rearm(&me->transit_timeout,TICKS(3000));
    observe(ROUTE_TIME,began);
    frame->ab=me->route.ab_count;frame->ba=me->route.ba_count;frame->status=rc;
    QACTIVE_POST(&ledger.super,&frame->super,me);
    if (complete) {
        RouteEvent *record=Q_NEW(RouteEvent,ROUTE_RESULT);
        record->pass=result;
        QACTIVE_POST(&ledger.super,&record->super,me);
    }
    me->side^=1U;
}
static QState range_initial(RangeAO *me,void const *par)
{
    (void)par;me->temp=200;me->requested=750;me->adc_rc=IO_FAULT;
    zones_offer_threshold(&me->zones,750);
    QTimeEvt_armX(&me->ping,TICKS(132),TICKS(70));
    QTimeEvt_armX(&me->adc_tick,TICKS(120),TICKS(40));
    return Q_TRAN(&range_idle);
}
static QState range_active(RangeAO *me,QEvt const *e)
{
    switch (e->sig) {
    case SAMPLE_ADC:
        lane_release(&releases[0],micros(),40000);
        put(adc_mark,GPIO_PIN_SET);
        if (me->calibrated && !(adc.Instance->CR & ADC_CR_ADSTART)) {
            adc.Instance->ISR=ADC_ISR_EOC|ADC_ISR_EOS|ADC_ISR_OVR|ADC_ISR_ADRDY;
            LL_ADC_Enable(adc.Instance);
            me->converting=false;
            QTimeEvt_armX(&me->adc_done,1,0);
        } else { me->adc_rc=IO_FAULT;put(adc_mark,GPIO_PIN_RESET); }
        return Q_HANDLED();
    case READ_ADC: {
        uint16_t mv;uint16_t began=lane_short_timer();
        if (!me->converting && (adc.Instance->ISR & ADC_ISR_ADRDY)) {
            LL_ADC_REG_StartConversion(adc.Instance);
            me->converting=true;
            QTimeEvt_armX(&me->adc_done,1,0);return Q_HANDLED();
        }
        me->adc_rc=IO_TIMEOUT;
        if (me->converting && (adc.Instance->ISR & ADC_ISR_EOC)) {
            me->raw=adc.Instance->DR;
            me->adc_rc=adc_threshold(me->raw,&mv,&me->requested);
            if (me->adc_rc==IO_OK) { zones_offer_threshold(&me->zones,me->requested);first(3); }
        }
        if (!(adc.Instance->CR & ADC_CR_ADSTART)) LL_ADC_Disable(adc.Instance);
        put(adc_mark,GPIO_PIN_RESET);observe(ADC_TIME,began);
        return Q_HANDLED();
    }
    case PASS_EXPIRE: {
        bool known=me->zones.side[0].state!=ZONE_UNKNOWN && me->zones.side[1].state!=ZONE_UNKNOWN;
        Passage p;
        if (me->route.phase && HAL_GetTick()-me->route.began_ms>=3000U &&
            passage_observe(&me->route,HAL_GetTick(),known,me->route.previous,&p)) {
            RouteEvent *record=Q_NEW(RouteEvent,ROUTE_RESULT);
            record->pass=p;
            QACTIVE_POST(&ledger.super,&record->super,me);
        }
        return Q_HANDLED();
    }
    case RESET_COUNTS: me->route.ab_count=me->route.ba_count=0;return Q_HANDLED();
    case TEMP_RESULT: me->temp=((LaneEvent const *)e)->temperature;return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
static QState range_idle(RangeAO *me,QEvt const *e)
{
    if (e->sig==TRIGGER) {
        sample_queue(&me->super);lane_release(&releases[1],micros(),70000);
        me->launched=HAL_GetTick();
        if (get(echo[me->side])) { finish_echo(me,IO_FAULT,0);return Q_HANDLED(); }
        me->launched=HAL_GetTick();
        taskENTER_CRITICAL();saw_rise &= ~(1U<<me->side);captured[me->side].valid=false;taskEXIT_CRITICAL();
        put(trigger[me->side],GPIO_PIN_SET);short_wait(12);put(trigger[me->side],GPIO_PIN_RESET);
        QTimeEvt_armX(&me->timeout,TICKS(5),0);
        return Q_TRAN(&range_wait);
    }
    return Q_SUPER(&range_active);
}
static QState range_wait(RangeAO *me,QEvt const *e)
{
    if (e->sig==EXPIRE) {
        taskENTER_CRITICAL();
        EchoCapture sample=captured[me->side];
        if (sample.valid) captured[me->side].valid=false;
        taskEXIT_CRITICAL();
        if (sample.valid && sample.at-me->launched<30U) {
            finish_echo(me,IO_OK,sample.width);return Q_TRAN(&range_idle);
        }
        if (HAL_GetTick()-me->launched>=30U) {
            finish_echo(me,IO_TIMEOUT,0);return Q_TRAN(&range_idle);
        }
        QTimeEvt_armX(&me->timeout,TICKS(5),0);return Q_HANDLED();
    }
    return Q_SUPER(&range_active);
}
static void send_temp(ClimateAO *me,Io rc,int16_t dc)
{
    LaneEvent *reading=Q_NEW(LaneEvent,TEMP_RESULT);
    reading->temperature=rc==IO_OK?dc:200;reading->status=rc;
    reading->id=me->sensor.id;reading->stamp=HAL_GetTick();
    /* The high-priority recipient can run before the post returns. */
    LaneEvent *copy=Q_NEW(LaneEvent,TEMP_RESULT);
    copy->temperature=reading->temperature;copy->status=rc;
    copy->id=reading->id;copy->stamp=reading->stamp;
    QACTIVE_POST(&range.super,&reading->super,me);
    QACTIVE_POST(&ledger.super,&copy->super,me);
    if (rc!=IO_OK) me->calibrated=false;
}
static QState climate_initial(ClimateAO *me,void const *par)
{
    (void)par;me->sensor.bus=(LaneBus){NULL,read_reg,write_reg};
    QTimeEvt_armX(&me->period,TICKS(126),TICKS(1000));
    return Q_TRAN(&climate_idle);
}
static QState climate_idle(ClimateAO *me,QEvt const *e)
{
    if (e->sig==REQUEST_TEMP) {
        sample_queue(&me->super);
        lane_release(&releases[2],micros(),1000000);
        uint16_t began=lane_short_timer();
        Io rc=me->calibrated?IO_OK:bmp_open(&me->sensor);
        me->calibrated=rc==IO_OK;
        if (me->calibrated) rc=bmp_start(&me->sensor);
        observe(BMP_TIME,began);
        if (rc!=IO_OK) { send_temp(me,rc,200);return Q_HANDLED(); }
        QTimeEvt_armX(&me->ready,TICKS(7),0);return Q_TRAN(&climate_wait);
    }
    return Q_SUPER(&QHsm_top);
}
static QState climate_wait(ClimateAO *me,QEvt const *e)
{
    if (e->sig==CONVERTED) {
        uint16_t began=lane_short_timer();
        int16_t dc=200;Io rc=bmp_read_temp(&me->sensor,&dc);
        observe(BMP_TIME,began);if (rc==IO_OK) first(2);
        send_temp(me,rc,dc);return Q_TRAN(&climate_idle);
    }
    return Q_SUPER(&QHsm_top);
}
static void result_line(char const *prefix,Passage const *p)
{
    lane_print("%s id=%lu dir=%u a_ms=%lu b_ms=%lu transit_ms=%lu valid=%u kind=%s\r\n",
           prefix,(unsigned long)p->id,p->direction,(unsigned long)p->a_ms,
           (unsigned long)p->b_ms,(unsigned long)p->transit_ms,p->valid,passage_kind(p->kind));
}
static void record_done(LedgerAO *me,Passage p,bool saved)
{
    uint16_t began=lane_short_timer();
    if (!saved) { ++me->errors;p.id=0; }
    me->recent[me->next]=p;me->next=(me->next+1U)%64;
    if (me->count<64) ++me->count;
    ++me->results;
    lane_print("RESULT t_us=%lu stored=%u ",(unsigned long)micros(),saved);
    result_line("pass",&p);observe(LOG_TIME,began);
}
static void print_status(LedgerAO *me)
{
    LaneEvent const *f=&me->latest;
    lane_print("STATUS t_ms=%lu A=%s B=%s bmp=%s id=%02x temp_dc=%d fallback=%u adc=%s raw=%u requested=%u active=%u lock=%u ab=%lu ba=%lu results=%u records=%u damaged=%u store_errors=%u rx_drop=%lu ore=%lu tx_faults=%lu\r\n",
      (unsigned long)HAL_GetTick(),zone_name(f->state[0]),zone_name(f->state[1]),
      io_name(me->bmp_rc),me->id,me->temperature,me->bmp_rc!=IO_OK,io_name(f->adc_rc),
      f->raw,f->requested,f->active,f->locked,(unsigned long)f->ab,(unsigned long)f->ba,
      me->results,me->journal.count,me->journal.damaged,me->errors,(unsigned long)rx_drop,
      (unsigned long)ore,(unsigned long)tx_faults);
}
static void export_one(LedgerAO *me)
{
    if (!me->exporting || tx_free()<320) return;
    unsigned pos=me->export_pos++;
    if (pos<JOURNAL_SLOTS) {
        Passage p;
        if (journal_get(&me->journal,pos,&p)) { result_line("RECORD",&p);++me->exported; }
    } else if (pos==JOURNAL_SLOTS) {
        lane_print("EXPORT persistent=%u volatile_recent=%u\r\n",me->exported,me->export_n);
    } else {
        unsigned i=pos-JOURNAL_SLOTS-1;
        if (i<me->export_n && me->results-me->export_results+me->export_n-i>64U) {
            lane_line("EXPORT overwritten=1\r");me->exporting=false;
            HAL_GPIO_WritePin(GPIOA,GPIO_PIN_10,GPIO_PIN_RESET);
        } else if (i<me->export_n) result_line("RECENT",&me->recent[(me->export_first+i)%64]);
        else { me->exporting=false;HAL_GPIO_WritePin(GPIOA,GPIO_PIN_10,GPIO_PIN_RESET); }
    }
}
static void issue_write(LedgerAO *me)
{
    uint32_t *addr=(uint32_t *)(0x08007000U+me->slot*32+me->chunk*8);
    uint32_t words[2];
    memcpy(words,me->record+me->chunk*8,8);
    FLASH->CR |= FLASH_CR_PG;
    *(__IO uint32_t *)addr=words[0];__ISB();
    *(__IO uint32_t *)(addr+1)=words[1];
}
static void issue_erase(unsigned page)
{
    MODIFY_REG(FLASH->CR,FLASH_CR_PNB|FLASH_CR_PG,FLASH_CR_PER|(page<<FLASH_CR_PNB_Pos));
    SET_BIT(FLASH->CR,FLASH_CR_STRT);
}
static bool flash_start(void)
{
    if (FLASH->SR & (FLASH_SR_BSY1|FLASH_SR_CFGBSY)) return false;
    if (HAL_FLASH_Unlock()!=HAL_OK) return false;
    FLASH->SR=FLASH_FLAG_SR_ERROR|FLASH_SR_EOP;
    return true;
}
static void qstat(void)
{
    lane_print("QSTAT ledger_peak=%u climate_peak=%u range_peak=%u pool_min=%u edge_lost=%lu\r\n",
      peak[0],peak[1],peak[2],QF_getPoolMin(1),(unsigned long)edge_lost);
}
static bool command(LedgerAO *me,char const *line,uint32_t stamp)
{
    uint32_t start=micros();uint16_t began=lane_short_timer();
    lane_stat_add(&metric[REPLY_TIME],start-stamp);
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_9,GPIO_PIN_SET);
    lane_print("ACK t_us=%lu rx_us=%lu latency_us=%lu cmd=%s\r\n",(unsigned long)start,
        (unsigned long)stamp,(unsigned long)(start-stamp),line);
    bool erase=false;
    LaneEvent *f=&me->latest;
    if (!strcmp(line,"status")) print_status(me);
    else if (!strcmp(line,"zones"))
        lane_print("ZONES A=%s/%u B=%s/%u echo_A_us=%u echo_B_us=%u\r\n",zone_name(f->state[0]),
          f->distance[0],zone_name(f->state[1]),f->distance[1],f->width[0],f->width[1]);
    else if (!strcmp(line,"threshold"))
        lane_print("THRESHOLD requested_mm=%u active_mm=%u locked=%u\r\n",f->requested,f->active,f->locked);
    else if (!strcmp(line,"reset-session")) {
        QACTIVE_POST(&range.super,&reset_counts,me);f->ab=f->ba=0;lane_line("SESSION reset=1 journal_unchanged=1\r");
    } else if (!strcmp(line,"export")) {
        if (me->exporting) lane_line("EXPORT busy=1\r");
        else {
            me->exporting=true;me->export_pos=me->exported=0;
            me->export_results=me->results;me->export_n=me->count;me->export_first=(me->next+64-me->count)%64;
            HAL_GPIO_WritePin(GPIOA,GPIO_PIN_10,GPIO_PIN_SET);
        }
    } else if (!strcmp(line,"erase-journal")) {
        bool empty=f->state[0]==ZONE_FREE && f->state[1]==ZONE_FREE;
        if (empty && !me->erasing && !me->chunk && !me->exporting && flash_start()) {
            me->erasing=true;me->erase_page=14;issue_erase(14);erase=true;
        } else lane_print("ERASE empty=%u ok=0\r\n",empty);
    } else if (!strcmp(line,"QSTAT") || !strcmp(line,"qstat")) qstat();
    else if (!strcmp(line,"TASKS") || !strcmp(line,"tasks")) {
        lane_os_report();qstat();
    } else if (!strcmp(line,"stats")) { if (!stats_line) stats_line=1;
    } else if (!strcmp(line,"STACK") || !strcmp(line,"stack")) {
        lane_print("MEM t_ms=%lu stack=%lu stack_reserved=1024 load_permille=%u rx_drop=%lu ore=%lu\r\n",
          (unsigned long)HAL_GetTick(),(unsigned long)lane_stack_used(),lane_os_load(),
          (unsigned long)rx_drop,(unsigned long)ore);
        lane_os_report();
    } else lane_line("ERROR command\r");
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_9,GPIO_PIN_RESET);
    observe(CMD_TIME,began);return erase;
}
static bool service_rx(LedgerAO *me)
{
    static char line[48];static unsigned len;static bool discard;static uint32_t lost;
    if (tx_free()<512U) return false;
    if (lost!=rx_drop) { lost=rx_drop;discard=true;len=0; }
    for (unsigned n=0;n<64 && rx_read!=rx_write;++n) {
        uint16_t pos=rx_read;char c=rx[pos];uint16_t stamp=rx_ms[pos];
        __DMB();rx_read=(pos+1U)&255;
        if (c=='\r') continue;
        if (c=='\n') {
            bool erase=false;
            if (!discard && len) {
                line[len]=0;uint32_t now=HAL_GetTick();
                erase=command(me,line,(now-(uint16_t)(now-stamp))*1000U);
            }
            discard=false;len=0;return erase;
        }
        if (c<32 || c>126 || len+1>=sizeof line) discard=true;
        if (!discard) line[len++]=c;
    }
    return false;
}
static QState ledger_initial(LedgerAO *me,void const *par)
{
    (void)par;me->temperature=200;me->bmp_rc=IO_FAULT;
    me->latest.adc_rc=IO_FAULT;
    QTimeEvt_armX(&me->service,TICKS(10),0);
    QTimeEvt_armX(&me->status,TICKS(5000),TICKS(5000));
    return Q_TRAN(&ledger_idle);
}
static QState ledger_active(LedgerAO *me,QEvt const *e)
{
    LaneEvent const *msg=(LaneEvent const *)e;
    switch (e->sig) {
    case FRAME:
        me->latest=*msg;
        if (msg->changed) lane_print("ZONE t_us=%lu side=%c state=%s mm=%u active=%u lock=%u\r\n",
          (unsigned long)msg->stamp*1000U,msg->side?'B':'A',zone_name(msg->state[msg->side]),
          msg->distance[msg->side],msg->active,msg->locked);
        return Q_HANDLED();
    case TEMP_RESULT:
        me->temperature=msg->temperature;me->bmp_rc=msg->status;me->id=msg->id;
        lane_print("BMP t_ms=%lu rc=%s id=%02x fallback=%u sample_ms=%lu\r\n",
          (unsigned long)HAL_GetTick(),io_name(me->bmp_rc),me->id,me->bmp_rc!=IO_OK,(unsigned long)msg->stamp);
        return Q_HANDLED();
    case STATUS_DUE: print_status(me);HAL_GPIO_TogglePin(Led_GPIO_Port,Led_Pin);return Q_HANDLED();
    case SERVICE: case RX_LINE:
        sample_queue(&me->super);
        if (e->sig==SERVICE) {
            /* A previously queued SERVICE can arrive after the next deadline is armed. */
            if (QTimeEvt_getCtr(&me->service)!=0U) return Q_HANDLED();
            QTimeEvt_armX(&me->service,TICKS(10),0);
        }
        if (service_rx(me)) {
            me->started=HAL_GetTick();QTimeEvt_armX(&me->write,1,1);
            return Q_TRAN(&ledger_writing);
        }
        if (e->sig==SERVICE) { uint16_t began=lane_short_timer();metrics_step();export_one(me);observe(SERVICE_TIME,began); }
        return Q_HANDLED();
    default: return Q_SUPER(&QHsm_top);
    }
}
static QState ledger_idle(LedgerAO *me,QEvt const *e)
{
    if (e->sig==ROUTE_RESULT) {
        me->pending=((RouteEvent const *)e)->pass;me->started=HAL_GetTick();
        if (!journal_prepare(&me->journal,&me->pending,me->record,&me->slot) || !flash_start()) {
            lane_stat_add(&metric[STORE_TIME],(HAL_GetTick()-me->started)*1000U);
            record_done(me,me->pending,false);return Q_HANDLED();
        }
        me->started=HAL_GetTick();me->chunk=0;issue_write(me);me->chunk=1;
        HAL_GPIO_WritePin(GPIOA,GPIO_PIN_8,GPIO_PIN_SET);
        QTimeEvt_armX(&me->write,1,1);return Q_TRAN(&ledger_writing);
    }
    return Q_SUPER(&ledger_active);
}
static QState ledger_writing(LedgerAO *me,QEvt const *e)
{
    if (e->sig==ROUTE_RESULT) { record_done(me,((RouteEvent const *)e)->pass,false);return Q_HANDLED(); }
    if (e->sig==WRITE_POLL) {
        bool busy=(FLASH->SR & (FLASH_SR_BSY1|FLASH_SR_CFGBSY))!=0;
        if (busy && HAL_GetTick()-me->started<100U) return Q_HANDLED();
        bool ok=!busy && !(FLASH->SR & FLASH_FLAG_SR_ERROR);
        if (!busy) CLEAR_BIT(FLASH->CR,FLASH_CR_PER|FLASH_CR_PG);
        if (ok && me->erasing && me->erase_page==14) { issue_erase(++me->erase_page);return Q_HANDLED(); }
        if (ok && !me->erasing && me->chunk<4) { issue_write(me);++me->chunk;return Q_HANDLED(); }
        (void)HAL_FLASH_Lock();QTimeEvt_disarm(&me->write);
        if (me->erasing) {
            (void)journal_open(&me->journal,lane_flash_io());
            ok=ok && me->journal.next_slot==0;
            lane_print("ERASE empty=1 ok=%u\r\n",ok);me->erasing=false;
        } else {
            Passage check;
            ok=ok && journal_get(&me->journal,me->slot,&check) && check.id==me->pending.id;
            if (ok) ++me->journal.count;
            lane_stat_add(&metric[STORE_TIME],(HAL_GetTick()-me->started)*1000U);
            record_done(me,me->pending,ok);me->chunk=0;
        }
        HAL_GPIO_WritePin(GPIOA,GPIO_PIN_8,GPIO_PIN_RESET);return Q_TRAN(&ledger_idle);
    }
    return Q_SUPER(&ledger_active);
}
void vApplicationTickHook(void)
{
    BaseType_t wake=pdFALSE;QF_TICK_FROM_ISR(&wake,0);portYIELD_FROM_ISR(wake);
}
void QF_onStartup(void) {}
void QF_onCleanup(void) {}
_Noreturn void Q_onError(char const *module,int_t id)
{
    taskDISABLE_INTERRUPTS();
    uart_online=false;
    lane_print("FATAL qp=%s id=%d t_ms=%lu rq=%u cq=%u lq=%u pool=%u irq=%lu current=%s\r\n",
      module,id,(unsigned long)HAL_GetTick(),(unsigned)uxQueueMessagesWaitingFromISR(range.super.eQueue),
      (unsigned)uxQueueMessagesWaitingFromISR(climate.super.eQueue),(unsigned)uxQueueMessagesWaitingFromISR(ledger.super.eQueue),
      (unsigned)QF_getPoolMin(1),(unsigned long)__get_IPSR(),pcTaskGetName(NULL));
    for (;;) {}
}
void lane_run(UART_HandleTypeDef *uart)
{
    lane_os_init();QF_init();
    range.calibrated=board_init();
    (void)journal_open(&ledger.journal,lane_flash_io());
    lane_print("BOOT product=LaneLedger lab=5 build=%s mcu=C031C6 sysclk=%lu timer=HAL-ms records=%u damaged=%u\r\n",
      FW_SOURCE,(unsigned long)HAL_RCC_GetSysClockFreq(),ledger.journal.count,ledger.journal.damaged);
    pin_mode((Pin){GPIOA,GPIO_PIN_4|GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10},GPIO_MODE_OUTPUT_PP,GPIO_NOPULL);
    QActive_ctor(&range.super,Q_STATE_CAST(&range_initial));
    QActive_ctor(&climate.super,Q_STATE_CAST(&climate_initial));
    QActive_ctor(&ledger.super,Q_STATE_CAST(&ledger_initial));
    QTimeEvt_ctorX(&range.ping,&range.super,TRIGGER,0);
    QTimeEvt_ctorX(&range.transit_timeout,&range.super,PASS_EXPIRE,0);
    QTimeEvt_ctorX(&range.timeout,&range.super,EXPIRE,0);
    QTimeEvt_ctorX(&range.adc_tick,&range.super,SAMPLE_ADC,0);
    QTimeEvt_ctorX(&range.adc_done,&range.super,READ_ADC,0);
    QTimeEvt_ctorX(&climate.period,&climate.super,REQUEST_TEMP,0);
    QTimeEvt_ctorX(&climate.ready,&climate.super,CONVERTED,0);
    QTimeEvt_ctorX(&ledger.service,&ledger.super,SERVICE,0);
    QTimeEvt_ctorX(&ledger.status,&ledger.super,STATUS_DUE,0);
    QTimeEvt_ctorX(&ledger.write,&ledger.super,WRITE_POLL,0);
    QF_poolInit(events,sizeof events,sizeof events[0]);
    QActive_setAttr(&ledger.super,TASK_NAME_ATTR,"ledger");
    QActive_setAttr(&climate.super,TASK_NAME_ATTR,"climate");
    QActive_setAttr(&range.super,TASK_NAME_ATTR,"range");
    QActive_start(&ledger.super,1,ledger_q,24,ledger_stack,sizeof ledger_stack,NULL);
    QActive_start(&climate.super,2,climate_q,6,climate_stack,sizeof climate_stack,NULL);
    QActive_start(&range.super,3,range_q,12,range_stack,sizeof range_stack,NULL);
    lane_os_register(range.super.thread,climate.super.thread,ledger.super.thread);
    for (unsigned i=0;i<2;++i) pin_mode(echo[i],GPIO_MODE_IT_RISING_FALLING,GPIO_PULLDOWN);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn,3,0);HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn,3,0);HAL_NVIC_EnableIRQ(USART2_IRQn);
    uart_online=true;__HAL_UART_ENABLE_IT(uart,UART_IT_RXNE);__HAL_UART_ENABLE_IT(uart,UART_IT_ERR);
    (void)QF_run();
}

void vApplicationGetIdleTaskMemory(StaticTask_t **task,StackType_t **stack,uint32_t *depth)
{
    static StaticTask_t idle_tcb;
    static StackType_t idle_stack[configMINIMAL_STACK_SIZE];
    *task=&idle_tcb;*stack=idle_stack;*depth=configMINIMAL_STACK_SIZE;
}
