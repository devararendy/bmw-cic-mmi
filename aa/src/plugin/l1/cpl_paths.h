/* Paths shim for l1_layer.c: the AA plugin's own. */
#ifndef CPL_PATHS_H
#define CPL_PATHS_H
#include "aap_paths.h"
#define CPL_L1_ORDER_TXT AAP_DIR "/l1order.txt"   /* "0".."7": UYVY byte order / Cb-Cr swap override */
#define CPL_L1_CID_NONE 29                        /* a display-1 cid: nothing of the HMI on display 0 */
#endif
