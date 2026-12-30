/* dc_stubs.c: what the shared runtime asks of the arcade version's own parts, for the Dreamcast version (dcvo/) */
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include "von_worker.h"
const char *port_data_dir = "data";
int nlMultiMatrix(int m) { (void)m; abort(); }
/* (the models by hand are in the translated code only: hand routines of port/tr.json) */
__attribute__((weak)) uint32_t von_model_run(const void *job) { (void)job; return 0; }
