#include "lane_board.h"
#include "lane_sensors.h"
#include "zones.h"
#include <stdio.h>

typedef struct { GPIO_TypeDef *port; uint16_t pin; } Pin;
static const Pin trigger[2] = {{GPIOA, GPIO_PIN_6}, {GPIOB, GPIO_PIN_0}};
static const Pin echo[2] = {{GPIOA, GPIO_PIN_7}, {GPIOB, GPIO_PIN_10}};
static const Pin adc_mark = {GPIOB, GPIO_PIN_4};
static ADC_HandleTypeDef adc;
static const uint32_t ping_period_ms = 70;
static const uint32_t echo_limit_us = 30000;
static const uint32_t adc_period_ms = 40;
static const uint32_t temp_period_ms = 1000;

static void pin_mode(Pin pin, uint32_t mode, uint32_t pull)
{
    GPIO_InitTypeDef init = {.Pin = pin.pin, .Mode = mode, .Pull = pull,
                             .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(pin.port, &init);
}
static void put(Pin pin, GPIO_PinState state) { HAL_GPIO_WritePin(pin.port, pin.pin, state); }
static GPIO_PinState get(Pin pin) { return HAL_GPIO_ReadPin(pin.port, pin.pin); }
/* SysTick runs at HCLK with a 1 ms reload. Read across a possible IRQ. */
static uint32_t micros(void)
{
    uint32_t before, after, ticks;
    do {
        before = HAL_GetTick();
        ticks = SysTick->VAL;
        after = HAL_GetTick();
    } while (before != after);
    const uint32_t clocks_per_us = (SysTick->LOAD + 1U) / 1000U;
    return before * 1000U + (SysTick->LOAD - ticks) / clocks_per_us;
}
static uint32_t elapsed(uint32_t since) { return micros() - since; }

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
    const uint32_t started=micros();
    const uint32_t tick_started=HAL_GetTick();
    if (get(echo[side]) != GPIO_PIN_RESET) return IO_FAULT;
    put(trigger[side], GPIO_PIN_SET);
    while (elapsed(started) < 12U && HAL_GetTick()-tick_started < 2U) {}
    put(trigger[side], GPIO_PIN_RESET);
    while (get(echo[side]) == GPIO_PIN_RESET)
        if (elapsed(started) >= echo_limit_us || HAL_GetTick()-tick_started >= 30U) return IO_TIMEOUT;
    const uint32_t raised=micros();
    while (get(echo[side]) == GPIO_PIN_SET)
        if (elapsed(started) >= echo_limit_us || HAL_GetTick()-tick_started >= 30U) return IO_TIMEOUT;
    *width=elapsed(raised);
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
    const uint32_t t = micros();
    while (elapsed(t) < 5U) {}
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

void lane_run(UART_HandleTypeDef *uart)
{
    Bmp bmp={.bus={NULL,read_reg,write_reg}};
    LaneZones zones={0};
    Io adc_result=IO_FAULT, temp_result=IO_FAULT, ech[2]={IO_FAULT,IO_FAULT};
    uint16_t raw=0,mv=0,suggest=750,us[2]={0},mm[2]={0};
    int16_t temp=200;
    bool cal_ready=false, temp_pending=false, self=false;
    printf("laneledger lab2 sysclk=%lu\r\n",(unsigned long)HAL_RCC_GetSysClockFreq());
    const bool adc_ready=board_init();
    zones_offer_threshold(&zones,suggest);
    uint32_t next=HAL_GetTick()+120U;
    uint32_t next_adc=next,next_ping=next+12U,next_temp=next+6U,temp_read_at=0;
    uint32_t next_log=next+500U;
    unsigned side=0, ping_count=0;
    for (;;) {
        uint32_t now=HAL_GetTick();
        if (due(now,next_adc)) {
            next_adc=now+adc_period_ms;
            adc_result=adc_ready ? read_adc(&raw) : IO_FAULT;
            if (adc_result == IO_OK) adc_result=adc_threshold(raw,&mv,&suggest);
            if (adc_result == IO_OK) zones_offer_threshold(&zones,suggest);
        }
        if (temp_pending && due(now,temp_read_at)) {
            temp_result=bmp_read_temp(&bmp,&temp);
            if (temp_result != IO_OK) cal_ready=false;
            temp_pending=false;
        }
        if (due(now,next_temp)) {
            next_temp+=temp_period_ms;
            if (!cal_ready) {
                Io open_rc=bmp_open(&bmp);
                cal_ready=open_rc==IO_OK;
                if (!cal_ready) temp_result=open_rc;
            }
            if (cal_ready) {
                Io rc=bmp_start(&bmp);
                if (rc == IO_OK) {
                    temp_pending=true;
                    temp_read_at=HAL_GetTick()+6U;
                } else {
                    temp_result=rc;
                    cal_ready=false;
                }
            }
        }
        now=HAL_GetTick();
        if (due(now,next_ping)) {
            next_ping=now+ping_period_ms;
            us[side]=mm[side]=0;
            ech[side]=ping(side,&us[side]);
            if (ech[side] == IO_OK)
                ech[side]=echo_distance(us[side],temp_result==IO_OK ? temp : 200,&mm[side]);
            zones_sample(&zones,side,ech[side]==IO_OK,mm[side]);
            side^=1U;
            ++ping_count;
        }
        if (!self && ping_count>=2U && !temp_pending) {
            self=true;
            printf("self,A=%s,B=%s,bmp=%s,id=%02x,adc=%s\r\n",
                   io_name(ech[0]),io_name(ech[1]),io_name(temp_result),
                   (unsigned)bmp.id,io_name(adc_result));
        }
        if (due(now,next_log)) {
            next_log+=500U;
            printf("sample,ms=%lu,A=%s/%u/%u/%s,B=%s/%u/%u/%s,bmp=%s/%d/%u,corr=%u,adc=%s/%u/%u,requested=%u,active=%u,lock=%u\r\n",
                   (unsigned long)now,io_name(ech[0]),us[0],mm[0],zone_name(zones.side[0].state),
                   io_name(ech[1]),us[1],mm[1],zone_name(zones.side[1].state),
                   io_name(temp_result),temp_result==IO_OK ? (int)temp : 200,(unsigned)bmp.ut,
                   (unsigned)(temp_result==IO_OK),io_name(adc_result),raw,mv,
                   suggest,zones.active_mm,(unsigned)zones.locked);
            HAL_GPIO_TogglePin(Led_GPIO_Port,Led_Pin);
        }
        if (__HAL_UART_GET_FLAG(uart, UART_FLAG_RXNE)) {
            uint8_t ch=(uint8_t)uart->Instance->RDR;
            if (ch=='n') {
                uint8_t dummy;
                Io fault=read_reg(NULL,0x76,0xd0,&dummy,1);
                printf("inject,addr=76,rc=%s\r\n",io_name(fault));
                if (fault!=IO_OK) {
                    temp_result=fault;
                    cal_ready=false;
                    temp_pending=false;
                    next_temp=HAL_GetTick()+1000U;
                }
            }
        }
        if (__HAL_UART_GET_FLAG(uart, UART_FLAG_ORE)) __HAL_UART_CLEAR_OREFLAG(uart);
    }
}
