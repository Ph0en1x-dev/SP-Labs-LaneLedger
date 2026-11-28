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
    /* Independent boundary input: repeat known episodes and read them back. */
    if (ms>=2000U && ms<26000U) {
        unsigned cycle=(ms-2000U)/4000U;
        route((ms-2000U)%4000U,cycle&1U);
    }
    if (ms>=27000U && ms<32000U) {
        mask(1); if (ms>=27800U) pin_dac_write(dac,0.0f);
        if (ms>=28200U && ms<29400U) unknown[0]=true;
    }
    if (ms>=33000U && ms<37300U) mask(1);
    if (ms>=38500U && ms<41000U) pin_mode(sda,OUTPUT_LOW);
    if (ms==900U) send("status\n");
    if (ms==2750U) send("erase-");
    if (ms==2880U) send("journal\n");
    if (ms==3500U) send("status\n");

    if (ms==1200U) send("status\n");
    if (ms==1900U || ms==26600U || ms==29800U || ms==41000U) send("status\n");
    if (ms==7000U || ms==15000U || ms==23000U) send("export\n");
    if (ms==27700U || ms==28400U || ms==30000U) send("threshold\n");
    if (ms==28500U || ms==30500U) send("zones\n");
    if (ms==42000U) send("reset-session\n");
    if (ms==42300U) send("status\n");
    if (ms==42600U) send("export\n");
    if (ms==45700U) send("stats\n");
    if (ms==46500U) send("QSTAT\n");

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
