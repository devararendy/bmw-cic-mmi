/* Bounded reader for the progressive AVC Baseline subset negotiated by AA. */
#ifndef AA_BASELINE_H
#define AA_BASELINE_H
#include <stdint.h>
typedef struct { uint8_t b[128]; unsigned n, pos, bad; } aa_bits;
typedef struct { unsigned w, h, refs, level; } aa_sps;
static void aa_rbsp(aa_bits *r, const uint8_t *p, unsigned n)
{
    unsigned i, z = 0;
    r->n = r->pos = r->bad = 0;
    for (i = 1; i < n && r->n < sizeof r->b; ++i) {
        if (z == 2 && p[i] == 3) { z = 0; continue; }
        z = p[i] ? 0 : z + 1;
        r->b[r->n++] = p[i];
    }
}
static unsigned aa_bits_get(aa_bits *r, unsigned count)
{
    unsigned v = 0;
    if (count > r->n * 8 - r->pos) { r->bad = 1; return 0; }
    while (count--) {
        unsigned i = r->pos++;
        v = (v << 1) | ((r->b[i >> 3] >> (7 - (i & 7))) & 1);
    }
    return v;
}
static unsigned aa_ue(aa_bits *r)
{
    unsigned z = 0;
    while (!aa_bits_get(r, 1)) {
        if (++z > 20 || r->bad) { r->bad = 1; return 0; }
    }
    return (1u << z) - 1 + aa_bits_get(r, z);
}
static int aa_baseline(const uint8_t *s, unsigned sn, const uint8_t *p, unsigned pn, aa_sps *v)
{
    aa_bits r;
    unsigned id, poc, cycle;
    if (sn < 5 || pn < 2 || (s[0] & 31) != 7 || (p[0] & 31) != 8 || s[1] != 66) return 0;
    aa_rbsp(&r, s, sn);
    aa_bits_get(&r, 16);
    v->level = aa_bits_get(&r, 8);
    id = aa_ue(&r);
    if (id > 3 || aa_ue(&r) > 12) return 0;
    poc = aa_ue(&r);
    if (poc == 0) aa_ue(&r);
    else if (poc == 1) {
        aa_bits_get(&r, 1); aa_ue(&r); aa_ue(&r);
        cycle = aa_ue(&r);
        if (cycle > 255) return 0;
        while (cycle--) aa_ue(&r);
    } else if (poc != 2) return 0;
    v->refs = aa_ue(&r);
    aa_bits_get(&r, 1);
    v->w = (aa_ue(&r) + 1) * 16;
    v->h = (aa_ue(&r) + 1) * 16;
    if (!aa_bits_get(&r, 1)) return 0;
    aa_bits_get(&r, 1);
    if (aa_bits_get(&r, 1) || r.bad || v->refs > 4 /* c64avc: four references plus current */) return 0;
    aa_rbsp(&r, p, pn);
    return aa_ue(&r) < 4 && aa_ue(&r) == id && !aa_bits_get(&r, 1) &&
           !aa_bits_get(&r, 1) && aa_ue(&r) == 0 && !r.bad;
}
#endif
