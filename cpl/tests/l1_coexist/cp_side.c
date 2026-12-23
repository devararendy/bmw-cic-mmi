#include <stdio.h>
#include "../../src/cic/l1_layer.c"
#define SIDE(x) cp_##x
#define FREES 1
#include "side.inc"
void cp_aa(int on) { l1_test_aa(on); }
