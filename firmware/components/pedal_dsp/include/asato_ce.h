#pragma once
#include "pedal/pbm_fx.h"

void ce_bind(pedal_chain_t *chain);
#if PEDAL_FX12
bool ce_color(unsigned slot, bool set, unsigned *id, float *values, unsigned *count);
void ce_commit_colors(void);
#endif
