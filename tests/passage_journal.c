#include "passage.h"
#include "journal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static Passage run(PassageTracker *t, const uint8_t *m, unsigned n, uint32_t start)
{
    Passage p={0}; unsigned results=0;
    assert(!passage_observe(t,start,true,0,&p));
    for (unsigned i=0;i<n;++i)
        if (passage_observe(t,start+100U*(i+1U),true,m[i],&p)) ++results;
    assert(results==1);
    assert(!passage_observe(t,start+100U*(n+1U),true,0,&p));
    return p;
}
static void routes(void)
{
    PassageTracker t={0};
    for (unsigned i=0;i<30U;++i) {
        Passage p=run(&t,(uint8_t[]){1,3,2,0},4,1000U*i);
        assert(p.kind==PASS_COMPLETE && p.direction==1 && p.transit_ms==100 && p.valid==7);
        p=run(&t,(uint8_t[]){2,3,1,0},4,1000U*i+500);
        assert(p.kind==PASS_COMPLETE && p.direction==2 && p.transit_ms==100 && p.valid==7);
    }
    assert(t.ab_count==30 && t.ba_count==30);
    Passage p=run(&t,(uint8_t[]){3,0},2,40000);
    assert(p.kind==PASS_AMBIGUOUS && !p.direction);
    p=run(&t,(uint8_t[]){1,3,1,0},4,41000);
    assert(p.kind==PASS_RETURN && !p.direction);
    p=run(&t,(uint8_t[]){2,3,2,0},4,42000);
    assert(p.kind==PASS_RETURN && !p.direction);
    p=run(&t,(uint8_t[]){1,2,0},3,43000);
    assert(p.kind==PASS_SEQUENCE && !p.direction);
    p=run(&t,(uint8_t[]){1,3,0},3,44000);
    assert(p.kind==PASS_SEQUENCE && !p.direction);
    assert(t.ab_count==30 && t.ba_count==30);
    assert(!passage_observe(&t,45000,true,1,&p));
    assert(passage_observe(&t,45070,false,1,&p) && p.kind==PASS_ECHO && p.valid==1);
    assert(!passage_observe(&t,46000,false,0,&p));
    assert(!passage_observe(&t,47000,true,0,&p));
    assert(!passage_observe(&t,UINT32_MAX-999U,true,2,&p));
    assert(!passage_observe(&t,1999,true,2,&p));
    assert(passage_observe(&t,2000,true,2,&p) && p.kind==PASS_TIMEOUT);
    assert(t.ab_count==30 && t.ba_count==30);
    PassageTracker boot={0};
    assert(!passage_observe(&boot,0,false,0,&p));
    assert(!passage_observe(&boot,500,true,3,&p));
    assert(!passage_observe(&boot,1000,true,0,&p));
    puts("PASS route: 30 AB + 30 BA, exact order, ambiguous, return/mirror, skip, echo, 3000ms and uint32 rollover, boot resync");
}

typedef struct { uint8_t bytes[JOURNAL_BYTES]; int remaining; } Flash;
static bool read_flash(void *ctx,unsigned offset,uint8_t *out,size_t n)
{
    Flash *f=ctx; assert(offset+n<=sizeof f->bytes);
    memcpy(out,f->bytes+offset,n); return true;
}
static bool program_flash(void *ctx,unsigned offset,const uint8_t *in,size_t n)
{
    Flash *f=ctx; assert(offset%8U==0 && n==8 && offset+n<=sizeof f->bytes);
    for (size_t i=0;i<n;++i) {
        if (!f->remaining) return false;
        assert((f->bytes[offset+i] & in[i])==in[i]);
        f->bytes[offset+i] &= in[i];
        if (f->remaining>0) --f->remaining;
    }
    return true;
}
static void storage(void)
{
    Flash f; memset(&f,0xff,sizeof f); f.remaining=-1;
    JournalIO io={&f,read_flash,program_flash}; Journal j;
    assert(journal_crc((const uint8_t *)"123456789",9)==0xcbf43926U);
    assert(journal_open(&j,io) && j.count==0 && j.next_id==1);
    for (unsigned i=0;i<30U;++i) {
        Passage p={.a_ms=i*1000U,.b_ms=i*1000U+420U,.transit_ms=420,
                   .direction=1,.valid=7,.kind=PASS_COMPLETE};
        assert(journal_append(&j,&p) && p.id==i+1U);
    }
    FILE *image=fopen("firmware/build/host/journal-30.bin","wb");
    assert(image && fwrite(f.bytes,1,sizeof f.bytes,image)==sizeof f.bytes); fclose(image);
    uint8_t base[JOURNAL_BYTES]; memcpy(base,f.bytes,sizeof base);
    for (int cut=0;cut<=32;++cut) {
        memcpy(f.bytes,base,sizeof base); f.remaining=cut;
        assert(journal_open(&j,io) && j.count==30);
        Passage p={.a_ms=1,.b_ms=2,.transit_ms=1,.direction=2,.valid=7,.kind=PASS_COMPLETE};
        bool result=journal_append(&j,&p); assert(result==(cut==32));
        assert(journal_open(&j,io) && j.count==(cut==32 ? 31U : 30U));
        for (unsigned i=0;i<30U;++i) {
            assert(journal_get(&j,i,&p) && p.id==i+1U && p.transit_ms==420);
        }
        f.remaining=-1;
        p=(Passage){.kind=PASS_RETURN};
        assert(journal_append(&j,&p));
        assert(journal_open(&j,io) && j.count==(cut==32 ? 32U : 31U));
    }
    memcpy(f.bytes,base,sizeof base); f.remaining=-1;
    for (unsigned bit=0;bit<32U*8U;++bit) {
        memcpy(f.bytes,base,sizeof base); f.bytes[bit/8U] ^= (uint8_t)(1U<<(bit%8U));
        assert(journal_open(&j,io) && j.count==29 && j.damaged==1);
    }
    memcpy(f.bytes,base,sizeof base);
    memcpy(f.bytes+30U*32U,f.bytes,32);
    assert(journal_open(&j,io) && j.count==30 && j.damaged==1);
    Passage p; assert(!journal_get(&j,30,&p));
    memcpy(f.bytes,base,sizeof base); assert(journal_open(&j,io));
    for (unsigned i=30;i<JOURNAL_SLOTS;++i) {
        p=(Passage){.kind=PASS_RETURN}; assert(journal_append(&j,&p));
    }
    uint8_t full[JOURNAL_BYTES];memcpy(full,f.bytes,sizeof full);
    assert(!journal_append(&j,&p) && memcmp(full,f.bytes,sizeof full)==0);
    puts("PASS journal: CRC32 known vector; 30 persisted IDs; all 33 byte cut boundaries; 256 single-bit corruptions; duplicate rejection; 128 slots/full without overwrite");
}
int main(void) { routes(); storage(); return 0; }
