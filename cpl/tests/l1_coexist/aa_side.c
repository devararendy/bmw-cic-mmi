#include <stdio.h>
#include "../../../aa/src/plugin/l1/l1_layer.c"
#define SIDE(x) aa_##x
#define FREES 0   /* aa_l1.c keeps its surfaces and its hook */
#include "side.inc"
