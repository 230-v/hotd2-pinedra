/* Pinedra's local stubs for a headless 32-bit ARM build: no OpenGL, no renderer (render.c, draw.c left out); pvr.c's
   drawing is skipped with --headless, these are never reached for pictures */
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <stdint.h>
#include "render.h"

void glBindTexture(GLenum t, GLuint n) { (void)t; (void)n; }
void glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = 0; }
void glPixelStorei(GLenum p, GLint v) { (void)p; (void)v; }
void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum t, void *d) { (void)x; (void)y; (void)w; (void)h; (void)f; (void)t; (void)d; }
void glTexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *p)
{ (void)t; (void)l; (void)i; (void)w; (void)h; (void)b; (void)f; (void)ty; (void)p; }

int render_target_w, render_target_h;
void render_set_background(float r, float g, float b) { (void)r; (void)g; (void)b; }
void port_render_init(void) {}
void port_render_frame(int w, int h) { (void)w; (void)h; }
void port_render_to(uint32_t *out, int w, int h) { (void)out; (void)w; (void)h; }
void render_setup(void) {}
void render_flush(int w, int h) { (void)w; (void)h; }
void render_tris(const struct rvert *v, unsigned n, const struct rdraw *mode) { (void)v; (void)n; (void)mode; }
