#!/bin/sh
# Host test: needs a C compiler only. Usage: cpl/tests/l1_coexist/run.sh
cd "$(dirname "$0")" || exit 1
O=$(mktemp -d) || exit 1
trap 'rm -rf "$O"' EXIT
R=; for f in setup surfaces_free fmt take handback state ycc tick timer pause flip flip_timed set_width assert hmi_shows hmi_list \
    arm auto_end auto_back thread_connect test_links test_aa test_regs test_reset test_ruf_hook cid; do R="$R -Dl1_$f=SIDE_l1_$f"; done
W="-w -Wno-error -Wno-incompatible-function-pointer-types -Wno-deprecated-non-prototype"
CC=${CC:-cc}
c() { $CC $W -std=gnu99 $(echo "$R -Dg_l1t=SIDE_l1t -Dg_l1api=SIDE_l1api" | sed "s/SIDE/$1/g") $3 -c "$1_side.c" -o "$O/$1.o"; }
cat > "$O/log.c" <<'X'
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
struct cpr_bar { uint64_t cpu, pci, size; int valid; };
int cp_log_threshold = 9, aal1_logs = 1;
#define BODY(who) va_list a; if (!getenv("V")) return; va_start(a, f); printf("    " who " "); vprintf(f, a); puts(""); va_end(a);
void cp_log(int l, const char *t, const char *f, ...) { (void)l; (void)t; BODY("cpl") }
void aal1_logf(char l, const char *t, const char *f, ...) { (void)l; (void)t; BODY("aa ") }
void cpr_bar2(struct cpr_bar *b) { b->cpu = b->pci = 0xd0000000u; b->size = 0x8000000u; b->valid = 1; }
void cpr_emergency_disable(void) {}
int cpr_vram_bus(uint64_t p, uint64_t n, uint32_t *bus) { (void)n; *bus = (uint32_t)p; return 0; }
X
c cp x "-I../../src/cic -I../../src/common -I../../src/common/include" && c aa x "-I../../../aa/src/plugin/l1 -I../../../aa/src/common -I../../../aa/src/plugin" &&
$CC $W -std=gnu99 -c "$O/log.c" -o "$O/log.o" && $CC $W -std=gnu99 main.c "$O"/*.o -o "$O/t" && "$O/t"
