/* von_worker.h (Virtual-On): the second core's queue (von_worker.c) and its jobs (von_kernel.c) */
#ifndef VON_WORKER_H
#define VON_WORKER_H
#include <stdint.h>
#define WORKER_PRIORITY 2                        /* the sound the same, or 3 when it runs dry (platform.c), the game 4 (run.sh) */
#define VON_JOB_MAX 384u
extern int von_check, von_muted;
extern volatile int von_idle;
int von_worker_on(void);
int von_put(const void *data, uint32_t bytes);
void *von_job(void);
void von_job_send(void);
void von_emit(const uint32_t *w, uint32_t n);    /* the worker's: n parameters of 8 words */
uint32_t von_model_run(const void *job);         /* von_kernel.c: the vertices it wrote */
#endif
