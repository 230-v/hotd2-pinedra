#!/usr/bin/env python3
"""Adds PND_TADUMP to a Flycast v2.7 source tree (run it in the tree). Our own; the format is Pinedra's tools/vr2/tadump.py.
  PND_TADUMP=N        save every Nth render: tadump_K.bin (TA words, registers, texture memory) and tadump_K.ppm (Flycast's picture)
  PND_TADUMP_DIR=DIR  where; also renders.csv, one line for EVERY render"""
import pathlib
def sub(p,pairs):
    p=pathlib.Path(p); s=p.read_text()
    for a,b in pairs:
        assert s.count(a)==1,(str(p),a,s.count(a)); s=s.replace(a,b)
    p.write_text(s)
sub('core/hw/pvr/ta_ctx.h',[("	TA_context *nextContext = nullptr;\n","	TA_context *nextContext = nullptr;\n	u32 pndRender = 0; // PND_TADUMP: the saved render's number\n")])
sub('core/hw/pvr/Renderer_if.cpp',[
("class PvrMessageQueue\n{",r'''// PND_TADUMP (local, for measurements): see port/tools/flycast_tadump.py
#include "hw/pvr/pvr_mem.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::string pndPath(const char *fmt, u32 n)
{
	const char *d = getenv("PND_TADUMP_DIR");
	char b[64];
	snprintf(b, sizeof b, fmt, n);
	return std::string(d ? d : ".") + "/" + b;
}
static void pndSaveRender(TA_context *ctx)
{
	static const int every = getenv("PND_TADUMP") ? atoi(getenv("PND_TADUMP")) : 0;
	static u32 count;
	static FILE *log;
	ctx->pndRender = 0;
	if (every <= 0)
		return;
	count++;
	std::vector<u8> ta;
	int passes = 0;
	for (TA_context *c = ctx; c != nullptr; c = c->nextContext, passes++)
		ta.insert(ta.end(), c->getTADataBegin(), c->getTADataEnd());
	const bool rtt = (FB_W_SOF1 & 0x1000000) != 0;
	if (log == nullptr && (log = fopen(pndPath("renders.csv", 0).c_str(), "w")) != nullptr)
		fprintf(log, "render,rtt,passes,ta_bytes,fb_w_sof1,fb_w_ctrl,scaler_ctl,x_clip,y_clip\n");
	if (log != nullptr) {
		fprintf(log, "%u,%d,%d,%zu,%08x,%08x,%08x,%08x,%08x\n", count, rtt, passes, ta.size(), FB_W_SOF1, FB_W_CTRL.full,
				SCALER_CTL.full, FB_X_CLIP.full, FB_Y_CLIP.full);
		fflush(log);
	}
	if (count % every != 0)
		return;
	FILE *f = fopen(pndPath("tadump_%u.bin", count).c_str(), "wb");
	if (f == nullptr)
		return;
	const u32 h[8] { 0x44525650, 1, count, (u32)ta.size(), pvr_RegSize, VRAM_SIZE, ctx->Address, rtt };
	fwrite(h, 4, 8, f);
	fwrite(ta.data(), 1, ta.size(), f);
	fwrite(pvr_regs, 1, pvr_RegSize, f);
	fwrite(&vram[0], 1, VRAM_SIZE, f);
	fclose(f);
	ctx->pndRender = count;
}
static void pndSavePicture(u32 n)
{
	std::vector<u8> data;
	int w = -1, h = -1; // the framebuffer's own size (GetLastFrame otherwise squares the pixels: 478 lines)
	if (!renderer->GetLastFrame(data, w, h))
		return;
	if (FILE *f = fopen(pndPath("tadump_%u.ppm", n).c_str(), "wb")) {
		fprintf(f, "P6\n%d %d\n255\n", w, h);
		fwrite(data.data(), 1, (size_t)w * h * 3, f);
		fclose(f);
	}
}

class PvrMessageQueue
{'''),
("		if (!renderToScreen)\n			renderEnd.Set();\n		else if","		if (taContext->pndRender != 0 && renderToScreen)\n			pndSavePicture(taContext->pndRender);\n		if (!renderToScreen)\n			renderEnd.Set();\n		else if"),
("	FillBGP(ctx);\n","	FillBGP(ctx);\n	pndSaveRender(ctx);\n")])
sub('core/rend/gles/gldraw.cpp',[("	if (width != 0) {\n		height = width / gl.ofbo.aspectRatio;","	if (width == -1) {\n		width = framebuffer->getWidth();\n		height = framebuffer->getHeight();\n	}\n	else if (width != 0) {\n		height = width / gl.ofbo.aspectRatio;")])
print('patched')
