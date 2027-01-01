/* von_stubs.c: what the shared runtime asks of the parts this port has not (Crazy Taxi's kernels, worker, replay pins, card) */
#include <stdint.h>
#include <stdlib.h>
#include "port.h"
void pnd_models_area_read(uint32_t a) { (void)a; }
uint32_t pnd_models_ta_limit(uint32_t off) { return off; }
int port_dump_models;
void port_models_frame_end(void) {}
int pnd_kernel_go(uint32_t t) { (void)t; return 0; }
int pnd_kobj_run(uint32_t a) { (void)a; return 0; }
void pnd_kernel_report(void) {}
void pnd_nl_report(void) {}
void pnd_nl_selftest(void) {}
void pnd_nl_stats(unsigned long f) { (void)f; }
void port_vmu_deliver(void) {}
/* PND_FAST_MATH=1: the host's floats for FTRV and FIPR; without it the SH-4's own bits */
int pnd_fast = -1;
int pnd_fast_math(void)
{
    if (pnd_fast < 0) { const char *e = getenv("PND_FAST_MATH"); pnd_fast = e && atoi(e) != 0; }
    return pnd_fast;
}
void pnd_fast_frame(void) { if (pnd_fast < 0) pnd_fast_math(); }
void pnd_worker_nudge(void) {}
#ifdef PORT_HOTD2A
__attribute__((weak)) uint32_t von_model_run(const void *job) { (void)job; return 0; }      /* (no routines by hand yet) */
#endif
#if defined(PORT_STATES) && !defined(PORT_DC)
extern const char *port_data_dir;
const char *port_save_dir(void) { return port_data_dir; }      /* the aiming settings and the save states, beside the EEPROM and the battery RAM */
#endif
