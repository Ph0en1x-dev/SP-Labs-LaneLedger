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
static uint32_t elapsed(uint32_t since) { return micros() - since; }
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
    printf("init,adc=%u\r\n",(unsigned)init);
    const HAL_StatusTypeDef cal = init == HAL_OK ? HAL_ADCEx_Calibration_Start(&adc) : HAL_ERROR;
    printf("init,cal=%u\r\n",(unsigned)cal);
    return init == HAL_OK && cal == HAL_OK && HAL_ADC_ConfigChannel(&adc, &channel) == HAL_OK;
}

static Io read_adc(uint16_t *raw)
{
    put(adc_mark, GPIO_PIN_SET);
    HAL_StatusTypeDef rc=HAL_ADC_Start(&adc);
    if (rc == HAL_OK) {
        rc=HAL_ADC_PollForConversion(&adc, 2);
        if (rc == HAL_OK) *raw=(uint16_t)HAL_ADC_GetValue(&adc);
        (void)HAL_ADC_Stop(&adc);
    }
    put(adc_mark, GPIO_PIN_RESET);
    return rc == HAL_OK ? IO_OK : rc == HAL_TIMEOUT ? IO_TIMEOUT : IO_FAULT;
}

static Io ping(unsigned side, uint16_t *width)
{
    const uint32_t tick_started=HAL_GetTick();
    if (get(echo[side]) != GPIO_PIN_RESET) return IO_FAULT;
    put(trigger[side], GPIO_PIN_SET);short_wait(12);
    put(trigger[side], GPIO_PIN_RESET);
    while (get(echo[side]) == GPIO_PIN_RESET)
        if (HAL_GetTick()-tick_started>=30U) return IO_TIMEOUT;
    const uint16_t raised=lane_short_timer();
    while (get(echo[side]) == GPIO_PIN_SET)
        if (HAL_GetTick()-tick_started>=30U) return IO_TIMEOUT;
    *width=(uint16_t)(lane_short_timer()-raised);
    return IO_OK;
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
    const uint32_t start = micros();
    while (!line_high(SCL)) if (elapsed(start)>=150U) return IO_TIMEOUT;
    return IO_OK;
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

static bool due(uint32_t now, uint32_t next) { return (int32_t)(now - next) >= 0; }

enum { M_ADC, M_PING, M_TEMP, M_ROUTE, M_STORE, M_CMD, M_LOG, M_LOOP, M_RX, M_COUNT };
static LaneStat metric[M_COUNT];
static LanePeriod releases[3];
static const char *const metric_name[M_COUNT]={"adc","ping","bmp","route","store","command","log","loop","reply"};
static volatile uint8_t rx[256];
static volatile uint32_t rx_time[256];
static volatile uint16_t rx_write,rx_read;
static volatile uint32_t rx_dropped,rx_ore;
static volatile uint32_t tx_faults;
static Bmp bmp;
static LaneZones zones;
static PassageTracker tracker;
static Journal journal;
static Passage recent[64];
static unsigned recent_count,recent_next,store_errors,results;
static uint32_t first_valid[4];
static Io adc_result=IO_FAULT,temp_result=IO_FAULT,ech[2]={IO_FAULT,IO_FAULT};
static uint16_t raw,mv,suggest=750,us[2],mm[2];
static int16_t temp=200;

enum { EV_FIRST, EV_ZONE, EV_BMP, EV_PASS };
typedef struct { uint32_t stamp; uint16_t tag,side,mm,active,locked,rc,id; Passage pass; } Notice;
static QueueHandle_t notices;
static TaskHandle_t io_handle,zone_handle,bmp_handle;
static uint32_t notice_lost;
static bool adc_ready;
static void notice(Notice *event)
{
    if (xQueueSend(notices,event,0)!=pdPASS) { taskENTER_CRITICAL();++notice_lost;taskEXIT_CRITICAL(); }
}
static void first_notice(unsigned sensor)
{
    if (!first_valid[sensor]) {
        first_valid[sensor]=micros();
        Notice e={.tag=EV_FIRST,.side=sensor,.stamp=first_valid[sensor]};notice(&e);
    }
}

int lane_putchar(UART_HandleTypeDef *uart, int ch)
{
    uint8_t byte=(uint8_t)ch;
    HAL_StatusTypeDef rc=HAL_UART_Transmit(uart,&byte,1,100U);
    if (rc!=HAL_OK) {
        ++tx_faults;
        /* HAL's blocking-TX timeout also clears receive IRQs. Our RX ring is
           independent of HAL receive state and must remain able to recover. */
        __HAL_UART_ENABLE_IT(uart,UART_IT_RXNE);
        __HAL_UART_ENABLE_IT(uart,UART_IT_ERR);
        return EOF;
    }
    return ch;
}

void USART2_IRQHandler(void)
{
    const uint32_t flags=USART2->ISR;
    if (flags & USART_ISR_ORE) { ++rx_ore; USART2->ICR=USART_ICR_ORECF; }
    if (flags & USART_ISR_RXNE_RXFNE) {
        uint8_t ch=(uint8_t)USART2->RDR;
        uint16_t next=(rx_write+1U)&255U;
        if (next==rx_read) ++rx_dropped;
        else {
            rx[rx_write]=ch;
            if (ch=='\n') rx_time[rx_write]=micros();
            __DMB(); rx_write=next;
        }
    }
    USART2->ICR=USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;
    if (io_handle) {
        BaseType_t woken=pdFALSE;
        vTaskNotifyGiveFromISR(io_handle,&woken);portYIELD_FROM_ISR(woken);
    }
}
static void measured(unsigned which,uint32_t started)
{
    uint32_t dt=elapsed(started);
    lane_stat_add(&metric[which],dt);

}
static void result_line(const char *prefix,const Passage *p)
{
    printf("%s id=%lu dir=%u a_ms=%lu b_ms=%lu transit_ms=%lu valid=%u kind=%s\r\n",
           prefix,(unsigned long)p->id,p->direction,(unsigned long)p->a_ms,
           (unsigned long)p->b_ms,(unsigned long)p->transit_ms,p->valid,passage_kind(p->kind));
}
static void record_result(Passage *p)
{
    uint32_t t=micros();
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_8,GPIO_PIN_SET);
    bool saved=journal_append(&journal,p);
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_8,GPIO_PIN_RESET);
    measured(M_STORE,t);
    if (!saved) { ++store_errors; p->id=0; }
    recent[recent_next]=*p;
    recent_next=(recent_next+1U)%64U;
    if (recent_count<64U) ++recent_count;
    ++results;
    t=micros();
    printf("RESULT t_us=%lu stored=%u ",(unsigned long)micros(),saved);
    result_line("pass",p);
    measured(M_LOG,t);
}
static void route_poll(uint32_t now)
{
    Passage p;
    bool known=zones.side[0].state!=ZONE_UNKNOWN && zones.side[1].state!=ZONE_UNKNOWN;
    uint8_t mask=(zones.side[0].state==ZONE_PRESENT ? 1U:0U) |
                 (zones.side[1].state==ZONE_PRESENT ? 2U:0U);
    uint32_t t=micros();
    bool ready=passage_observe(&tracker,now,known,mask,&p);
    measured(M_ROUTE,t);
    if (ready) { Notice e={.tag=EV_PASS,.stamp=micros(),.pass=p};notice(&e); }
}
static void stats(void)
{
    for (unsigned i=0;i<M_COUNT;++i) {
        LaneStat copy;taskENTER_CRITICAL();copy=metric[i];taskEXIT_CRITICAL();
        LaneStat *s=&copy;
        printf("STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu\r\n",metric_name[i],
            (unsigned long)s->n,(unsigned long)(s->n?s->min:0),
            (unsigned long)(s->n?s->sum/s->n:0),(unsigned long)s->max);
    }
    for (unsigned i=0;i<3;++i) {
        LanePeriod copy;taskENTER_CRITICAL();copy=releases[i];taskEXIT_CRITICAL();
        LanePeriod *s=&copy;
        printf("PERIOD name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu late_us=%lu missed=%lu\r\n",
            metric_name[i],(unsigned long)s->interval.n,
            (unsigned long)s->interval.min,
            (unsigned long)(s->interval.n ? s->interval.sum/s->interval.n:0),
            (unsigned long)s->interval.max,(unsigned long)s->late_max,(unsigned long)s->missed);
    }
    struct mallinfo heap=mallinfo();

    printf("MEM t_ms=%lu stack=%lu stack_reserved=1024 heap_arena=%u heap_used=%u load_permille=%lu rx_drop=%lu ore=%lu\r\n",
        (unsigned long)HAL_GetTick(),(unsigned long)lane_stack_used(),(unsigned)heap.arena,
        (unsigned)heap.uordblks,(unsigned long)lane_os_load(),
        (unsigned long)rx_dropped,(unsigned long)rx_ore);
    lane_os_report();
    printf("QUEUE lost=%lu waiting=%u\r\n",(unsigned long)notice_lost,(unsigned)uxQueueMessagesWaiting(notices));
}
static void status(void)
{
    printf("STATUS t_ms=%lu A=%s B=%s bmp=%s id=%02x temp_dc=%d fallback=%u adc=%s raw=%u requested=%u active=%u lock=%u ab=%lu ba=%lu results=%u records=%u damaged=%u store_errors=%u rx_drop=%lu ore=%lu tx_faults=%lu\r\n",
        (unsigned long)HAL_GetTick(),zone_name(zones.side[0].state),zone_name(zones.side[1].state),
        io_name(temp_result),bmp.id,temp_result==IO_OK?temp:200,temp_result!=IO_OK,
        io_name(adc_result),raw,suggest,zones.active_mm,zones.locked,
        (unsigned long)tracker.ab_count,(unsigned long)tracker.ba_count,results,
        journal.count,journal.damaged,store_errors,(unsigned long)rx_dropped,
        (unsigned long)rx_ore,(unsigned long)tx_faults);
}
static void command(const char *line,uint32_t received)
{
    uint32_t start=micros();
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_9,GPIO_PIN_SET);
    lane_stat_add(&metric[M_RX],start-received);
    printf("ACK t_us=%lu rx_us=%lu latency_us=%lu cmd=%s\r\n",
        (unsigned long)start,(unsigned long)received,(unsigned long)(start-received),line);
    if (!strcmp(line,"zones")) {
        printf("ZONES A=%s/%u B=%s/%u echo_A_us=%u echo_B_us=%u\r\n",
            zone_name(zones.side[0].state),zones.side[0].filtered,
            zone_name(zones.side[1].state),zones.side[1].filtered,us[0],us[1]);
    } else if (!strcmp(line,"threshold")) {
        printf("THRESHOLD requested_mm=%u active_mm=%u locked=%u\r\n",suggest,zones.active_mm,zones.locked);
    } else if (!strcmp(line,"reset-session")) {
        taskENTER_CRITICAL();tracker.ab_count=tracker.ba_count=0;taskEXIT_CRITICAL();
        puts("SESSION reset=1 journal_unchanged=1\r");
    } else if (!strcmp(line,"status")) status();
    else if (!strcmp(line,"stats") || !strcmp(line,"tasks")) stats();
    else if (!strcmp(line,"export")) {
        HAL_GPIO_WritePin(GPIOA,GPIO_PIN_10,GPIO_PIN_SET);
        unsigned exported=0;
        for (unsigned i=0;i<JOURNAL_SLOTS;++i) {
            Passage p;
            if (journal_get(&journal,i,&p)) { result_line("RECORD",&p); ++exported; }
        }
        printf("EXPORT persistent=%u volatile_recent=%u\r\n",exported,recent_count);
        for (unsigned i=0;i<recent_count;++i) {
            unsigned slot=(recent_next+64U-recent_count+i)%64U;
            result_line("RECENT",&recent[slot]);
        }
        HAL_GPIO_WritePin(GPIOA,GPIO_PIN_10,GPIO_PIN_RESET);
    } else if (!strcmp(line,"erase-journal")) {
        bool empty=zones.side[0].state==ZONE_FREE && zones.side[1].state==ZONE_FREE;
        bool ok=empty && lane_flash_erase();
        if (ok) (void)journal_open(&journal,lane_flash_io());
        printf("ERASE empty=%u ok=%u\r\n",empty,ok);
    } else puts("ERROR command\r");
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_9,GPIO_PIN_RESET);
}
static void uart_poll(void)
{
    static char line[48]; static unsigned length;
    static bool discard;
    static uint32_t dropped;
    if (dropped!=rx_dropped) { dropped=rx_dropped; length=0; discard=true; }
    unsigned budget=64;
    while (budget-- && rx_read!=rx_write) {
        uint16_t pos=rx_read; uint8_t ch=rx[pos]; uint32_t stamp=rx_time[pos];
        __DMB(); rx_read=(pos+1U)&255U;
        if (ch=='\r') continue;
        if (ch=='\n') {
            if (!discard && length) { line[length]=0; command(line,stamp); }
            length=0;discard=false;
            return;
        }
        if (ch<32 || ch>126 || length+1U>=sizeof line) discard=true;
        if (!discard) line[length++]=(char)ch;
    }
}

static void sensor_task(void *arg)
{
    (void)arg;
    TickType_t last=xTaskGetTickCount();
    uint32_t next_adc=HAL_GetTick()+120U,next_ping=next_adc+12U;
    unsigned side=0;
    for (;;) {
        uint32_t loop=micros(),now=HAL_GetTick();
        if (due(now,next_adc)) {
            uint32_t t=micros();lane_release(&releases[0],t,40000);
            do { next_adc+=40U; } while (due(now,next_adc));
            adc_result=adc_ready?read_adc(&raw):IO_FAULT;
            if (adc_result==IO_OK) adc_result=adc_threshold(raw,&mv,&suggest);
            if (adc_result==IO_OK) { zones_offer_threshold(&zones,suggest);first_notice(3); }
            measured(M_ADC,t);
        }
        now=HAL_GetTick();
        if (due(now,next_ping)) {
            uint32_t t=micros();lane_release(&releases[1],t,70000);
            do { next_ping+=70U; } while (due(now,next_ping));
            us[side]=mm[side]=0;ech[side]=ping(side,&us[side]);
            if (ech[side]==IO_OK) ech[side]=echo_distance(us[side],temp_result==IO_OK?temp:200,&mm[side]);
            if (ech[side]==IO_OK) first_notice(side);
            ZoneState old=zones.side[side].state;
            zones_sample(&zones,side,ech[side]==IO_OK,mm[side]);
            if (old!=zones.side[side].state) {
                HAL_GPIO_TogglePin(GPIOA,GPIO_PIN_4);
                Notice e={.tag=EV_ZONE,.stamp=micros(),.side=side,.mm=zones.side[side].filtered,
                    .active=zones.active_mm,.locked=zones.locked,.rc=zones.side[side].state};notice(&e);
            }
            measured(M_PING,t);
            if (side==1U || ech[side]!=IO_OK) route_poll(HAL_GetTick());
            side^=1U;
        }
        if (tracker.phase && HAL_GetTick()-tracker.began_ms>=3000U) route_poll(HAL_GetTick());
        measured(M_LOOP,loop);
        vTaskDelayUntil(&last,1);
    }
}
static void bmp_task(void *arg)
{
    (void)arg;bool cal_ready=false;
    TickType_t last=xTaskGetTickCount();vTaskDelay(pdMS_TO_TICKS(126));last=xTaskGetTickCount();
    for (;;) {
        uint32_t t=micros();lane_release(&releases[2],t,1000000);
        if (!cal_ready) { temp_result=bmp_open(&bmp);cal_ready=temp_result==IO_OK; }
        if (cal_ready) temp_result=bmp_start(&bmp);
        measured(M_TEMP,t); /* Same start/open boundary as the bare-metal baseline. */
        if (cal_ready && temp_result==IO_OK) {
            vTaskDelay(pdMS_TO_TICKS(6)+1U);
            t=micros();temp_result=bmp_read_temp(&bmp,&temp);
            if (temp_result==IO_OK) first_notice(2);
            measured(M_TEMP,t); /* Conversion wait is excluded in both versions. */
        }
        if (temp_result!=IO_OK) cal_ready=false;
        Notice e={.tag=EV_BMP,.stamp=HAL_GetTick(),.rc=temp_result,.id=bmp.id};notice(&e);
        vTaskDelayUntil(&last,pdMS_TO_TICKS(1000));
    }
}
static void io_task(void *arg)
{
    (void)arg;uint32_t next_log=HAL_GetTick()+5000U;
    for (;;) {
        Notice e;unsigned budget=16;
        while (budget-- && xQueueReceive(notices,&e,0)==pdPASS) {
            uint32_t event_log_start=micros();
            switch (e.tag) {
            case EV_FIRST:
                if (e.side<2) printf("FIRST sensor=%c t_us=%lu\r\n",e.side?'B':'A',(unsigned long)e.stamp);
                else printf("FIRST sensor=%s t_us=%lu\r\n",e.side==2?"bmp":"adc",(unsigned long)e.stamp);
                break;
            case EV_ZONE:
                printf("ZONE t_us=%lu side=%c state=%s mm=%u active=%u lock=%u\r\n",(unsigned long)e.stamp,e.side?'B':'A',zone_name(e.rc),e.mm,e.active,e.locked);break;
            case EV_BMP:
                printf("BMP t_ms=%lu rc=%s id=%02x fallback=%u sample_ms=%lu\r\n",(unsigned long)HAL_GetTick(),io_name(e.rc),e.id,e.rc!=IO_OK,(unsigned long)e.stamp);break;
            case EV_PASS:record_result(&e.pass);break;
            }
            if (e.tag!=EV_PASS) measured(M_LOG,event_log_start);
        }
        uint32_t t=micros();unsigned before=metric[M_RX].n;
        uart_poll();if (metric[M_RX].n!=before) measured(M_CMD,t);
        uint32_t now=HAL_GetTick();
        if (due(now,next_log)) { next_log+=5000U;status();HAL_GPIO_TogglePin(Led_GPIO_Port,Led_Pin); }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(1)+1U);
    }
}
void lane_run(UART_HandleTypeDef *uart)
{
    lane_os_init();
#if LANE_DIAG != 0
    printf("BOOT product=LaneLedger lab=4 diagnostic=%u build=%s\r\n",(unsigned)LANE_DIAG,FW_SOURCE);
    lane_os_diagnostic();
    for (;;) {}
#endif
    bmp=(Bmp){.bus={NULL,read_reg,write_reg}};
    struct mallinfo before=mallinfo();
    printf("HEAP stage=before_init arena=%u used=%u\r\n",(unsigned)before.arena,(unsigned)before.uordblks);
    adc_ready=board_init();
    pin_mode((Pin){GPIOA,GPIO_PIN_4|GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10},GPIO_MODE_OUTPUT_PP,GPIO_NOPULL);
    HAL_GPIO_WritePin(GPIOA,GPIO_PIN_4|GPIO_PIN_8|GPIO_PIN_9|GPIO_PIN_10,GPIO_PIN_RESET);
    (void)journal_open(&journal,lane_flash_io());zones_offer_threshold(&zones,suggest);
    printf("BOOT product=LaneLedger lab=4 build=%s mcu=C031C6 sysclk=%lu timer=HAL-ms records=%u damaged=%u\r\n",
        FW_SOURCE,(unsigned long)HAL_RCC_GetSysClockFreq(),journal.count,journal.damaged);
    notices=xQueueCreate(16,sizeof(Notice));configASSERT(notices);
    configASSERT(xTaskCreate(sensor_task,"zones",224,NULL,3,&zone_handle)==pdPASS);
    configASSERT(xTaskCreate(bmp_task,"bmp",224,NULL,2,&bmp_handle)==pdPASS);
    configASSERT(xTaskCreate(io_task,"io",384,NULL,1,&io_handle)==pdPASS);
    lane_os_register(zone_handle,bmp_handle,io_handle);
    struct mallinfo after=mallinfo();
    printf("HEAP stage=after_init arena=%u used=%u\r\n",(unsigned)after.arena,(unsigned)after.uordblks);
    HAL_NVIC_SetPriority(USART2_IRQn,3,0);HAL_NVIC_EnableIRQ(USART2_IRQn);
    __HAL_UART_ENABLE_IT(uart,UART_IT_RXNE);__HAL_UART_ENABLE_IT(uart,UART_IT_ERR);
    vTaskStartScheduler();lane_assert("scheduler",0);
}
