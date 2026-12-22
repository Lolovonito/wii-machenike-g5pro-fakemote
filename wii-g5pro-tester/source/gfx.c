#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>

#include <gccore.h>
#include <ogc/system.h>
#include <ogc/cache.h>

#include "gfx.h"

#define FIFO_SIZE (256 * 1024)
#define FONT_ROW_H 480.0f

static void *g_xfb = NULL;
static GXRModeObj *g_rmode = NULL;
static sys_fontheader *g_font = NULL;
static GXTexObj g_fonttex;
static u8 *g_fifo = NULL;
static int g_efb_h = 480;

static inline s16 sx(float x)
{
    return (s16)x;
}

static inline s16 sy(float y)
{
    /* Convierte y top-down a y GX (origen abajo-izquierda) */
    return (s16)(FONT_ROW_H - y);
}

static void font_activate(void)
{
    void *texels;
    u32 texture_size;

    texels = (void *)g_font + g_font->sheet_image;
    GX_InitTexObj(&g_fonttex, texels,
                  g_font->sheet_width, g_font->sheet_height,
                  g_font->sheet_format, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&g_fonttex, GX_LINEAR, GX_LINEAR, 0.f, 0.f, 0.f,
                     GX_TRUE, GX_TRUE, GX_ANISO_1);
    GX_LoadTexObj(&g_fonttex, GX_TEXMAP0);
    texture_size = GX_GetTexBufferSize(g_font->sheet_width, g_font->sheet_height,
                                        g_font->sheet_format, GX_FALSE, 0);
    DCStoreRange(texels, texture_size);
    GX_InvalidateTexAll();
}

static void setup_font(void)
{
    if (SYS_GetFontEncoding() == 0)
        g_font = (sys_fontheader *)memalign(32, SYS_FONTSIZE_ANSI);
    else
        g_font = (sys_fontheader *)memalign(32, SYS_FONTSIZE_SJIS);
    if (!g_font)
        return;
    SYS_InitFont(g_font);
    font_activate();
}

static void setup_gx(void)
{
    GXColor bg = { 11, 15, 20, 255 };

    g_fifo = (u8 *)MEM_K0_TO_K1(memalign(32, FIFO_SIZE));
    if (!g_fifo)
        return;
    memset(g_fifo, 0, FIFO_SIZE);
    GX_Init(g_fifo, FIFO_SIZE);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_S16, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_S16, 0);

    GX_SetTexCoordScaleManually(GX_TEXCOORD0, GX_TRUE, 1, 1);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetCopyClear(bg, GX_MAX_Z24);

    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0,
                   GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
}

static void setup_viewport(void)
{
    Mtx44 proj;
    u32 w = g_rmode->fbWidth;
    u32 h = g_rmode->efbHeight;
    u32 yoff = 0;
    f32 yscale;

    g_efb_h = (int)h;
    if (h > 480)
        yoff = (h - 480) / 2;

    guOrtho(proj, 0, 480, 0, 640, 0, 1);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    GX_SetViewport(0, (f32)yoff, 640, 480, 0, 1);

    yscale = GX_GetYScaleFactor(h, g_rmode->xfbHeight);
    GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, w, h);
    GX_SetDispCopySrc(0, 0, w, h);
    GX_SetDispCopyDst(w, g_rmode->xfbHeight);
    GX_SetCopyFilter(g_rmode->aa, g_rmode->sample_pattern, GX_TRUE, g_rmode->vfilter);
}

void gfx_init(void)
{
    VIDEO_Init();
    g_rmode = VIDEO_GetPreferredMode(NULL);
    g_xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(g_rmode));
    VIDEO_Configure(g_rmode);
    VIDEO_SetNextFramebuffer(g_xfb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (g_rmode->viTVMode & VI_NON_INTERLACE)
        VIDEO_WaitVSync();

    setup_gx();
    setup_font();
    setup_viewport();
}

void gfx_shutdown(void)
{
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

static inline void prims_begin(void)
{
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetNumTexGens(0);
    GX_SetVtxDesc(GX_VA_TEX0, GX_NONE);
}

static inline void text_begin(void)
{
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetNumTexGens(1);
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    GX_LoadTexObj(&g_fonttex, GX_TEXMAP0);
}

void gfx_begin_frame(void)
{
    prims_begin();
}

void gfx_end_frame(void)
{
    GX_DrawDone();
    GX_CopyDisp(g_xfb, GX_TRUE);
    GX_Flush();
    VIDEO_WaitVSync();
}

void gfx_rect(float x, float y, float w, float h, u32 rgba)
{
    s16 x1, x2, yb, yt;

    if (w <= 0.0f || h <= 0.0f)
        return;
    prims_begin();
    x1 = sx(x);
    x2 = sx(x + w);
    yb = sy(y + h);
    yt = sy(y);
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2s16(x1, yb); GX_Color1u32(rgba);
    GX_Position2s16(x2, yb); GX_Color1u32(rgba);
    GX_Position2s16(x2, yt); GX_Color1u32(rgba);
    GX_Position2s16(x1, yt); GX_Color1u32(rgba);
    GX_End();
}

void gfx_rect_line(float x, float y, float w, float h, float t, u32 rgba)
{
    gfx_rect(x, y, w, t, rgba);
    gfx_rect(x, y + h - t, w, t, rgba);
    gfx_rect(x, y, t, h, rgba);
    gfx_rect(x + w - t, y, t, h, rgba);
}

void gfx_line(float x1, float y1, float x2, float y2, u32 rgba)
{
    prims_begin();
    GX_Begin(GX_LINES, GX_VTXFMT0, 2);
    GX_Position2s16(sx(x1), sy(y1)); GX_Color1u32(rgba);
    GX_Position2s16(sx(x2), sy(y2)); GX_Color1u32(rgba);
    GX_End();
}

void gfx_thick_line(float x1, float y1, float x2, float y2, float t, u32 rgba)
{
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    float nx, ny;

    if (len < 0.001f)
        return;
    nx = -dy / len * (t * 0.5f);
    ny = dx / len * (t * 0.5f);
    gfx_quad(x1 + nx, y1 + ny, x2 + nx, y2 + ny,
             x2 - nx, y2 - ny, x1 - nx, y1 - ny, rgba);
}

void gfx_quad(float x1, float y1, float x2, float y2,
              float x3, float y3, float x4, float y4, u32 rgba)
{
    prims_begin();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2s16(sx(x1), sy(y1)); GX_Color1u32(rgba);
    GX_Position2s16(sx(x2), sy(y2)); GX_Color1u32(rgba);
    GX_Position2s16(sx(x3), sy(y3)); GX_Color1u32(rgba);
    GX_Position2s16(sx(x4), sy(y4)); GX_Color1u32(rgba);
    GX_End();
}

void gfx_circle(float cx, float cy, float r, u32 rgba)
{
    int i;
    const int n = 24;

    prims_begin();
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, (u16)(n + 2));
    GX_Position2s16(sx(cx), sy(cy)); GX_Color1u32(rgba);
    for (i = 0; i <= n; i++) {
        float a = (float)i * 6.2831853f / (float)n;
        GX_Position2s16(sx(cx + cosf(a) * r), sy(cy + sinf(a) * r));
        GX_Color1u32(rgba);
    }
    GX_End();
}

void gfx_circle_line(float cx, float cy, float r, u32 rgba)
{
    int i;
    const int n = 24;

    prims_begin();
    GX_Begin(GX_LINESTRIP, GX_VTXFMT0, (u16)(n + 1));
    for (i = 0; i <= n; i++) {
        float a = (float)i * 6.2831853f / (float)n;
        GX_Position2s16(sx(cx + cosf(a) * r), sy(cy + sinf(a) * r));
        GX_Color1u32(rgba);
    }
    GX_End();
}

void gfx_line_strip(const float *xy, int count, u32 rgba)
{
    int i;
    if (count < 2)
        return;
    prims_begin();
    GX_Begin(GX_LINESTRIP, GX_VTXFMT0, (u16)count);
    for (i = 0; i < count; i++) {
        GX_Position2s16(sx(xy[i * 2]), sy(xy[i * 2 + 1]));
        GX_Color1u32(rgba);
    }
    GX_End();
}

int gfx_text_width(const char *text, int size)
{
    int x = 0;
    const char *p;
    void *image;
    s32 xpos, ypos, width;

    if (!g_font || !text)
        return 0;
    for (p = text; *p; p++) {
        u8 c = (u8)*p;
        if (c < g_font->first_char)
            continue;
        SYS_GetFontTexture(c, &image, &xpos, &ypos, &width);
        x += width * size / g_font->cell_height;
    }
    return x;
}

static void draw_glyph(int x, int y_top, int size, u32 rgba, s32 s1, s32 t1)
{
    s16 x1 = sx((float)x);
    s16 y1 = sy((float)y_top);
    s16 x2 = (s16)(x1 + g_font->cell_width * size / g_font->cell_height);
    s16 y2 = (s16)(y1 - size);
    s16 s2 = (s16)(s1 + g_font->cell_width);
    s16 t2 = (s16)(t1 + g_font->cell_height);

    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2s16(x1, y2); GX_Color1u32(rgba); GX_TexCoord2s16((s16)s1, (s16)t1);
    GX_Position2s16(x2, y2); GX_Color1u32(rgba); GX_TexCoord2s16(s2, (s16)t1);
    GX_Position2s16(x2, y1); GX_Color1u32(rgba); GX_TexCoord2s16(s2, t2);
    GX_Position2s16(x1, y1); GX_Color1u32(rgba); GX_TexCoord2s16((s16)s1, t2);
    GX_End();
}

void gfx_text(int x, int y, int size, u32 rgba, const char *text)
{
    int cx = x;
    const char *p;
    void *image;
    s32 xpos, ypos, width;

    if (!g_font || !text || size <= 0)
        return;
    text_begin();
    for (p = text; *p; p++) {
        u8 c = (u8)*p;
        if (c < g_font->first_char)
            continue;
        SYS_GetFontTexture(c, &image, &xpos, &ypos, &width);
        draw_glyph(cx, y, size, rgba, xpos, ypos);
        cx += width * size / g_font->cell_height;
    }
}

void gfx_text_right(int x_right, int y, int size, u32 rgba, const char *text)
{
    int w = gfx_text_width(text, size);
    gfx_text(x_right - w, y, size, rgba, text);
}

void gfx_text_center(int x_center, int y, int size, u32 rgba, const char *text)
{
    int w = gfx_text_width(text, size);
    gfx_text(x_center - w / 2, y, size, rgba, text);
}

/* ---------- Cubo 3D (painter's algorithm, portado de gyro_widgets.py) ---------- */

typedef struct {
    float v[4][3];
    float n[3];
    int r, g, b;
} cube_face_t;

static const cube_face_t g_faces[6] = {
    { { {1,-1,-1}, {1,1,-1}, {1,1,1}, {1,-1,1} }, {1,0,0}, 0xd6, 0x5a, 0x5a },
    { { {-1,-1,-1}, {-1,-1,1}, {-1,1,1}, {-1,1,-1} }, {-1,0,0}, 0x8f, 0x3f, 0x3f },
    { { {-1,1,-1}, {-1,1,1}, {1,1,1}, {1,1,-1} }, {0,1,0}, 0x48, 0xbb, 0x7a },
    { { {-1,-1,-1}, {1,-1,-1}, {1,-1,1}, {-1,-1,1} }, {0,-1,0}, 0x2f, 0x7a, 0x52 },
    { { {-1,-1,1}, {1,-1,1}, {1,1,1}, {-1,1,1} }, {0,0,1}, 0x5a, 0x9b, 0xe6 },
    { { {-1,-1,-1}, {-1,1,-1}, {1,1,-1}, {1,-1,-1} }, {0,0,-1}, 0x3a, 0x6a, 0xa8 },
};

static const float g_light[3] = { -0.33f, 0.55f, 0.77f };

static void body_to_display(const float m[3][3], const float v[3], float out[3])
{
    float wx = m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2];
    float wy = m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2];
    float wz = m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2];
    out[0] = -wy;
    out[1] = wz;
    out[2] = -wx;
}

static void project_point(float cx, float cy, float scale, const float p[3],
                          float *sx_out, float *sy_out)
{
    float f = 5.0f / (5.0f - p[2]);
    *sx_out = cx + p[0] * f * scale;
    *sy_out = cy - p[1] * f * scale;
}

void gfx_cube(float cx, float cy, float scale, const float m[3][3])
{
    typedef struct {
        float depth;
        float sx[4], sy[4];
        u32 color;
    } draw_face_t;
    draw_face_t order[6];
    int i, j;

    for (i = 0; i < 6; i++) {
        const cube_face_t *face = &g_faces[i];
        float nd[3];
        float pts[4][3];
        float depth = 0.0f;
        float light;

        for (j = 0; j < 4; j++) {
            body_to_display(m, face->v[j], pts[j]);
            project_point(cx, cy, scale, pts[j], &order[i].sx[j], &order[i].sy[j]);
            depth += pts[j][2];
        }
        order[i].depth = depth * 0.25f;
        body_to_display(m, face->n, nd);
        light = nd[0] * g_light[0] + nd[1] * g_light[1] + nd[2] * g_light[2];
        if (light < 0.0f)
            light = 0.0f;
        {
            float f = 0.42f + 0.58f * light;
            int r = (int)((float)face->r * f);
            int g = (int)((float)face->g * f);
            int b = (int)((float)face->b * f);
            order[i].color = GFX_RGB(r, g, b);
        }
    }

    /* ordenar de mas lejos a mas cerca (depth ascendente) */
    for (i = 0; i < 5; i++) {
        for (j = i + 1; j < 6; j++) {
            if (order[j].depth < order[i].depth) {
                draw_face_t tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }

    for (i = 0; i < 6; i++) {
        gfx_quad(order[i].sx[0], order[i].sy[0], order[i].sx[1], order[i].sy[1],
                 order[i].sx[2], order[i].sy[2], order[i].sx[3], order[i].sy[3],
                 order[i].color);
    }

    /* Ejes X/Y/Z */
    {
        static const float axes[3][3] = { {1,0,0}, {0,1,0}, {0,0,1} };
        static const u32 cols[3] = {
            GFX_RGB(0xff, 0x6b, 0x6b), GFX_RGB(0x45, 0xd4, 0x83), GFX_RGB(0x5a, 0xa7, 0xff)
        };
        static const char *labels[3] = { "X", "Y", "Z" };
        float origin[3] = { 0, 0, 0 };
        float p0[3], p1[3], p2[3];
        float ox, oy, tx, ty, lx, ly;

        body_to_display(m, origin, p0);
        project_point(cx, cy, scale, p0, &ox, &oy);
        for (i = 0; i < 3; i++) {
            float v1[3] = { axes[i][0] * 1.5f, axes[i][1] * 1.5f, axes[i][2] * 1.5f };
            float v2[3] = { axes[i][0] * 1.75f, axes[i][1] * 1.75f, axes[i][2] * 1.75f };
            body_to_display(m, v1, p1);
            body_to_display(m, v2, p2);
            project_point(cx, cy, scale, p1, &tx, &ty);
            project_point(cx, cy, scale, p2, &lx, &ly);
            gfx_thick_line(ox, oy, tx, ty, 2.0f, cols[i]);
            gfx_rect(tx - 2.0f, ty - 2.0f, 4.0f, 4.0f, cols[i]);
            gfx_text_center((int)lx, (int)ly - 5, 10, cols[i], labels[i]);
        }
    }
}
