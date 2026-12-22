#ifndef WII_GFX_H
#define WII_GFX_H

#include <gctypes.h>

#define GFX_W 640
#define GFX_H 480

/* Color RGBA8 empaquetado como 0xRRGGBBAA (formato GX_Color1u32) */
#define GFX_RGBA(r, g, b, a) \
    ((((u32)(r) & 0xFF) << 24) | (((u32)(g) & 0xFF) << 16) | \
     (((u32)(b) & 0xFF) << 8) | ((u32)(a) & 0xFF))
#define GFX_RGB(r, g, b) GFX_RGBA(r, g, b, 255)

void gfx_init(void);
void gfx_shutdown(void);
void gfx_begin_frame(void);
void gfx_end_frame(void);

/* Primitivas; coordenadas con origen arriba-izquierda (0,0 .. 640,480) */
void gfx_rect(float x, float y, float w, float h, u32 rgba);
void gfx_rect_line(float x, float y, float w, float h, float t, u32 rgba);
void gfx_line(float x1, float y1, float x2, float y2, u32 rgba);
void gfx_thick_line(float x1, float y1, float x2, float y2, float t, u32 rgba);
void gfx_quad(float x1, float y1, float x2, float y2,
              float x3, float y3, float x4, float y4, u32 rgba);
void gfx_circle(float cx, float cy, float r, u32 rgba);
void gfx_circle_line(float cx, float cy, float r, u32 rgba);
void gfx_line_strip(const float *xy, int count, u32 rgba);

/* Texto con fuente ROM; size = altura en pixeles */
int gfx_text_width(const char *text, int size);
void gfx_text(int x, int y, int size, u32 rgba, const char *text);
void gfx_text_right(int x_right, int y, int size, u32 rgba, const char *text);
void gfx_text_center(int x_center, int y, int size, u32 rgba, const char *text);

/* Cubo 3D orientado por matriz de rotacion 3x3 */
void gfx_cube(float cx, float cy, float scale, const float m[3][3]);

#endif
