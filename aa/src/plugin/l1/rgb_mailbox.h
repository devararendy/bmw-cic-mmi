/* The parts of the CarPlay port's rgb_mailbox.h that l1_layer.c uses (format / colour words, Carmine BARs).
 * The BARs come from aa_l1.c (pci_attach_device of Carmine 10cf:202b). */
#ifndef RGB_MAILBOX_H
#define RGB_MAILBOX_H
#include <stdint.h>
#define CPR_FMT_YCC422   0x10u
#define CPR_FMT_ORDER(o) (((uint32_t)(o) & 3u) << 8)
#define CPR_FMT_SWAPC    0x400u
#define CPR_FMT_LIM      0x1000u
#define CPR_YCC_VALID    0x80000000u
#define CPR_YCC_FULL     0x1u
#define CPR_YCC_MC(w)    (((w) >> 8) & 0xffu)
#define CPR_YCC_SFULL    0x10000u
#define CPR_YCC_REMAT    0x20000u
#define CPR_YCC_COMPR    0x40000u
struct cpr_bar {
    uint64_t cpu, pci, size;
    int valid;
};
void cpr_bar2(struct cpr_bar *b);
void cpr_bar3(struct cpr_bar *b);
int cpr_vram_bus(uint64_t paddr, uint64_t len, uint32_t *bus);
#endif
