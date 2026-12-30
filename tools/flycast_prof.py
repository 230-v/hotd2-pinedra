#!/usr/bin/env python3
"""Adds PND_PROF_DIR to a Flycast v2.7 tree already patched by flycast_tadump.py (run it in the tree; needs the interpreter:
-config config:Dynarec.Enabled=no). Written to PND_PROF_DIR:
  frames.csv      a line a render: SH-4 cycles since the last, instructions, idle ones (PND_IDLE: file of "LO HI" hex, inclusive), outside RAM, FTRV FIPR FSRRA FSCA FMAC FDIV/FSQRT
  prof_K.txt      every PND_PROF_EVERY renders: address count, for RAM addresses run in that window
  blocks.csv      render, code block, address: whenever a block (PND_SIG_DIR: its first 64 bytes) appears or goes"""
import pathlib
def sub(p,pairs):
    p=pathlib.Path(p); s=p.read_text()
    for a,b in pairs:
        assert s.count(a)==1,(str(p),a,s.count(a)); s=s.replace(a,b)
    p.write_text(s)
sub('core/hw/sh4/interpr/sh4_interpreter.cpp',[("void Sh4Interpreter::ExecuteOpcode(u16 op)\n{\n","""// PND_PROF (local, for measurements): see port/tools/flycast_prof.py
bool pndProf;
u32 pndHist[16 * 1024 * 1024];
bool pndIdle[16 * 1024 * 1024];
u64 pndCnt[9]; // all, idle, outside RAM, FTRV, FIPR, FSRRA, FSCA, FMAC, FDIV+FSQRT
static inline void pndCount(u32 pc, u16 op)
{
	pndCnt[0]++;
	if (((pc >> 26) & 7) == 3) {
		const u32 i = (pc & 0x1FFFFFF) >> 1;
		pndHist[i]++;
		pndCnt[1] += pndIdle[i];
	}
	else
		pndCnt[2]++;
	if ((op >> 12) == 15) {
		if ((op & 0xF3FF) == 0xF1FD) pndCnt[3]++;
		else if ((op & 0xF0FF) == 0xF0ED) pndCnt[4]++;
		else if ((op & 0xF0FF) == 0xF07D) pndCnt[5]++;
		else if ((op & 0xF1FF) == 0xF0FD) pndCnt[6]++;
		else if ((op & 0xF00F) == 0xF00E) pndCnt[7]++;
		else if ((op & 0xF00F) == 0xF003 || (op & 0xF0FF) == 0xF06D) pndCnt[8]++;
	}
}

void Sh4Interpreter::ExecuteOpcode(u16 op)
{
	if (pndProf)
		pndCount(ctx->pc - 2, op);
""")])
sub('core/hw/pvr/Renderer_if.cpp',[("static void pndSavePicture(u32 n)\n",r'''extern bool pndProf;
extern u32 pndHist[];
extern bool pndIdle[];
extern u64 pndCnt[9];
#include <cstring>
#include <dirent.h>
#include <map>
static void pndProfile()
{
	static const char *dir = getenv("PND_PROF_DIR");
	static u32 n;
	static FILE *fr, *bl;
	static u64 last[9], lastT;
	static std::map<std::string, std::string> sig;
	static std::map<std::string, u32> at;
	if (dir == nullptr)
		return;
	const std::string d = dir;
	if (!pndProf) {
		pndProf = true;
		fr = fopen((d + "/frames.csv").c_str(), "w");
		bl = fopen((d + "/blocks.csv").c_str(), "w");
		fprintf(fr, "render,cycles,instr,idle,outside,ftrv,fipr,fsrra,fsca,fmac,fdiv\n");
		fprintf(bl, "render,block,address\n");
		if (const char *p = getenv("PND_IDLE"))
			if (FILE *f = fopen(p, "r")) {
				u32 a, b;
				while (fscanf(f, "%x %x%*[^\n]", &a, &b) == 2)
					for (u32 k = (a & 0x1FFFFFF) >> 1; k <= (b & 0x1FFFFFF) >> 1; k++)
						pndIdle[k] = true;
				fclose(f);
			}
		if (const char *p = getenv("PND_SIG_DIR"))
			if (DIR *q = opendir(p)) {
				while (dirent *e = readdir(q))
					if (e->d_name[0] != '.')
						if (FILE *f = fopen((std::string(p) + "/" + e->d_name).c_str(), "rb")) {
							char b[64];
							if (fread(b, 1, 64, f) == 64)
								sig[e->d_name] = std::string(b, 64);
							fclose(f);
						}
				closedir(q);
			}
		lastT = sh4_sched_now64();
		return;
	}
	n++;
	const u64 t = sh4_sched_now64();
	fprintf(fr, "%u,%llu", n, (unsigned long long)(t - lastT));
	lastT = t;
	for (int i = 0; i < 9; i++) {
		fprintf(fr, ",%llu", (unsigned long long)(pndCnt[i] - last[i]));
		last[i] = pndCnt[i];
	}
	fputc('\n', fr);
	if (n % 30 == 0)
		for (const auto& s : sig) {
			const u8 *p = (const u8 *)memmem(&mem_b[0], RAM_SIZE, s.second.data(), 64);
			const u32 a = p ? 0x0C000000 + (u32)(p - &mem_b[0]) : 0;
			if (at[s.first] != a) {
				at[s.first] = a;
				fprintf(bl, "%u,%s,%08x\n", n, s.first.c_str(), a);
				fflush(bl);
			}
		}
	static const u32 every = getenv("PND_PROF_EVERY") ? atoi(getenv("PND_PROF_EVERY")) : 300;
	if (n % every == 0) {
		if (FILE *f = fopen((d + "/prof_" + std::to_string(n) + ".txt").c_str(), "w")) {
			for (u32 k = 0; k < 16 * 1024 * 1024; k++)
				if (pndHist[k])
					fprintf(f, "%08x %u\n", 0x0C000000 + 2 * k, pndHist[k]);
			fclose(f);
		}
		memset(pndHist, 0, 16 * 1024 * 1024 * sizeof(u32));
		fflush(fr);
	}
}
static void pndSavePicture(u32 n)
'''),("	pndSaveRender(ctx);\n","	pndSaveRender(ctx);\n	pndProfile();\n"),
('#include "hw/pvr/pvr_mem.h"\n','#include "hw/pvr/pvr_mem.h"\n#include "hw/sh4/sh4_mem.h"\n')])
sub('core/hw/sh4/sh4_interpreter.h',[("CPU_RATIO = 8;","CPU_RATIO = 1; // PND_PROF: the real clock, not an eighth of it")])
# PND_KEYS=RENDER:HEXKEYS:LENGTH,...: buttons held (1 C 2 B 4 A 8 START 10 up 20 down 40 left 80 right 200 Y 400 X 10000 right trigger 20000 left), before PND_PLAY takes over
# PND_PLAY_KIND=d: the Dreamcast Virtual-On's pad, no START; r: a race, accelerator held
# PND_PLAY=N: from render N on, a player who mashes: START and the trigger until in a fight, then pseudo-random sticks and weapons (the same every run)
sub('core/hw/pvr/Renderer_if.cpp',[("static void pndProfile()\n","""#include "input/gamepad_device.h"
static void pndPlay()
{
	static const u32 from = getenv("PND_PLAY") ? atoi(getenv("PND_PLAY")) : 0;
	static const char *kind = getenv("PND_PLAY_KIND") ? getenv("PND_PLAY_KIND") : "";
	static u32 n, held, rnd = 12345, trig;
	static struct { u32 at, len, keys; } key[64];
	static int keys = -1;
	n++;
	if (keys < 0) {
		keys = 0;
		for (const char *p = getenv("PND_KEYS"); p != nullptr && *p && keys < 64; ) {
			if (sscanf(p, "%u:%x:%u", &key[keys].at, &key[keys].keys, &key[keys].len) == 3)
				keys++;
			p = strchr(p, ',');
			if (p != nullptr)
				p++;
		}
	}
	if (keys > 0 && (from == 0 || n < from)) {
		u32 h = 0;
		for (int i = 0; i < keys; i++)
			if (n >= key[i].at && n < key[i].at + key[i].len)
				h |= key[i].keys;
		kcode[0] = ~(h & 0xFFFF);
		rt[0] = h & 0x10000 ? 0xFFFF : 0;
		lt[0] = h & 0x20000 ? 0xFFFF : 0;
		return;
	}
	if (from == 0 || n < from)
		return;
	if (*kind == 'd') { // the Dreamcast Virtual-On: no START (it pauses)
		if (n % 12 == 0) {
			rnd = rnd * 1103515245 + 12345;
			const u32 r = rnd >> 8;
			static const u32 L[4] { DC_DPAD_UP, DC_DPAD_DOWN, DC_DPAD_LEFT, DC_DPAD_RIGHT };
			held = r & 3 ? L[(r >> 2) & 3] : 0;
			if (r & 16) held |= DC_BTN_A;
			if ((r & 0x60) == 0) held |= DC_BTN_X;
			if ((r & 0x180) == 0) held |= DC_BTN_Y;
			if ((r & 0x600) == 0) held |= DC_BTN_B;
			trig = (r >> 11) & 3;
			joyx[0] = (r & 0x6000) == 0 ? -32768 : (r & 0x6000) == 0x2000 ? 32767 : 0;
			joyy[0] = (r & 0x38000) == 0 ? -32768 : 0;
		}
		kcode[0] = ~held;
		rt[0] = trig & 1 ? 0xFFFF : 0;
		lt[0] = trig & 2 ? 0xFFFF : 0;
		return;
	}
	if (*kind == 'h') { // The House of the Dead 2: the sight (d-pad) sweeps the middle, six shots (A), reload (B); no START (it pauses)
		static const u32 way[8] { DC_DPAD_RIGHT, DC_DPAD_LEFT, DC_DPAD_LEFT, DC_DPAD_RIGHT, DC_DPAD_UP, DC_DPAD_DOWN, DC_DPAD_DOWN, DC_DPAD_UP };
		const u32 t = n % 72;
		held = n % 4 < 2 ? way[(n / 24) % 8] : 0;
		if (t < 60 && t % 10 < 3) held |= DC_BTN_A;
		if (t >= 62 && t < 66) held |= DC_BTN_B;
		kcode[0] = ~held;
		return;
	}
	if (*kind == 'r') { // a race: the accelerator, and a little steering
		kcode[0] = ~0u;
		joyx[0] = n % 60 < 20 ? -14000 : 0;
		rt[0] = 0xFFFF;
		return;
	}
	if (n % 12 == 0) {
		rnd = rnd * 1103515245 + 12345;
		const u32 r = rnd >> 8;
		static const u32 L[4] { DC_DPAD_UP, DC_DPAD_DOWN, DC_DPAD_LEFT, DC_DPAD_RIGHT };
		static const u32 R[4] { DC_BTN_Y, DC_BTN_Z, DC_DPAD2_LEFT, DC_DPAD2_RIGHT };
		held = 0;
		if (r & 1) held |= L[(r >> 1) & 3];
		if (r & 8) held |= (r & 16) ? R[(r >> 1) & 3] : R[(r >> 5) & 3];
		if (r & 128) held |= DC_BTN_A;
		if (r & 256) held |= DC_BTN_C;
		if ((r & 0xE00) == 0) held |= DC_BTN_B | DC_BTN_X;
		if ((n / 12) % 5 == 0) held = DC_BTN_START;
	}
	kcode[0] = ~held;
}
static void pndProfile()
"""),("	pndProfile();\n","	pndPlay();\n	pndProfile();\n")])
print('profiler patched')
