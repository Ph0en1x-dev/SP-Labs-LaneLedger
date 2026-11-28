#include "wokwi-api.h"
#include <string.h>

/* Test equipment: virtual echo pulses, analog threshold, bus fault clamp and
   actual 115200-baud command bytes. No application calls or shared RAM. */
static pin_t trig[2],echo[2],dac,sda;
static timer_t rise[2],fall[2];
static uart_dev_t uart;
static uint32_t mode;
static bool occupied[2],unknown[2],started,ended;
static unsigned pulse_width[2];
static unsigned last_ms,last_command;

static void low(void *ctx) { pin_write(echo[(uintptr_t)ctx],LOW); }
static void high(void *ctx)
{
    unsigned side=(uintptr_t)ctx;
    pin_write(echo[side],HIGH);timer_start(fall[side],pulse_width[side],false);
}
static void triggered(void *ctx,pin_t pin,uint32_t value)
{
    (void)pin;(void)value;
    unsigned side=(uintptr_t)ctx;
    if (unknown[side]) return;
    pulse_width[side]=occupied[side]?3000U:9000U;
    timer_start(rise[side],150,false);
}
static void send(const char *text) { uart_write(uart,(uint8_t *)text,strlen(text)); }
static void mask(unsigned n) { occupied[0]=(n&1U)!=0;occupied[1]=(n&2U)!=0; }
static void route(unsigned phase,bool reverse)
{
    unsigned n=phase<400?0:phase<1000?1:phase<1600?3:phase<2200?2:0;
    if (reverse) n=((n&1U)<<1)|((n&2U)>>1);
    mask(n);
}
static void tick(void *ctx)
{
    (void)ctx;
    unsigned ms=get_sim_nanos()/1000000U;
    if (ms==last_ms) return;
    last_ms=ms;
    unknown[0]=unknown[1]=false;
    pin_mode(sda,INPUT);
    pin_dac_write(dac,2.5f);
    mask(0);
    if ((mode==2U || mode==6U) && ms<2000U) { unknown[0]=true;pin_mode(sda,OUTPUT_LOW); }
    if ((mode==1U || mode==3U) && ms>=10000U) {
        unsigned cycle=(ms-10000U)/60000U;
        route((ms-10000U)%60000U,(cycle&1U)!=0);
    }
    if ((mode==2U || mode==6U) && ms>=10000U && ms<250000U) {
        unsigned cycle=(ms-10000U)/4000U;
        route((ms-10000U)%4000U,(cycle&1U)!=0);
    }
    if ((mode==2U || mode==6U) && ms>=250000U && ms<280000U) {
        unsigned t=ms-250000U;
        if (t<3000U) mask(t<500?0:t<2000?3:0);
        else if (t<7000U) mask(t<3500?0:t<4100?1:t<4700?3:t<5300?1:0);
        else if (t<11000U) mask(t<7500?0:t<8100?2:t<8700?3:t<9300?2:0);
        else if (t<16000U) { mask(t<11500?0:1);pin_dac_write(dac,0.0f); }
        else if (t<21000U) { mask(t<16500?0:t<19000?1:0);unknown[0]=t>=17200 && t<18500;pin_dac_write(dac,5.0f); }
        else if (t<25000U) pin_mode(sda,OUTPUT_LOW);
        else mask(0);
    }
    if ((mode==2U || mode==6U) && ms>=280000U && ms<420000U) {
        unsigned t=ms-280000U,cycle=t/4000U,phase=t%4000U;
        route(phase,(cycle&1U)!=0);
        /* Seeded phase offsets place physical zone entry during RAM export. */
        unsigned export_phase=150U+(cycle*97U)%350U;
        if (phase==export_phase) send("export\n");
        if (phase==3000U) send("zones\nthreshold\n");
    }
    if ((mode==2U || mode==6U) && ms>=420000U && ms<440000U) {
        unsigned t=ms-420000U;
        unsigned interval=t<5000?200:t<10000?50:t<15000?10:1;
        if (ms-last_command>=interval) { send("status\n");last_command=ms; }
    }
    unsigned fault_start=mode==6U?450000U:10000U;
    if ((mode==4U || mode==6U) && ms>=fault_start && ms<fault_start+300000U) {
        unsigned phase=(ms-fault_start)%10000U;
        if (phase>=600U && phase<4500U) {
            mask(1);
            if (phase>=1200U) pin_dac_write(dac,0.0f);
        }
        if (phase>=5500U && phase<8400U) {
            mask(1);
            unknown[0]=phase>=6200U && phase<7500U;
            if (phase>=6500U) pin_dac_write(dac,5.0f);
        }
        if (phase==1400U || phase==6600U) send("threshold\nzones\nstatus\n");
    }
    unsigned end=mode==6U?750000U:mode==1U?3600000U:mode==2U?450000U:mode==3U?240000U:310000U;
    if (!started && ms>=5000U) { send("stats\nstatus\n");started=true; }
    if (mode==1U && ms%60000U==30000U) send("status\n");
    if ((mode==2U || mode==6U) && (ms==248000U || ms==278000U || ms==418000U)) send("stats\nstatus\n");
    if ((mode==2U || mode==6U) && ms==445000U) send("reset-session\nstatus\nexport\n");
    if (!ended && ms>=end-2000U) { send("stats\nstatus\n");ended=true; }
}
void chip_init(void)
{
    mode=attr_read(attr_init("mode",0));
    trig[0]=pin_init("TRIGA",INPUT);trig[1]=pin_init("TRIGB",INPUT);
    echo[0]=pin_init("ECHOA",OUTPUT_LOW);echo[1]=pin_init("ECHOB",OUTPUT_LOW);
    dac=pin_init("ADC",ANALOG);sda=pin_init("SDA",INPUT);
    pin_t tx=pin_init("TX",OUTPUT_HIGH),rx=pin_init("RX",INPUT);
    uart_config_t config={.rx=rx,.tx=tx,.baud_rate=115200};uart=uart_init(&config);
    for (unsigned i=0;i<2U;++i) {
        timer_config_t r={.callback=high,.user_data=(void *)(uintptr_t)i};rise[i]=timer_init(&r);
        timer_config_t f={.callback=low,.user_data=(void *)(uintptr_t)i};fall[i]=timer_init(&f);
        pin_watch_config_t watch={.edge=FALLING,.pin_change=triggered,.user_data=(void *)(uintptr_t)i};
        pin_watch(trig[i],&watch);
    }
    timer_config_t clock={.callback=tick};timer_t clock_id=timer_init(&clock);
    timer_start(clock_id,1000,true);
}
