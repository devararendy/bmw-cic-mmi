/* One plugin's l1_layer.c with fake libgf calls. SIDE(x) names this copy's functions. */
#include <stdarg.h>
static int ok1() { return 0; }
static int attach_h(gf_handle *h) { *h = (gf_handle)&g_l1t; return 0; }
static int dev_at(gf_handle *h, const char *n, void *i) { (void)n; (void)i; return attach_h(h); }
static int binds, updates;
static int vbind() { binds++; return 0; }
static int vupd() { updates++; return 0; }
static int screate(gf_handle *h) { return attach_h(h); }
static int sinfo(gf_handle h, lp_surface_info *i)
{
    static unsigned long pa = 0xd2000000ul;
    (void)h;
    memset(i, 0, sizeof *i);
    i->sid = 1;
    i->w = L1_W; i->h = L1_H; i->stride = 2560; i->format = L1_GF_FORMAT;
    i->paddr_lo = (unsigned)(pa += 0x200000ul);
    return 0;
}
static uint32_t page[L1_REG_SPAN / 4];
void SIDE(init)(struct l1_link *map, lmgr_show_fn show)
{
#define F(f, v) (g_l1api.f = (__typeof__(g_l1api.f))(v))
    F(dev_attach, dev_at); F(display_attach, attach_h); F(layer_attach, attach_h); F(vcap_attach, attach_h);
    F(src_vp, ok1); F(dst_vp, ok1); F(enable, ok1); F(disable, ok1); F(brightness, ok1); F(contrast, ok1);
    F(saturation, ok1); F(hue, ok1); F(blending, ok1); F(update, ok1); F(create, screate); F(info, sinfo);
    F(free, ok1); F(zone, ok1); F(meminfo, ok1); F(vcap_bind, vbind); F(vcap_update, vupd);
    g_l1api.show = show;
    page[L1R_HDP] = L1_W - 1u;
    l1_test_reset(); l1_test_links(map); l1_test_regs(page);
}
int SIDE(start)(void) { struct l1_surface s[L1_NSURF]; const char *c = 0; int rc = l1_setup(s, &c); if (rc) printf("    setup: %s\n", c ? c : "?"); return rc; }
void SIDE(end)(void) { l1_handback("end"); if (FREES) l1_surfaces_free(); l1_tick(); }
unsigned long SIDE(shows)(void) { return l1_hmi_shows(); }
int SIDE(state)(void) { return l1_state(); }
void *SIDE(hook)(void) { return (void *)l1_show_hook; }
