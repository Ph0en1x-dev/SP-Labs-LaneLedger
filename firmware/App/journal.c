#include "journal.h"

static uint32_t word(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}
static void encode(uint8_t *b, uint32_t v)
{
    for (unsigned i=0;i<4U;++i) b[i]=(uint8_t)(v>>(8U*i));
}
uint32_t journal_crc(const uint8_t *b, size_t n)
{
    uint32_t crc=0xffffffffU;
    for (size_t i=0;i<n;++i) {
        crc ^= b[i];
        for (unsigned k=0;k<8U;++k) crc=(crc>>1) ^ (0xedb88320U & (0U-(crc & 1U)));
    }
    return ~crc;
}
static bool decode(const uint8_t *b, Passage *p)
{
    if (word(b)!=0x014c4c50U || word(b+28)!=0x54494d43U ||
        word(b+24)!=journal_crc(b,24) || !word(b+4) ||
        b[20]>2U || b[21]>7U || b[22]<PASS_COMPLETE || b[22]>PASS_SEQUENCE)
        return false;
    *p=(Passage){.id=word(b+4),.a_ms=word(b+8),.b_ms=word(b+12),
                 .transit_ms=word(b+16),.direction=b[20],.valid=b[21],.kind=b[22]};
    return true;
}
bool journal_get(const Journal *j, unsigned slot, Passage *p)
{
    uint8_t b[JOURNAL_RECORD_BYTES];
    if (slot>=JOURNAL_SLOTS || !j->io.read(j->io.ctx,slot*32U,b,sizeof b) || !decode(b,p))
        return false;
    for (unsigned prior=0;prior<slot;++prior) {
        Passage previous;
        if (!j->io.read(j->io.ctx,prior*32U,b,sizeof b)) return false;
        if (decode(b,&previous) && previous.id>=p->id) return false;
    }
    return true;
}
bool journal_open(Journal *j, JournalIO io)
{
    *j=(Journal){.io=io,.next_id=1};
    uint32_t highest=0;
    for (unsigned slot=0;slot<JOURNAL_SLOTS;++slot) {
        uint8_t b[JOURNAL_RECORD_BYTES];
        if (!io.read(io.ctx,slot*32U,b,sizeof b)) return false;
        bool erased=true;
        for (unsigned i=0;i<sizeof b;++i) if (b[i]!=0xffU) erased=false;
        if (erased) continue;
        j->next_slot=slot+1U;
        Passage p;
        if (decode(b,&p) && p.id>highest) { highest=p.id; ++j->count; }
        else ++j->damaged;
    }
    j->next_id=highest==UINT32_MAX ? 0U : highest+1U;
    return true;
}
bool journal_prepare(Journal *j, Passage *p, uint8_t b[32], unsigned *slot)
{
    if (j->next_slot>=JOURNAL_SLOTS || !j->next_id) return false;
    for (unsigned i=0;i<32;++i) b[i]=0;
    p->id=j->next_id;
    j->next_id=p->id==UINT32_MAX ? 0U : p->id+1U;
    encode(b,0x014c4c50U); encode(b+4,p->id);
    encode(b+8,p->a_ms); encode(b+12,p->b_ms); encode(b+16,p->transit_ms);
    b[20]=p->direction; b[21]=p->valid; b[22]=p->kind;
    encode(b+24,journal_crc(b,24)); encode(b+28,0x54494d43U);
    *slot=j->next_slot++;
    return true;
}
bool journal_append(Journal *j, Passage *p)
{
    unsigned slot;
    uint8_t b[32];
    if (!journal_prepare(j,p,b,&slot)) return false;
    /* The last doubleword contains CRC and commit marker, written only after
       all payload doublewords. Never erase or overwrite a live record. */
    for (unsigned i=0;i<32U;i+=8U)
        if (!j->io.program(j->io.ctx,slot*32U+i,b+i,8U)) return false;
    Passage verify;
    if (!journal_get(j,slot,&verify) || verify.id!=p->id) return false;
    ++j->count;
    return true;
}
