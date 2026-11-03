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
static uint16_t micros(void) { return (uint16_t)TIM3->CNT; }
static uint16_t elapsed(uint16_t since) { return (uint16_t)(micros() - since); }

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
    __HAL_RCC_TIM3_CLK_ENABLE();
    TIM3->PSC = HAL_RCC_GetPCLK1Freq()/1000000U - 1U;
    TIM3->ARR = 0xffffU;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->CR1 = TIM_CR1_CEN;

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
    return HAL_ADC_Init(&adc) == HAL_OK &&
           HAL_ADCEx_Calibration_Start(&adc) == HAL_OK &&
           HAL_ADC_ConfigChannel(&adc, &channel) == HAL_OK;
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
    const uint16_t started=micros();
    if (get(echo[side]) != GPIO_PIN_RESET) return IO_FAULT;
    put(trigger[side], GPIO_PIN_SET);
    while (elapsed(started) < 12U) {}
    put(trigger[side], GPIO_PIN_RESET);
    while (get(echo[side]) == GPIO_PIN_RESET)
        if (elapsed(started) >= echo_limit_us) return IO_TIMEOUT;
    const uint16_t raised=micros();
    while (get(echo[side]) == GPIO_PIN_SET)
        if (elapsed(started) >= echo_limit_us) return IO_TIMEOUT;
    *width=elapsed(raised);
    return IO_OK;
}

static Io i2c_result(I2C_HandleTypeDef *i2c, HAL_StatusTypeDef status)
{
    if (status == HAL_OK) return IO_OK;
    uint32_t flags=HAL_I2C_GetError(i2c);
    if (status == HAL_TIMEOUT || (flags & HAL_I2C_ERROR_TIMEOUT)) return IO_TIMEOUT;
    if (flags & HAL_I2C_ERROR_AF) return IO_NACK;
    return IO_FAULT;
}

static Io read_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t *p, size_t len)
{
    I2C_HandleTypeDef *i2c=ctx;
    return i2c_result(i2c, HAL_I2C_Mem_Read(i2c, (uint16_t)addr << 1,
                      reg, I2C_MEMADD_SIZE_8BIT, p, (uint16_t)len, 6));
}

static Io write_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t value)
{
    I2C_HandleTypeDef *i2c=ctx;
    return i2c_result(i2c, HAL_I2C_Mem_Write(i2c, (uint16_t)addr << 1,
                      reg, I2C_MEMADD_SIZE_8BIT, &value, 1, 6));
}

static bool due(uint32_t now, uint32_t next) { return (int32_t)(now - next) >= 0; }

void lane_run(I2C_HandleTypeDef *i2c, UART_HandleTypeDef *uart)
{
    Bmp bmp={.bus={i2c,read_reg,write_reg}};
    LaneZones zones={0};
    Io adc_result=IO_FAULT, temp_result=IO_FAULT, ech[2]={IO_FAULT,IO_FAULT};
    uint16_t raw=0,mv=0,suggest=750,us[2]={0},mm[2]={0};
    int16_t temp=200;
    bool cal_ready=false, temp_pending=false, self=false;
    const bool adc_ready=board_init();
    zones_offer_threshold(&zones,suggest);
    uint32_t next=HAL_GetTick()+120U;
    uint32_t next_adc=next,next_ping=next+12U,next_temp=next+6U,temp_read_at=0;
    uint32_t next_log=next+500U;
    unsigned side=0, ping_count=0;
    printf("laneledger lab2 sysclk=%lu\\r\\n",(unsigned long)HAL_RCC_GetSysClockFreq());
    for (;;) {
        uint32_t now=HAL_GetTick();
        if (due(now,next_adc)) {
            next_adc+=adc_period_ms;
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
                temp_result=bmp_open(&bmp);
                cal_ready=temp_result==IO_OK;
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
            printf("self,A=%s,B=%s,bmp=%s,id=%02x,adc=%s\\r\\n",
                   io_name(ech[0]),io_name(ech[1]),io_name(temp_result),
                   (unsigned)bmp.id,io_name(adc_result));
        }
        if (due(now,next_log)) {
            next_log+=500U;
            printf("sample,ms=%lu,A=%s/%u/%u/%s,B=%s/%u/%u/%s,bmp=%s/%d/%u,corr=%u,adc=%s/%u/%u,requested=%u,active=%u,lock=%u\\r\\n",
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
                Io fault=read_reg(i2c,0x76,0xd0,&dummy,1);
                printf("inject,addr=76,rc=%s\\r\\n",io_name(fault));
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
