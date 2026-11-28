#include "lane_sensors.h"
#include "passage.h"
#include "zones.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    LaneZones z={0};
    PassageTracker tracker={0};
    uint32_t t=0xfffff000U;
    uint16_t mv,threshold;
    assert(adc_threshold(2048,&mv,&threshold)==IO_OK);
    zones_offer_threshold(&z,threshold);
    unsigned complete=0;
    for (unsigned trip=0;trip<60;++trip) {
        unsigned first=(trip%2)?2:1, last=3-first;
        unsigned stages[]={0,first,3,last,0};
        for (unsigned phase=0;phase<5;++phase) {
            for (unsigned frame=0;frame<4;++frame) {
                for (unsigned side=0;side<2;++side) {
                    uint16_t mm;
                    bool present=(stages[phase] & (1U<<side))!=0;
                    assert(echo_distance(present?2900:9000,240,&mm)==IO_OK);
                    zones_sample(&z,side,true,mm);
                    if (z.locked) {
                        zones_offer_threshold(&z,300);
                        assert(z.active_mm==threshold);
                        zones_offer_threshold(&z,threshold);
                    }
                    t+=70;
                }
                Passage p;
                unsigned mask=(z.side[0].state==ZONE_PRESENT) | ((z.side[1].state==ZONE_PRESENT)<<1);
                bool known=z.side[0].state!=ZONE_UNKNOWN && z.side[1].state!=ZONE_UNKNOWN;
                if (passage_observe(&tracker,t,known,mask,&p)) {
                    assert(phase==4 && p.kind==PASS_COMPLETE && p.direction==first);
                    assert(p.transit_ms==560 && p.valid==7);++complete;
                }
            }
        }
    }
    assert(complete==60 && tracker.ab_count==30 && tracker.ba_count==30);
    printf("60 physical-width routes, 2400 alternating samples, first/second entry delta 560 ms each; wrap and threshold lock passed\n");
}
