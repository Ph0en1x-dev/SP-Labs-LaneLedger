#include "lane_sensors.h"
#include "zones.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wokwi_vector.h"

typedef struct { unsigned step; Io fault; uint8_t id; } Fake;
static const uint8_t bosch[22]={0x01,0x98,0xff,0xb8,0xc7,0xd1,0x7f,0xe5,0x7f,0xf5,0x5a,0x71,
                               0x18,0x2e,0x00,0x04,0x80,0x00,0xdd,0xf9,0x0b,0x34};
static Io read(void *ctx,uint8_t addr,uint8_t reg,uint8_t *p,size_t n)
{
    Fake *f=ctx;
    assert(addr==0x77);
    ++f->step;
    if (f->fault!=IO_OK) return f->fault;
    if (f->step==1) { assert(reg==0xd0 && n==1); *p=f->id; }
    else if (f->step==2) { assert(reg==0xaa && n==22); memcpy(p,bosch,n); }
    else { assert(f->step==4 && reg==0xf6 && n==2);p[0]=0x6c;p[1]=0xfa; }
    return IO_OK;
}
static Io write(void *ctx,uint8_t addr,uint8_t reg,uint8_t value)
{
    Fake *f=ctx;
    assert(addr==0x77 && reg==0xf4 && value==0x2e && f->step==2);
    ++f->step;
    return f->fault;
}
static void temp_test(void)
{
    Fake f={.id=0x55}; Bmp b={.bus={&f,read,write}}; int16_t t;
    assert(bmp_open(&b)==IO_OK && bmp_start(&b)==IO_OK);
    assert(bmp_read_temp(&b,&t)==IO_OK && b.ut==27898 && t==150 && f.step==4);
    f=(Fake){.id=0x56}; assert(bmp_open(&b)==IO_ID && f.step==1);
    f=(Fake){.fault=IO_NACK}; assert(bmp_open(&b)==IO_NACK && f.step==1);
    f=(Fake){.fault=IO_TIMEOUT}; assert(bmp_read_temp(&b,&t)==IO_TIMEOUT);
    f=(Fake){.id=0x55}; assert(bmp_open(&b)==IO_OK);
    f.fault=IO_NACK; assert(bmp_start(&b)==IO_NACK);
    BmpCal cal;
    assert(bmp_unpack((uint8_t[22]){0},&cal)==IO_RANGE);
    assert(bmp_compensate(&(BmpCal){.ac5=1,.ac6=100},100,&t)==IO_RANGE);
    assert(bmp_compensate(&(BmpCal){.ac5=65534,.ac6=1,.md=1},60000,&t)==IO_RANGE);
    assert(bmp_compensate(&(BmpCal){.ac5=32768,.ac6=1000,.md=1},900,&t)==IO_OK && t==-6);
}
static void captured_temperature(void)
{
    BmpCal c;
    int16_t result;
    uint16_t ut=(uint16_t)((unsigned)captured_ut[0]*256U+captured_ut[1]);
    assert(ut==CAPTURED_UT);
    assert(bmp_unpack(captured_cal,&c)==IO_OK);
    assert(bmp_compensate(&c,ut,&result)==IO_OK && result==CAPTURED_DECI_C);
}

static void conversions(void)
{
    uint16_t mv,mm,cold,hot;
    assert(adc_threshold(0,&mv,&mm)==IO_OK && mv==0 && mm==300);
    assert(adc_threshold(2048,&mv,&mm)==IO_OK && mv==1650 && mm==750);
    assert(adc_threshold(4095,&mv,&mm)==IO_OK && mv==3300 && mm==1200);
    assert(adc_threshold(4096,&mv,&mm)==IO_RANGE);
    assert(echo_distance(116,200,&mm)==IO_OK && mm==20);
    assert(echo_distance(5800,200,&mm)==IO_OK && mm==996);
    assert(echo_distance(23200,200,&mm)==IO_OK && mm==3984);
    assert(echo_distance(5800,0,&cold)==IO_OK && cold==961);
    assert(echo_distance(5800,400,&hot)==IO_OK && hot==1031 && cold<hot);
    assert(echo_distance(0,200,&mm)==IO_RANGE && echo_distance(30001,200,&mm)==IO_RANGE);
    assert(echo_distance(5800,851,&mm)==IO_RANGE);
    for (Io rc=IO_OK;rc<=IO_RANGE;++rc) assert(strcmp(io_name(rc),"unknown")!=0);
    assert(strcmp(io_name((Io)90),"unknown")==0);
}
static void three(LaneZones *z,unsigned i,uint16_t a,uint16_t b,uint16_t c)
{
    zones_sample(z,i,true,a); zones_sample(z,i,true,b); zones_sample(z,i,true,c);
}
static void states(void)
{
    LaneZones z={0};
    zones_offer_threshold(&z,750);
    three(&z,1,1500,1500,1500);
    three(&z,0,700,749,3100);
    assert(z.side[0].state==ZONE_PRESENT && z.side[0].filtered==749 && z.locked);
    zones_offer_threshold(&z,400);
    assert(z.active_mm==750 && z.proposed_mm==400);
    three(&z,0,760,829,781);
    assert(z.side[0].state==ZONE_PRESENT);
    zones_sample(&z,0,false,0);
    assert(z.locked && z.side[0].state==ZONE_UNKNOWN && z.side[0].count==0);
    zones_sample(&z,0,true,775); zones_sample(&z,0,true,780);
    assert(z.side[0].state==ZONE_UNKNOWN);
    zones_sample(&z,0,true,800);
    assert(z.side[0].state==ZONE_PRESENT && z.locked);
    three(&z,0,830,850,900);
    assert(z.side[0].state==ZONE_FREE && !z.locked && z.active_mm==400);
    three(&z,1,400,400,400);
    assert(z.side[1].state==ZONE_PRESENT && z.locked);
    assert(strcmp(zone_name(z.side[1].state),"present")==0);
    assert(strcmp(zone_name(z.side[0].state),"free")==0);
    assert(strcmp(zone_name(ZONE_UNKNOWN),"unknown")==0);
    three(&z,1,480,480,480);
    assert(z.side[1].state==ZONE_FREE && !z.locked);
}
int main(void)
{
    temp_test(); puts("PASS BMP180 Bosch vector, bus order, NACK, timeout, ID and numeric errors");
    captured_temperature(); puts("PASS VCD calibration/UT -> UART 24.0 C");
    conversions(); puts("PASS ADC endpoints and echo range with temperature correction");
    states(); puts("PASS median, hysteresis, hold, loss, warm-up and release");
    return 0;
}
