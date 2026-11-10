#include "passage.h"

enum { EMPTY, FROM_A, FROM_B, BOTH_FROM_A, BOTH_FROM_B, LEAVING_B,
       LEAVING_A, UNCERTAIN, BACK_A, BACK_B, DISCARD };

static bool finish(PassageTracker *p, Passage *out, PassageKind kind)
{
    uint8_t direction = kind == PASS_COMPLETE ?
                        (p->phase == LEAVING_B ? 1U : 2U) : 0U;
    *out = (Passage){.a_ms=p->a_ms, .b_ms=p->b_ms, .valid=p->valid,
                     .kind=(uint8_t)kind, .direction=direction};
    if ((p->valid & 3U) == 3U) {
        out->transit_ms = (p->phase == BOTH_FROM_B || p->phase == LEAVING_A ||
                          p->phase == BACK_B) ? p->a_ms-p->b_ms : p->b_ms-p->a_ms;
        out->valid |= 4U;
    }
    if (direction == 1U) ++p->ab_count;
    if (direction == 2U) ++p->ba_count;
    p->phase=DISCARD;
    return true;
}

bool passage_observe(PassageTracker *p, uint32_t now, bool known,
                     uint8_t mask, Passage *out)
{
    mask &= 3U;
    if (!p->armed || p->phase == DISCARD) {
        if (known && mask == 0U) {
            p->armed=true;
            p->phase=EMPTY;
            p->previous=0;
        }
        return false;
    }
    if (p->phase != EMPTY) {
        if (!known) return finish(p,out,PASS_ECHO);
        if (now-p->began_ms >= 3000U) return finish(p,out,PASS_TIMEOUT);
    }
    if (!known || mask == p->previous) return false;
    if (p->phase == EMPTY) {
        p->began_ms=now;
        p->a_ms=p->b_ms=0;
        p->valid=0;
    }
    const uint8_t entered=mask & (uint8_t)~p->previous;
    if ((entered & 1U) && !(p->valid & 1U)) { p->a_ms=now; p->valid |= 1U; }
    if ((entered & 2U) && !(p->valid & 2U)) { p->b_ms=now; p->valid |= 2U; }
    p->previous=mask;
    switch (p->phase) {
    case EMPTY: p->phase=mask == 1U ? FROM_A : mask == 2U ? FROM_B : UNCERTAIN; break;
    case FROM_A:
        if (mask == 3U) p->phase=BOTH_FROM_A;
        else if (!mask) return finish(p,out,PASS_RETURN);
        else return finish(p,out,PASS_SEQUENCE);
        break;
    case FROM_B:
        if (mask == 3U) p->phase=BOTH_FROM_B;
        else if (!mask) return finish(p,out,PASS_RETURN);
        else return finish(p,out,PASS_SEQUENCE);
        break;
    case BOTH_FROM_A:
        if (mask == 2U) p->phase=LEAVING_B;
        else if (mask == 1U) p->phase=BACK_A;
        else return finish(p,out,PASS_SEQUENCE);
        break;
    case BOTH_FROM_B:
        if (mask == 1U) p->phase=LEAVING_A;
        else if (mask == 2U) p->phase=BACK_B;
        else return finish(p,out,PASS_SEQUENCE);
        break;
    case LEAVING_A: case LEAVING_B:
        if (!mask) return finish(p,out,PASS_COMPLETE);
        return finish(p,out,PASS_SEQUENCE);
    case BACK_A: case BACK_B:
        if (!mask) return finish(p,out,PASS_RETURN);
        return finish(p,out,PASS_SEQUENCE);
    case UNCERTAIN:
        if (!mask) return finish(p,out,PASS_AMBIGUOUS);
        break;
    default: break;
    }
    return false;
}

const char *passage_kind(unsigned k)
{
    switch (k) {
    case PASS_COMPLETE: return "complete";
    case PASS_AMBIGUOUS: return "ambiguous";
    case PASS_RETURN: return "return";
    case PASS_ECHO: return "echo";
    case PASS_TIMEOUT: return "timeout";
    case PASS_SEQUENCE: return "sequence";
    default: return "invalid";
    }
}
