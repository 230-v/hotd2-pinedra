/* sh4_record.c: a function's entry state written to a file, for a9bench2 -k (-DSH4_RECORD; see sh4_tr.h). */
#include "sh4_tr.h"
#ifdef SH4_RECORD
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern unsigned long port_frames;
int sh4_record_state;
static struct { u32 addr; long skip; } want[32];
static int nwant;
static char dir[512];
static unsigned long from_frame;                 /* SH4_RECORD=...,DIR,SKIP,FRAME: only calls from that frame on count */
struct rec_head { char magic[8]; uint32_t entry, ram_size, regs_size, frame; };
void sh4_record_init(void)
{
    const char *e = getenv("SH4_RECORD");
    sh4_record_state = 1;
    if (!e) return;
    char buf[1024], *p, *q;
    long skip = 0;
    snprintf(buf, sizeof buf, "%s", e);
    p = strchr(buf, ',');
    if (!p) return;
    *p++ = 0;
    q = strchr(p, ',');
    if (q) { *q++ = 0; skip = strtol(q, &q, 10); if (*q == ',') from_frame = strtoul(q + 1, 0, 10); }
    snprintf(dir, sizeof dir, "%s", p);
    for (p = strtok(buf, "+"); p && nwant < 32; p = strtok(0, "+")) { want[nwant].addr = (u32)strtoul(p, 0, 16); want[nwant].skip = skip; nwant++; }
    if (nwant) sh4_record_state = 2;
}
void sh4_record(u32 pc)
{
    for (int i = 0; i < nwant; i++) {
        if (want[i].addr != pc) continue;
        if (port_frames < from_frame) return;
        if (want[i].skip-- > 0) return;
        char path[600];
        struct rec_head h;
        snprintf(path, sizeof path, "%s/rec_%08x.bin", dir, pc);
        FILE *f = fopen(path, "wb");
        memcpy(h.magic, "SH4REC1", 8); h.entry = pc; h.ram_size = PORT_RAM_SIZE; h.regs_size = sizeof sh4c; h.frame = (uint32_t)port_frames;
        if (f) {
            struct sh4_regs r = sh4c;
            r.pc = pc;
            fwrite(&h, sizeof h, 1, f); fwrite(&r, sizeof r, 1, f);
            fwrite((const void *)(uintptr_t)PORT_CANON(0x0C000000u), 1, PORT_RAM_SIZE, f);
            fclose(f);
            fprintf(stderr, "sh4_record: %s (frame %lu)\n", path, port_frames);
        }
        want[i] = want[--nwant];
        if (!nwant) sh4_record_state = 1;
        return;
    }
}
#else
typedef int sh4_record_c_is_empty_without_the_recorder;
#endif
