/* icache_plugin.c: a qemu-arm plugin: the A9's 32 KB, 4-way, 32-byte instruction cache on the first thread, counted while the file
   given as argument exists; at the end FILE.out: address, executed, missed for every line */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef uint64_t qid; struct qemu_plugin_tb; struct qemu_plugin_insn; typedef struct qemu_info_t qemu_info_t;
#define EX __attribute__((visibility("default")))
EX int qemu_plugin_version = 1;
void qemu_plugin_register_vcpu_tb_trans_cb(qid, void (*)(qid, struct qemu_plugin_tb *));
size_t qemu_plugin_tb_n_insns(const struct qemu_plugin_tb *); struct qemu_plugin_insn *qemu_plugin_tb_get_insn(const struct qemu_plugin_tb *, size_t);
uint64_t qemu_plugin_insn_vaddr(const struct qemu_plugin_insn *); size_t qemu_plugin_insn_size(const struct qemu_plugin_insn *);
void qemu_plugin_register_vcpu_tb_exec_cb(struct qemu_plugin_tb *, void (*)(unsigned, void *), int, void *);
void qemu_plugin_register_atexit_cb(qid, void (*)(qid, void *), void *);
struct tb { uint32_t a, n, ni; };                 /* first line, lines, instructions */
#define LN (0x18000000u >> 5)
static uint32_t *ex, *ms, *in, tag[256][4]; static uint8_t rr[256]; static char f[400]; static int on; static unsigned tick; static uint64_t ins;
static void run(unsigned cpu, void *u)
{
    struct tb *t = u; if (cpu) return;
    if (!(++tick & 0xFFFFF)) on = !access(f, F_OK);
    if (!on) return;
    ins += t->ni; in[t->a] += t->ni;
    for (uint32_t l = t->a; l < t->a + t->n; l++) {
        uint32_t s = l & 255; ex[l]++;
        if (tag[s][0] != l && tag[s][1] != l && tag[s][2] != l && tag[s][3] != l) { ms[l]++; tag[s][rr[s]++ & 3] = l; }
    }
}
static void trans(qid id, struct qemu_plugin_tb *tb)
{
    size_t n = qemu_plugin_tb_n_insns(tb); struct qemu_plugin_insn *e = qemu_plugin_tb_get_insn(tb, n - 1);
    uint64_t a = qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, 0)), b = qemu_plugin_insn_vaddr(e) + qemu_plugin_insn_size(e) - 1;
    if (b >> 5 >= LN) return;
    struct tb *t = malloc(sizeof *t); t->a = a >> 5; t->n = (b >> 5) - (a >> 5) + 1; t->ni = n;
    qemu_plugin_register_vcpu_tb_exec_cb(tb, run, 0, t);
}
static void bye(qid id, void *u)
{
    char o[420]; snprintf(o, sizeof o, "%s.out", f); FILE *h = fopen(o, "w"); fprintf(h, "# %llu\n", (unsigned long long)ins);
    for (uint32_t i = 0; i < LN; i++) if (ex[i]) fprintf(h, "%x %u %u %u\n", i << 5, ex[i], ms[i], in[i]);
    fclose(h);
}
EX int qemu_plugin_install(qid id, const qemu_info_t *i, int c, char **v)
{
    const char *p = c ? strchr(v[0], '=') : 0; strcpy(f, p ? p + 1 : "/tmp/on"); ex = calloc(LN, 4); ms = calloc(LN, 4); in = calloc(LN, 4);
    qemu_plugin_register_vcpu_tb_trans_cb(id, trans); qemu_plugin_register_atexit_cb(id, bye, 0); return 0;
}
