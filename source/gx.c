//
// gx.c - immediate-mode layer on citro3d (PICA200)
//
// Sequence per frame:
//   GX_BeginFrame()            clear buffers
//   GX_Begin3D/2D/Bottom()     new "pass" (matrix + target display)
//   GX_Begin ... GX_End        collect vertices, bundle them into draw blocks
//   GX_EndFrame()              C3D_FrameBegin, clear, draw all passes
//
// The 3D geometry stays in Doom coordinates (1 unit = 1/1024 GL unit,
// exactly as on the DS: fixed 16.16 >> 26). Transparent 3D polygons are drawn
// after all opaque ones (as on the DS).
//

#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "gx_priv.h"
#include "n3ds.h"

#include "gx_shbin.h"

extern int m_vsync;     // Display menu (m_main.c)
extern int m_fpslimit;

// ----------------------------------------------------------------------
// Constants
// ----------------------------------------------------------------------

#define GX_MAX_VERTS        100000      // per buffer
#define GX_NUM_VBUFS        3           // the GPU may still read the last two frames
#define GX_MAX_INDICES      65536       // per buffer (16-bit indices: only vertices below 65536)
#define GX_MAX_RECORDS      12288
#define GX_MAX_PASSES       256
#define GX_WORLD_K          (1.0f / 67108864.0f)    // Fixed 16.16 -> GL (1/2^26)
#define GX_MAPUNIT_K        (1.0f / 1024.0f)        // map points -> GL

#define GX_NEAR             0.002f
#define GX_FAR              24.0f

#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
    GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
    GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#define PF_CULL_MASK        (3 << 6)

typedef struct
{
    float   x, y, z;
    float   u, v;
    u8      r, g, b, a;
} gxvtx_t;

typedef struct
{
    u32         first;
    u32         count;
    gxtex_t*    tex;
    u32         polyflags;      // masked, without alpha
    u16         texflags;
    u8          pass;
    u8          blend;
    u8          defer;
    u8          light;          // added to the texture before the color (sprites, see GX_SpriteLight)
} gxrec_t;

// Kinds of passes
enum
{
    PASS_3D,            // the 3D scene (Doom coordinates, camera)
    PASS_2D,            // 2D in screen pixels or the virtual 256x192
    PASS_SKYPLANE       // perspective without camera (cloud sky)
};

typedef struct
{
    u8          target;         // 0 = top, 1 = bottom
    u8          kind;           // PASS_3D, PASS_2D or PASS_SKYPLANE
    u8          hud;            // 2D layout: 0 = scaled, 1 = HUD, 2 = top left, 3 = centered, 4 = sky (see Begin2DPass)
    C3D_Mtx     mtx;
    C3D_Mtx     view;           // 3D pass: view matrix and field of view (for the second eye)
    float       fovy;
    float       ox, oy, sc;     // mapping virtual 256x192 -> target pixels
    float       w, h;           // target size
} gxpass_t;

// ----------------------------------------------------------------------
// State
// ----------------------------------------------------------------------

u32     gx_frame = 0;
int     gx_stat_verts = 0;
int     gx_stat_batches = 0;
int     gx_prev_verts = 0;
int     gx_prev_batches = 0;
unsigned long long gx_tk[4];     // ticks: flush, FrameBegin (wait time), draw commands, FrameEnd

static float stereo_fovy = 45.0f;   // field of view of the last 3D pass (sky in 3D, see InfinityParallax)
static C3D_RenderTarget*    tgt_top = NULL;
static C3D_RenderTarget*    tgt_top_r = NULL;       // right eye, only created when 3D is switched on
static C3D_RenderTarget*    tgt_bot = NULL;

static DVLB_s*              vsh_dvlb = NULL;
static shaderProgram_s      vsh_prog;
static int                  uloc_proj = -1;
static int                  uloc_fog = -1;          // fog coordinate per GL unit of distance

static gxvtx_t*             vbuf = NULL;        // buffer of the current frame
static gxvtx_t*             vbuf_base = NULL;   // GX_NUM_VBUFS buffers (the GPU may still be reading the previous frames)
static u16*                 ibuf_base = NULL;   // index buffers for merged batches, one per vertex buffer
static u16*                 ibuf = NULL;
static int                  icount = 0;
static int                  vcount = 0;
static int                  vstart = 0;
static int                  voverflow = 0;

static gxrec_t              recs[GX_MAX_RECORDS];
static int                  nrecs = 0;

static gxpass_t             passes[GX_MAX_PASSES];
static int                  npasses = 0;
static int                  curpass = -1;
static int                  frame_open = 0;     // 1 between GX_BeginFrame and GX_EndFrame

static void GXDiag(const char* text);

// State of the current vertex input
static u32                  cur_poly = POLY_ALPHA(31) | POLY_CULL_NONE;
static gxtex_t*             cur_tex = NULL;
static int                  cur_texflags = 0;
static float                cur_tw = 1.0f, cur_th = 1.0f;
static float                cur_itw = 1.0f, cur_ith = 1.0f;     // 1 / size: a multiply is much cheaper than a divide
static u8                   cur_r = 255, cur_g = 255, cur_b = 255, cur_a = 255;
static u8                   cur_light = 0;
static float                cur_u = 0, cur_v = 0;
static int                  cur_prim = GX_TRIANGLES;
static int                  prim_n = 0;
static gxvtx_t              prim_v[3];

static float                fov_y = 74.0f;
static u32                  clear_color = 0x000000FF;

// Fog
static int                  fog_on = 0;
static int                  fog_near = -1;
static u32                  fog_color = 0;
static C3D_Tex              fog_tex;            // fog texture (see BuildFogTexture)
static int                  fog_tex_ok = 0;
static float                fog_tex_scale = 1.0f;   // texture coordinate per GL unit of distance

// ----------------------------------------------------------------------
// Helper functions
// ----------------------------------------------------------------------

static inline u8 Expand5(u32 v)
{
    v &= 31;
    return (u8)((v << 3) | (v >> 2));
}

static void SetCurrentColor15(u32 c)
{
    cur_r = Expand5(c);
    cur_g = Expand5(c >> 5);
    cur_b = Expand5(c >> 10);
}

static void UpdateAlpha(void)
{
    u32 a = (cur_poly >> 16) & 31;

    if(a == 0 || a >= 31)
        cur_a = 255;
    else
        cur_a = (u8)((a * 255) / 31);
}

// DS fog: computes the fog strength (0..1) for a view depth z (GL units)
static float DSFogAmount(float z, int nearparam)
{
    const float n = 0.002f, f = 1000.0f;
    float zndc, d, d0, idx, v;
    int i;

    if(z < n)
        z = n;

    zndc = ((f + n) / (f - n)) - ((2.0f * f * n) / ((f - n) * z));
    d = (zndc + 1.0f) * 0.5f * 32767.0f;
    d0 = 32767.0f - ((float)(1000 - nearparam) * 10.0f);

    idx = (d - d0) / 8.0f;      // step width 0x400 >> 7

    if(idx <= 0.0f)
        return 0.0f;

    if(idx >= 31.0f)
        return 127.0f / 128.0f;

    i = (int)idx;

    // table: i*4 (i < 31), entry 31 = 0x7F, linearly interpolated
    v = (float)(i * 4) + ((idx - (float)i) * 4.0f);

    if(i >= 30)
        v = 120.0f + ((idx - 30.0f) * 7.0f);

    return v / 128.0f;
}

//
// Fog
// The fog unit of the GPU is not used: with it, parts of walls and floors went missing on the
// real hardware (MAP3, MAP38, not in Azahar), depending on the glow, the order of the batches
// and the fog switches. Instead the vertex shader puts the distance into texture coordinate 1,
// texture unit 1 looks up the fog in a texture (alpha = how much of the color stays) and
// the third texture combiner stage mixes the color with the fog color (SetupRecordState).
//
#define FOG_TEX_W   1024

// The fog that the fog unit made of the DS fog curve at the distance z (GL units): its table had
// 128 entries indexed by the depth value (1 = near, 0 = far), linearly interpolated, so the look
// stays the same. t holds the 129 values at the depths 0, 1/128, ... 1.
static float UnitFog(const float* t, float z)
{
    float d;
    int k;

    if(z <= GX_NEAR)
        return t[128];

    d = (GX_NEAR * (GX_FAR - z)) / (z * (GX_FAR - GX_NEAR)) * 128.0f;

    if(d <= 0.0f)
        return t[0];

    k = (int)d;

    if(k >= 128)
        return t[128];

    return t[k] + ((t[k + 1] - t[k]) * (d - (float)k));
}

static void BuildFogTexture(int nearparam)
{
    float t[129];
    float range, last, diff;
    u8* data;
    int i, x, y;

    for(i = 0; i <= 128; i++)
    {
        float depth = (float)i / 128.0f;
        float z = (GX_FAR * GX_NEAR) / ((depth * (GX_FAR - GX_NEAR)) + GX_NEAR);

        t[i] = 1.0f - DSFogAmount(z, nearparam);
    }

    // the distance from which on the fog hardly changes (farther away the texture is clamped)
    last = UnitFog(t, GX_FAR);

    for(range = GX_FAR; range > 0.3f; range *= 0.97f)
    {
        diff = UnitFog(t, range * 0.97f) - last;

        if(diff > 0.5f / 255.0f || diff < -0.5f / 255.0f)
            break;
    }

    if(!fog_tex_ok)
    {
        if(!C3D_TexInit(&fog_tex, FOG_TEX_W, 8, GPU_A8))
            return;

        C3D_TexSetFilter(&fog_tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&fog_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        fog_tex_ok = 1;
    }

    data = (u8*)fog_tex.data;

    for(x = 0; x < FOG_TEX_W; x++)
    {
        float z = ((float)x + 0.5f) / (float)FOG_TEX_W * range;
        float f = UnitFog(t, z);
        u8 a = (u8)((f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f)) * 255.0f + 0.5f);

        // 8x8 tiles, the texels of a tile in Morton order; all 8 rows are the same
        for(y = 0; y < 8; y++)
        {
            int m = (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
            data[(x >> 3) * 64 + m] = a;
        }
    }

    GSPGPU_FlushDataCache(data, FOG_TEX_W * 8);
    fog_tex_scale = 1.0f / range;
    C3D_TexBind(1, &fog_tex);
}

static void NewPass(int target, int kind)
{
    gxpass_t* p;

    // After GX_EndFrame nothing may be recorded: the frame was sent and the GPU reads the
    // vertex buffer (a menu change in the middle of a frame runs frames of its own, then the
    // old frame went on writing into the buffer of the last one)
    if(!frame_open)
    {
        GXDiag("recording after the frame was sent (ignored)");
        curpass = -1;
        return;
    }

    if(npasses >= GX_MAX_PASSES)
    {
        curpass = -1;
        return;
    }

    p = &passes[npasses];
    p->target = (u8)target;
    p->kind = (u8)kind;
    p->hud = 0;
    p->ox = 0.0f;
    p->oy = 0.0f;
    p->sc = 1.0f;
    p->w = target ? (float)GX_BOT_W : (float)GX_TOP_W;
    p->h = (float)GX_TOP_H;

    Mtx_Identity(&p->mtx);

    curpass = npasses++;
}

//
// State
//

void GX_PolyFormat(uint32 flags)
{
    cur_poly = flags;
    UpdateAlpha();
}

void GX_Texture(gxtex_t* tex, int texflags)
{
    // the same texture again (many walls and floors in a row): only the flags
    if(tex && tex == cur_tex)
    {
        cur_texflags = texflags;
        return;
    }

    cur_tex = tex;
    cur_texflags = texflags;

    if(tex)
    {
        GXTex_Touch(tex);
        cur_tw = (float)GXTex_Width(tex);
        cur_th = (float)GXTex_Height(tex);
        cur_itw = 1.0f / cur_tw;
        cur_ith = 1.0f / cur_th;
    }
    else
    {
        cur_tw = cur_th = 1.0f;
        cur_itw = cur_ith = 1.0f;
    }
}

void GX_NoTexture(void)
{
    cur_tex = NULL;
    cur_texflags = 0;
    cur_tw = cur_th = 1.0f;
    cur_itw = cur_ith = 1.0f;
}

// Alpha of the next vertices in 256 steps (0..255). POLY_ALPHA has only 32 steps; call this
// after GX_PolyFormat (which sets the alpha of the format), with a POLY_ALPHA of 1..30 so that
// the blending is on.
void GX_Alpha8(int a)
{
    cur_a = (u8)((a < 0) ? 0 : (a > 255) ? 255 : a);
}

void GX_Color15(rcolor c)
{
    SetCurrentColor15((u32)c);
}

// Light level (0..255) that is added to the texture before it is multiplied with the color,
// like the sprites on the N64: (texture + light) x color. A sprite in a bright flash gets
// almost white. 0 = normal (texture x color); set it back to 0 after the sprite.
void GX_SpriteLight(int level)
{
    //cur_light = 0;      // TEST
    cur_light = (u8)((level < 0) ? 0 : (level > 255) ? 255 : level);
}

// color made with RGB24 (8 bits per channel)
void GX_Color24(rcolor c)
{
    cur_r = (u8)(c & 255);
    cur_g = (u8)((c >> 8) & 255);
    cur_b = (u8)((c >> 16) & 255);
}

void GX_ColorRGB(int r, int g, int b)
{
    cur_r = (u8)r;
    cur_g = (u8)g;
    cur_b = (u8)b;
}

void GX_TexCoord(float u, float v)
{
    cur_u = u * cur_itw;
    // PICA: v = 0 is at the bottom (last memory row) -> flip vertically
    cur_v = 1.0f - (v * cur_ith);
}

void GX_SetClearColor(rcolor color)
{
    u32 c = (u32)color;

    clear_color = ((u32)Expand5(c) << 24) | ((u32)Expand5(c >> 5) << 16) |
                  ((u32)Expand5(c >> 10) << 8) | 0xFF;
}

// clear color made with RGB24 (sky colors)
void GX_SetClearColor24(rcolor color)
{
    u32 c = (u32)color;

    clear_color = ((c & 255) << 24) | (((c >> 8) & 255) << 16) | (((c >> 16) & 255) << 8) | 0xFF;
}

// color made with RGB24
void GX_SetFog(rcolor color, int nearparam)
{
    fog_color = (u32)color & 0xFFFFFF;
    fog_on = 1;

    if(nearparam != fog_near)
    {
        fog_near = nearparam;
        BuildFogTexture(nearparam);
    }
}

void GX_SetFogOff(void)
{
    fog_on = 0;
}

void GX_SetFov(float fovy_degrees)
{
    fov_y = fovy_degrees;
}

float GX_GpuMs(void)
{
    return C3D_GetDrawingTime();
}

//
// Passes
//

void GX_Begin3D(fixed_t x, fixed_t y, fixed_t z, unsigned yaw, unsigned pitch)
{
    C3D_Mtx proj, view;
    float a, p, sy, cy, sp, cp;
    float px, py, pz;
    gxpass_t* pass;

    NewPass(0, PASS_3D);

    if(curpass < 0)
        return;

    pass = &passes[curpass];

    a = (float)yaw * (6.28318530718f / 4294967296.0f);
    p = (float)(int)pitch * (6.28318530718f / 4294967296.0f);
    sy = sinf(a);
    cy = cosf(a);
    sp = sinf(p);
    cp = cosf(p);

    px = (float)x * GX_WORLD_K;
    py = (float)y * GX_WORLD_K;
    pz = (float)z * GX_WORLD_K;

    // view matrix (camera looks along -Z, right-handed)
    //   right = ( sy, -cy, 0)
    //   up    = (-cy*sp, -sy*sp, cp)
    //   look  = ( cy*cp,  sy*cp, sp)
    Mtx_Identity(&view);

    view.r[0].x = sy;           view.r[0].y = -cy;          view.r[0].z = 0.0f;
    view.r[0].w = -((sy * px) + (-cy * py));

    view.r[1].x = -cy * sp;     view.r[1].y = -sy * sp;     view.r[1].z = cp;
    view.r[1].w = -((-cy * sp * px) + (-sy * sp * py) + (cp * pz));

    view.r[2].x = -cy * cp;     view.r[2].y = -sy * cp;     view.r[2].z = -sp;
    view.r[2].w = -((-cy * cp * px) + (-sy * cp * py) + (-sp * pz));

    // 400x240 window; the middle 320 pixels are exactly 4:3
    Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(fov_y),
        (float)GX_TOP_W / (float)GX_TOP_H, GX_NEAR, GX_FAR, false);

    Mtx_Multiply(&pass->mtx, &proj, &view);

    pass->view = view;
    pass->fovy = fov_y;
    stereo_fovy = fov_y;
}

// Cloud plane: perspective without camera (coordinates in GL space, 1 unit = 1024)
void GX_BeginSkyPlane(float fovy_degrees)
{
    gxpass_t* pass;

    NewPass(0, PASS_SKYPLANE);

    if(curpass < 0)
        return;

    pass = &passes[curpass];

    Mtx_PerspTilt(&pass->mtx, C3D_AngleFromDegrees(fovy_degrees),
        (float)GX_TOP_W / (float)GX_TOP_H, GX_NEAR, GX_FAR, false);
}

static void Begin2DPass(int target, int hud)
{
    gxpass_t* pass;

    if(!frame_open)
    {
        curpass = -1;
        return;
    }

    // Consecutive 2D calls share the same pass
    if(npasses > 0)
    {
        pass = &passes[npasses - 1];

        if(pass->kind == PASS_2D && pass->target == (u8)target && pass->hud == (u8)hud)
        {
            curpass = npasses - 1;
            return;
        }
    }

    NewPass(target, PASS_2D);

    if(curpass < 0)
        return;

    pass = &passes[curpass];
    pass->hud = (u8)hud;

    if(target == 0 && hud)
    {
        // hud 1: HUD/weapon 1:1 pixels (256x192), bottom center of the 400x240 screen
        // hud 2: messages 1:1, top left at the screen edge
        // hud 3: menus 1:1, centered (256x192 in 400x240)
        // hud 4: sky 1:1, top left like hud 2, but with the parallax of infinity in 3D (see SetPassMatrix)
        pass->ox = (hud == 2 || hud == 4) ? 0.0f : (float)((GX_TOP_W - 256) / 2);
        pass->oy = (hud == 2 || hud == 4) ? 0.0f : (hud == 3) ? (float)((GX_TOP_H - 192) / 2) : (float)(GX_TOP_H - 192);
        pass->w = (float)GX_TOP_W;
        pass->sc = 1.0f;
        pass->h = (float)GX_TOP_H;
        Mtx_OrthoTilt(&pass->mtx, 0.0f, pass->w, pass->h, 0.0f, -1.0f, 1.0f, true);
        return;
    }

    // Bottom screen: native 320x240
    pass->ox = 0.0f;
    pass->oy = 0.0f;
    pass->w = (float)GX_BOT_W;
    pass->h = (float)GX_BOT_H;
    pass->sc = 1.0f;

    Mtx_OrthoTilt(&pass->mtx, 0.0f, pass->w, pass->h, 0.0f, -1.0f, 1.0f, true);
}

void GX_Begin2DHud(void)
{
    Begin2DPass(0, 1);
}

void GX_Begin2DCenter(void)
{
    Begin2DPass(0, 3);
}

void GX_Begin2DTopLeft(void)
{
    Begin2DPass(0, 2);
}

void GX_Begin2DSky(void)
{
    Begin2DPass(0, 4);
}

void GX_BeginBottom(void)
{
    Begin2DPass(1, 0);
}

//
// Vertex input
//

//
// Triangle assembly
//
// Triangles are not clipped on the CPU. The PICA200 has no guard band, but no
// artifacts from large triangles near the camera were seen on real hardware
// (New and Old 3DS). If they show up, clip at the near plane and a frustum of
// twice the size here, before the vertices are written.
//
// The vertices of the triangles go straight into the vertex buffer (before, every one
// was first collected in a triangle and copied again). GX_End drops an unfinished
// triangle at the end of a block.
//

static inline void PushVtx(const gxvtx_t* v)
{
    if(vcount >= GX_MAX_VERTS)
    {
        voverflow = 1;
        return;
    }

    vbuf[vcount++] = *v;
}

// A vertex at x/y/z with the current texture coordinates and color
static gxvtx_t MakeVertex(float x, float y, float z)
{
    gxvtx_t v;

    v.x = x;
    v.y = y;
    v.z = z;
    v.u = cur_u;
    v.v = cur_v;
    v.r = cur_r;
    v.g = cur_g;
    v.b = cur_b;
    v.a = cur_a;

    return v;
}

static void EmitVertex(float x, float y, float z)
{
    gxvtx_t v;

    if(curpass < 0)
        return;

    v = MakeVertex(x, y, z);

    switch(cur_prim)
    {
    case GX_TRIANGLES:
        PushVtx(&v);
        break;

    case GX_QUADS:     // handled in EmitVertexQ
    default:
        break;

    case GX_TRISTRIP:
        if(prim_n < 2)
        {
            prim_v[prim_n++] = v;
        }
        else
        {
            // triangle (k-2, k-1, k) or (k-1, k-2, k) for odd k
            if(vstart & 1)
            {
                PushVtx(&prim_v[1]);
                PushVtx(&prim_v[0]);
            }
            else
            {
                PushVtx(&prim_v[0]);
                PushVtx(&prim_v[1]);
            }

            PushVtx(&v);

            prim_v[0] = prim_v[1];
            prim_v[1] = v;
            vstart ^= 1;
        }
        break;
    }
}

// Quads need 4 vertices: separate buffer
static gxvtx_t quad_v[4];
static int quad_n = 0;

static void EmitVertexQ(float x, float y, float z)
{
    gxvtx_t v;

    if(cur_prim != GX_QUADS)
    {
        EmitVertex(x, y, z);
        return;
    }

    if(curpass < 0)
        return;

    v = MakeVertex(x, y, z);
    quad_v[quad_n++] = v;

    if(quad_n == 4)
    {
        PushVtx(&quad_v[0]);
        PushVtx(&quad_v[1]);
        PushVtx(&quad_v[2]);
        PushVtx(&quad_v[0]);
        PushVtx(&quad_v[2]);
        PushVtx(&quad_v[3]);
        quad_n = 0;
    }
}

static int rec_start = 0;

void GX_Begin(int prim)
{
    cur_prim = prim;
    prim_n = 0;
    quad_n = 0;
    vstart = 0;
    rec_start = vcount;
}

void GX_Vertex3x(fixed_t x, fixed_t y, fixed_t z)
{
    EmitVertexQ((float)x * GX_WORLD_K, (float)y * GX_WORLD_K, (float)z * GX_WORLD_K);
}

void GX_Vertex3f(float x, float y, float z)
{
    EmitVertexQ(x * GX_MAPUNIT_K, y * GX_MAPUNIT_K, z * GX_MAPUNIT_K);
}

void GX_Vertex2(float x, float y)
{
    gxpass_t* p;

    if(curpass < 0)
        return;

    p = &passes[curpass];
    EmitVertexQ((x * p->sc) + p->ox, (y * p->sc) + p->oy, 0.0f);
}

void GX_Vertex2Raw(float x, float y)
{
    EmitVertexQ(x, y, 0.0f);
}

// Appends the vertices first .. first + count - 1 of vbuf as a block with the current
// state. A block that follows the previous one with the same state is merged into it.
static void AddRecord(u32 first, u32 count)
{
    gxrec_t* r;
    gxpass_t* p = &passes[curpass];
    u32 flags = cur_poly & (PF_CULL_MASK | POLY_FOG | POLY_NEW_DEPTH | POLY_DEPTHTEST_EQUAL | POLY_ADDITIVE);
    u32 alpha = (cur_poly >> 16) & 31;
    u8 blend = (alpha > 0 && alpha < 31) || (cur_poly & POLY_ADDITIVE);

    // Sprites (the only 3D batches with a new depth) are drawn after all walls and
    // flats, like the blended ones. Sorted among the walls, distant sprites flickered on the
    // real hardware.
    u8 defer = ((blend || (cur_poly & POLY_NEW_DEPTH)) && p->kind == PASS_3D);

    // Merge with the last block if state is equal and contiguous
    if(nrecs > 0)
    {
        r = &recs[nrecs - 1];

        if(r->pass == (u8)curpass && r->blend == blend && r->defer == defer &&
            r->tex == cur_tex && r->texflags == (u16)cur_texflags &&
            r->polyflags == flags && r->light == cur_light && (r->first + r->count) == first)
        {
            r->count += count;
            return;
        }
    }

    if(nrecs >= GX_MAX_RECORDS)
    {
        voverflow = 1;
        return;
    }

    r = &recs[nrecs++];
    r->first = first;
    r->count = count;
    r->tex = cur_tex;
    r->texflags = (u16)cur_texflags;
    r->polyflags = flags;
    r->pass = (u8)curpass;
    r->blend = blend;
    r->defer = defer;
    r->light = cur_light;
}

void GX_End(void)
{
    if(curpass < 0 || vcount <= rec_start)
        return;

    // only whole triangles (the buffer may have become full in the middle of one)
    vcount -= (vcount - rec_start) % 3;

    if(vcount <= rec_start)
        return;

    AddRecord((u32)rec_start, (u32)(vcount - rec_start));
}

// The vertices of the last GX_Begin / GX_End block, valid until the end of the frame.
// They can be kept and drawn again with GX_DrawCached.
int GX_LastBatch(const void** verts)
{
    if(curpass < 0 || vcount <= rec_start)
    {
        *verts = NULL;
        return 0;
    }

    *verts = &vbuf[rec_start];
    return vcount - rec_start;
}

int GX_VertexSize(void)
{
    return (int)sizeof(gxvtx_t);
}

// Draws vertices that were taken from GX_LastBatch earlier, with the current state
void GX_DrawCached(const void* verts, int count)
{
    u32 first;

    if(curpass < 0 || count <= 0)
        return;

    if(vcount + count > GX_MAX_VERTS)
    {
        voverflow = 1;
        return;
    }

    first = (u32)vcount;
    memcpy(&vbuf[vcount], verts, (size_t)count * sizeof(gxvtx_t));
    vcount += count;

    AddRecord(first, (u32)count);
}

//
// Map walls (bottom screen)
// The walls are built once in map coordinates (thin rectangles, half a pixel wide at the
// current zoom) and the GPU turns, moves and scales them with a matrix every frame
// (GX_WallsDraw), so they are only rebuilt when the zoom or the shown walls change. They
// stay in linear memory and are drawn from there (Draw switches the vertex buffer for this
// one batch). Two buffers: a rebuild writes into the one the GPU has not used for the last
// GX_NUM_VBUFS frames (GX_WallsBegin says when that is not the case yet).
//

#define GX_MAX_MAPWALLS 12288

static gxvtx_t* wall_bufs = NULL;       // 2 buffers of GX_MAX_MAPWALLS * 4 vertices
static u16*     wall_index = NULL;      // 0 1 2 0 2 3 for every rectangle (linear memory)
static gxvtx_t* wall_build = NULL;      // buffer being built
static gxvtx_t* wall_cache = NULL;      // buffer with the finished walls
static int      wall_count = 0;         // walls in wall_cache
static int      wall_building = 0;      // walls in wall_build
static int      wall_dirty_lo = 0;      // walls of wall_cache not flushed yet: lo..hi-1
static int      wall_dirty_hi = 0;
static float    wall_half = 0.5f;       // half width in map units
static u32      wall_used[2];           // last frame that drew each buffer
static int      wall_rec = -1;          // batch of the walls in this frame (see Draw)
static int      marks_rec = -1;         // batch of the marks (player arrow, things) in this frame
static int      marks_first = -1;       // first vertex of the marks while they are added
static C3D_Mtx  wall_mtx;               // map -> bottom screen pixels of this frame

static void WallDirty(int lo, int hi)
{
    if(wall_dirty_hi <= wall_dirty_lo)
    {
        wall_dirty_lo = lo;
        wall_dirty_hi = hi;
        return;
    }

    if(lo < wall_dirty_lo)
        wall_dirty_lo = lo;
    if(hi > wall_dirty_hi)
        wall_dirty_hi = hi;
}

static int WallBuf(const gxvtx_t* b)
{
    return (b == wall_bufs) ? 0 : 1;
}

// Starts a rebuild; scale = pixels per map unit. Returns 0 when the free buffer may still
// be in use by the GPU (then try again later).
int GX_WallsBegin(float scale)
{
    gxvtx_t* b;

    if(!wall_bufs)
        return 0;

    b = (wall_cache == wall_bufs) ? wall_bufs + GX_MAX_MAPWALLS * 4 : wall_bufs;

    if(gx_frame - wall_used[WallBuf(b)] < GX_NUM_VBUFS)
        return 0;

    wall_build = b;
    wall_building = 0;
    wall_half = 0.5f / scale;
    return 1;
}

// The corners of a line as a thin rectangle (map units, wall_half wide on each side):
// o[0..3] go around it
static void MapRect(gxvtx_t* o, float x0, float y0, float x1, float y1, int r, int g, int b)
{
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf((dx * dx) + (dy * dy));
    float nx, ny;
    int k;

    if(len < 0.001f)
    {
        dx = 1.0f;
        dy = 0.0f;
        len = 1.0f;
    }

    nx = (-dy / len) * wall_half;
    ny = (dx / len) * wall_half;

    o[0].x = x0 + nx; o[0].y = y0 + ny;
    o[1].x = x0 - nx; o[1].y = y0 - ny;
    o[2].x = x1 - nx; o[2].y = y1 - ny;
    o[3].x = x1 + nx; o[3].y = y1 + ny;

    for(k = 0; k < 4; k++)
    {
        o[k].z = 0.0f;
        o[k].u = 0.0f;
        o[k].v = 0.0f;
        o[k].r = (u8)r;
        o[k].g = (u8)g;
        o[k].b = (u8)b;
        o[k].a = 255;
    }
}

// A wall in map units (between GX_WallsBegin and GX_WallsEnd). Returns its number for
// GX_WallColor, -1 if there is no room.
int GX_WallAdd(float x0, float y0, float x1, float y1, int r, int g, int b)
{
    if(!wall_build || wall_building >= GX_MAX_MAPWALLS)
        return -1;

    MapRect(&wall_build[wall_building * 4], x0, y0, x1, y1, r, g, b);
    return wall_building++;
}

// A newly seen wall without a rebuild: added behind the shown walls. The GPU of the last
// frames only reads the walls before it. Returns its number, -1 if there is no room.
int GX_WallAppend(float x0, float y0, float x1, float y1, int r, int g, int b)
{
    if(!wall_cache || wall_build || wall_count >= GX_MAX_MAPWALLS)
        return -1;

    MapRect(&wall_cache[wall_count * 4], x0, y0, x1, y1, r, g, b);
    WallDirty(wall_count, wall_count + 1);
    return wall_count++;
}

// New color of a shown wall (n from GX_WallAdd or GX_WallAppend)
void GX_WallColor(int n, int r, int g, int b)
{
    gxvtx_t* o;
    int k;

    if(!wall_cache || n < 0 || n >= wall_count)
        return;

    o = &wall_cache[n * 4];

    for(k = 0; k < 4; k++)
    {
        o[k].r = (u8)r;
        o[k].g = (u8)g;
        o[k].b = (u8)b;
    }

    WallDirty(n, n + 1);
}

// The new walls are shown from now on
void GX_WallsEnd(void)
{
    if(!wall_build)
        return;

    if(wall_building >= GX_MAX_MAPWALLS)
        GXDiag("too many map walls");

    wall_cache = wall_build;
    wall_count = wall_building;
    wall_build = NULL;
    wall_dirty_lo = 0;
    wall_dirty_hi = wall_count;
}

// No walls (map off, new level)
void GX_WallsClear(void)
{
    wall_count = 0;
}

// Adds the walls as one batch (after GX_BeginBottom). m: screen x = m[0] * x + m[1] * y + m[2],
// screen y = m[3] * x + m[4] * y + m[5] (map units to pixels).
void GX_WallsDraw(const float* m)
{
    C3D_Mtx a;

    if(curpass < 0)
        return;

    // the matrix is also used by the marks
    Mtx_Identity(&a);
    a.r[0].x = m[0];
    a.r[0].y = m[1];
    a.r[0].w = m[2];
    a.r[1].x = m[3];
    a.r[1].y = m[4];
    a.r[1].w = m[5];
    Mtx_Multiply(&wall_mtx, &passes[curpass].mtx, &a);

    if(!wall_cache || wall_count == 0)
        return;

    GX_NoTexture();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_CULL_NONE);

    // The vertices are not in vbuf: a first far behind it, so that no other batch
    // is merged with this one (AddRecord merges contiguous batches).
    AddRecord(0x80000000u, (u32)wall_count * 6);

    if(nrecs > 0 && recs[nrecs - 1].first == 0x80000000u)
    {
        wall_rec = nrecs - 1;
        wall_used[WallBuf(wall_cache)] = gx_frame;
    }
}

// Marks (player arrow, things): triangles in map units with the matrix of the walls, built
// every frame into the vertex buffer (after GX_WallsDraw). One vertex is left free before
// and after them, so that AddRecord does not merge them with other batches (those use
// another matrix).
void GX_MarksBegin(void)
{
    if(curpass < 0 || vcount + 2 > GX_MAX_VERTS)
        return;

    GX_NoTexture();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_CULL_NONE);
    vcount++;
    marks_first = vcount;
}

// A thing as a triangle (map units): corners at radius r around x/y at the angle (cosine ca,
// sine sa) and 135 degrees to each side. filled = one triangle (3 vertices, for far zoom
// where it is only a few pixels), otherwise its outline (3 thin rectangles). The edge
// lengths are fixed, so this needs no square root.
void GX_MarkTriangle(float x, float y, float ca, float sa, float r, int filled, int cr, int cg, int cb)
{
    static const float ct[3] = { 1.0f, -0.70710678f, -0.70710678f };    // 0, 225, 135 degrees
    static const float st[3] = { 0.0f, -0.70710678f, 0.70710678f };
    // 1 / edge length (for r = 1): 0-225 and 135-0 are 1.847759, 225-135 is 1.414214
    static const float il[3] = { 0.5411961f, 0.70710678f, 0.5411961f };
    float px[3], py[3];
    gxvtx_t* o;
    int k;

    if(marks_first < 0 || vcount + (filled ? 3 : 18) + 1 > GX_MAX_VERTS)
        return;

    for(k = 0; k < 3; k++)
    {
        px[k] = x + r * (ca * ct[k] - sa * st[k]);
        py[k] = y + r * (sa * ct[k] + ca * st[k]);
    }

    o = &vbuf[vcount];

    if(filled)
    {
        for(k = 0; k < 3; k++)
        {
            o[k].x = px[k];
            o[k].y = py[k];
            o[k].z = 0.0f;
            o[k].u = 0.0f;
            o[k].v = 0.0f;
            o[k].r = (u8)cr;
            o[k].g = (u8)cg;
            o[k].b = (u8)cb;
            o[k].a = 255;
        }

        vcount += 3;
        return;
    }

    for(k = 0; k < 3; k++)
    {
        int j = (k + 1) % 3;
        float f = wall_half * il[k] / r;
        float nx = -(py[j] - py[k]) * f;
        float ny = (px[j] - px[k]) * f;
        gxvtx_t q[4];
        int v;

        q[0].x = px[k] + nx; q[0].y = py[k] + ny;
        q[1].x = px[k] - nx; q[1].y = py[k] - ny;
        q[2].x = px[j] - nx; q[2].y = py[j] - ny;
        q[3].x = px[j] + nx; q[3].y = py[j] + ny;

        for(v = 0; v < 4; v++)
        {
            q[v].z = 0.0f;
            q[v].u = 0.0f;
            q[v].v = 0.0f;
            q[v].r = (u8)cr;
            q[v].g = (u8)cg;
            q[v].b = (u8)cb;
            q[v].a = 255;
        }

        o[0] = q[0];
        o[1] = q[1];
        o[2] = q[2];
        o[3] = q[0];
        o[4] = q[2];
        o[5] = q[3];
        o += 6;
    }

    vcount += 18;
}

void GX_MarksEnd(void)
{
    int n;

    if(marks_first < 0)
        return;

    n = vcount - marks_first;

    if(n > 0)
    {
        AddRecord((u32)marks_first, (u32)n);

        if(nrecs > 0 && recs[nrecs - 1].first == (u32)marks_first)
            marks_rec = nrecs - 1;

        vcount++;
    }

    marks_first = -1;
}

void GX_ScreenRect(void)
{
    gxpass_t* p;

    if(curpass < 0)
        return;

    p = &passes[curpass];

    GX_NoTexture();
    GX_Begin(GX_QUADS);
    GX_Vertex2Raw(0.0f, 0.0f);
    GX_Vertex2Raw(0.0f, p->h);
    GX_Vertex2Raw(p->w, p->h);
    GX_Vertex2Raw(p->w, 0.0f);
    GX_End();
}

// ----------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------

// Last set GPU state: citro3d marks every setter function as
// "changed" and resends the registers, even for identical values.
// With thousands of blocks per frame this costs a lot of CPU time.
static int      st_valid = 0;
static int      st_hastex = -1;
static gxtex_t* st_tex = NULL;
static int      st_ws = -1, st_wt = -1;
static int      st_blend = -1;
static int      st_cull = -1;
static int      st_depth = -1;
static int      st_fog = -1;
static int      st_fogcolor = -1;  // color of the fog stage (valid while the fog is on)
static int      st_light = -1;
static int      st_stage2 = -1;     // second texture combiner stage: 0 = passes the result on, 1 = lit sprites

// cull, depth and fog value of the st_ variables in 2D passes
#define STATE_2D        10

static void SetupRecordState(const gxrec_t* r, const gxpass_t* p)
{
    u32 rf = r->polyflags;
    int hastex = (r->tex != NULL);
    int key;

    if(!st_valid)
    {
        st_hastex = st_blend = st_cull = st_depth = st_fog = st_light = st_stage2 = -1;
        st_tex = NULL;
        st_ws = st_wt = -1;
        st_valid = 1;
    }

    // 0 = no texture, 1 = texture * color, 2 = color, the texture only gives the alpha (glow of walls),
    // 3 = (texture + light) * color (lit sprites, GX_SpriteLight)
    key = !hastex ? 0 : ((r->blend && (rf & POLY_ADDITIVE)) ? 2 : (r->light ? 3 : 1));

    if(st_hastex != key)
    {
        C3D_TexEnv* env = C3D_GetTexEnv(0);

        C3D_TexEnvInit(env);

        // The second stage only passes the result on, except for lit sprites. It is only touched
        // when that changes: C3D_GetTexEnv marks the stage for sending again, and the switches
        // between walls and glow walls happen hundreds of times per frame.
        if((key == 3) != st_stage2)
        {
            C3D_TexEnv* env2 = C3D_GetTexEnv(1);

            C3D_TexEnvInit(env2);

            if(key == 3)
            {
                // stage 2: times the color
                C3D_TexEnvSrc(env2, C3D_RGB, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
                C3D_TexEnvFunc(env2, C3D_RGB, GPU_MODULATE);
            }

            st_stage2 = (key == 3);
        }

        if(key == 3)
        {
            // stage 1: texture + light (the constant color, set below), alpha texture * color
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, 0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_ADD);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
            C3D_AlphaTest(true, GPU_GREATER, 0);
            st_light = -1;
        }
        else if(key == 2)
        {
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PRIMARY_COLOR, 0, 0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_REPLACE);
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
            C3D_AlphaTest(true, GPU_GREATER, 0);
        }
        else if(hastex)
        {
            C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
            C3D_AlphaTest(true, GPU_GREATER, 0);
        }
        else
        {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            C3D_AlphaTest(false, GPU_ALWAYS, 0);
        }

        st_hastex = key;
    }

    if(key == 3 && st_light != r->light)
    {
        u32 l = r->light;

        C3D_TexEnvColor(C3D_GetTexEnv(0), 0xFF000000 | (l << 16) | (l << 8) | l);
        st_light = r->light;
    }

    if(hastex)
    {
        GPU_TEXTURE_WRAP_PARAM ws, wt;

        ws = (r->texflags & GXT_CLAMP_S) ? GPU_CLAMP_TO_EDGE :
            ((r->texflags & GXT_FLIP_S) ? GPU_MIRRORED_REPEAT : GPU_REPEAT);
        wt = (r->texflags & GXT_CLAMP_T) ? GPU_CLAMP_TO_EDGE :
            ((r->texflags & GXT_FLIP_T) ? GPU_MIRRORED_REPEAT : GPU_REPEAT);

        if(st_tex != r->tex || st_ws != (int)ws || st_wt != (int)wt)
        {
            GXTex_SetWrap(r->tex, ws, wt);
            C3D_TexBind(0, GXTex_C3D(r->tex));
            st_tex = r->tex;
            st_ws = (int)ws;
            st_wt = (int)wt;
        }
    }

    // 0 = opaque, 1 = alpha blended, 2 = added to the pixels below
    key = !r->blend ? 0 : ((rf & POLY_ADDITIVE) ? (hastex ? 3 : 2) : 1);

    if(st_blend != key)
    {
        if(key == 3)
        {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                GPU_SRC_ALPHA, GPU_ONE,
                GPU_ZERO, GPU_ONE);
        }
        else if(key == 2)
        {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                GPU_ONE, GPU_ONE,
                GPU_ZERO, GPU_ONE);
        }
        else if(key == 1)
        {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
        }
        else
        {
            C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        }

        st_blend = key;
    }

    if(p->kind == PASS_3D)
    {
        // DS flags: bit 6 = back faces are drawn, bit 7 = front faces are drawn
        int renderback = (rf & (1 << 6)) != 0;
        int renderfront = (rf & (1 << 7)) != 0;

        key = (renderfront && renderback) ? 0 : (renderfront ? 1 : 2);

        if(st_cull != key)
        {
            if(key == 0)
                C3D_CullFace(GPU_CULL_NONE);
            else if(key == 1)
                C3D_CullFace(GPU_CULL_BACK_CCW);
            else
                C3D_CullFace(GPU_CULL_FRONT_CCW);

            st_cull = key;
        }

        key = (rf & POLY_DEPTHTEST_EQUAL) ? 0 :
            ((r->blend && !(rf & POLY_NEW_DEPTH)) ? 1 : 2);

        if(st_depth != key)
        {
            if(key == 0)
                C3D_DepthTest(true, GPU_EQUAL, GPU_WRITE_COLOR);
            else if(key == 1)
                C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_COLOR);
            else
                C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);

            st_depth = key;
        }

        //
        // Fog (see BuildFogTexture): the stage stays on in the whole 3D scene. The added
        // batches without fog (the glow) get a black fog: black adds nothing, so the glow
        // fades into the fog like the surface below it.
        //
        key = (fog_on && fog_tex_ok) ? 1 : 0;

        if(st_fog != key)
        {
            C3D_TexEnv* env = C3D_GetTexEnv(2);

            C3D_TexEnvInit(env);

            if(key)
            {
                // color * alpha of the fog texture + fog color * (1 - alpha)
                C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_TEXTURE1);
                C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
                C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, uloc_fog, fog_tex_scale, 0.0f, 0.0f, 0.0f);
                st_fogcolor = -1;
            }

            st_fog = key;
        }

        if(key)
        {
            int color = (int)((!(rf & POLY_FOG) && (rf & POLY_ADDITIVE)) ? 0 : fog_color);

            if(st_fogcolor != color)
            {
                C3D_TexEnvColor(C3D_GetTexEnv(2), 0xFF000000 | (u32)color);
                st_fogcolor = color;
            }
        }
    }
    else
    {
        if(st_cull != STATE_2D)
        {
            C3D_CullFace(GPU_CULL_NONE);
            st_cull = STATE_2D;
        }

        if(st_depth != STATE_2D)
        {
            C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
            st_depth = STATE_2D;
        }

        if(st_fog != STATE_2D)
        {
            C3D_TexEnvInit(C3D_GetTexEnv(2));   // no fog
            st_fog = STATE_2D;
        }
    }
}

// Batch sorting.
// Opaque 3D batches that follow each other without another kind of batch in
// between are sorted by texture and state, so the texture changes less
// often. Their order does not matter (depth test), all other batches (blended,
// decals with equal depth, 2D) keep their order.

static int      vmerge;     // end of the merged vertices in vbuf
static u16      order[GX_MAX_RECORDS];

#define SORT_HASH 4096

static int IsSortable(const gxrec_t* r)
{
    return !r->blend && !r->defer && !(r->polyflags & POLY_DEPTHTEST_EQUAL);
}

// batches with the same key need the same GPU state
static u64 SortKey(const gxrec_t* r)
{
    u64 state = ((r->polyflags >> 6) & 3) | ((r->polyflags & POLY_FOG) ? 4 : 0);

    return ((u64)(u32)(uintptr_t)r->tex << 24) | ((u64)r->texflags << 8) | state;
}

//
// Groups of equal state for SortRuns: a small hash table (open addressing) from the sort
// key to the group. A stamp marks the entries of the current run, so the table does not
// have to be cleared.
//

static u64  group_key[SORT_HASH];
static s16  group_head[SORT_HASH];      // first and last batch of the group in its list
static s16  group_tail[SORT_HASH];
static u32  group_stamp[SORT_HASH];
static u32  stamp = 0;
static u16  group_order[SORT_HASH];     // the slots of the groups, nearest group first
static s16  next_in_group[GX_MAX_RECORDS];

static u64  rec_key[GX_MAX_RECORDS];    // SortKey of every batch, taken once per frame

//
// The batches of every pass and phase (index pass * 2 + defer), in recording order. Built
// once per frame: before, every pass of both screens searched all batches twice.
//
static u16  bucket_recs[GX_MAX_RECORDS];
static u16  bucket_start[GX_MAX_PASSES * 2 + 1];

static void BuildBuckets(void)
{
    static u16 fill[GX_MAX_PASSES * 2];
    int ri, b, nb = npasses * 2;

    memset(bucket_start, 0, sizeof(u16) * (size_t)(nb + 1));

    for(ri = 0; ri < nrecs; ri++)
    {
        bucket_start[recs[ri].pass * 2 + recs[ri].defer + 1]++;
        rec_key[ri] = SortKey(&recs[ri]);
    }

    for(b = 0; b < nb; b++)
    {
        bucket_start[b + 1] += bucket_start[b];
        fill[b] = bucket_start[b];
    }

    for(ri = 0; ri < nrecs; ri++)
        bucket_recs[fill[recs[ri].pass * 2 + recs[ri].defer]++] = (u16)ri;
}

// The slot of key in the table, or the free slot where it goes
static u32 GroupSlot(u64 key)
{
    u32 h = (u32)((key * 0x9E3779B97F4A7C15ULL) >> 52) & (SORT_HASH - 1);
    int tries;

    for(tries = 0; tries < SORT_HASH; tries++, h = (h + 1) & (SORT_HASH - 1))
    {
        if(group_stamp[h] != stamp || group_key[h] == key)
            break;
    }

    return h;
}

static void SortRuns(int n)
{
    int i = 0;

    while(i < n)
    {
        int j, k;

        if(!IsSortable(&recs[order[i]]))
        {
            i++;
            continue;
        }

        // find the end of this run of sortable batches
        for(j = i; j < n && IsSortable(&recs[order[j]]); j++)
            ;

        if(j - i > 1)
        {
            //
            // The scene is recorded from the back to the front. The groups of equal state are
            // drawn in the order of their latest batch, the nearest group first, and inside a
            // group the latest batch first. The order does not depend on the texture pointer
            // (it changes with every load). Going through the run from the back gives exactly
            // this order: a group starts when its latest batch is met, and its batches come
            // in falling order, so no sort is needed.
            //
            int ngroups = 0;
            int g, pos;

            stamp++;

            for(k = j - 1; k >= i; k--)
            {
                int ri = order[k];
                u32 h = GroupSlot(rec_key[ri]);

                if(group_stamp[h] != stamp)
                {
                    group_stamp[h] = stamp;
                    group_key[h] = rec_key[ri];
                    group_head[h] = -1;
                    group_order[ngroups++] = (u16)h;
                }

                next_in_group[ri] = -1;

                if(group_head[h] < 0)
                    group_head[h] = (s16)ri;
                else
                    next_in_group[group_tail[h]] = (s16)ri;

                group_tail[h] = (s16)ri;
            }

            pos = i;

            for(g = 0; g < ngroups; g++)
            {
                int ri;

                for(ri = group_head[group_order[g]]; ri >= 0; ri = next_in_group[ri])
                    order[pos++] = (u16)ri;
            }
        }

        i = j;
    }
}

// Log lines for problems, at most 30 in total
static void GXDiag(const char* text)
{
    static int count = 0;

    if(count < 30)
    {
        count++;
        I_Log("GX: %s (frame %u)", text, (unsigned)gx_frame);
    }
}

// Stereoscopic 3D: eye = -1 (left), +1 (right), 0 = normal. The 3D scene gets a parallax
// (shifted camera, zero parallax at GX_STEREO_SCREEN). The sky (sky picture, fire, clouds)
// is shifted as a whole by the parallax of a point at infinity, so it lies behind all walls;
// the HUD and the menu stay at screen depth.
#define GX_STEREO_IOD_MAP       1.7f                // eye distance at full slider (map units)
#define GX_STEREO_SCREEN_MAP    28.0f               // distance with zero parallax (map units)
#define GX_STEREO_IOD           (GX_STEREO_IOD_MAP / 1024.0f)
#define GX_STEREO_SCREEN        (GX_STEREO_SCREEN_MAP / 1024.0f)

static float stereo_slider = 0.0f;

// Stereo: the draw calls of the left eye (batch, vertices). The right eye draws exactly the
// same with another matrix, so it replays this list instead of collecting, sorting and
// merging the batches a second time (that took as long as the left eye itself).
typedef struct
{
    u16     rec;
    u8      pass;
    u8      indexed;    // first is in ibuf, not in vbuf
    u32     first;
    u32     count;
} gxdraw_t;

static gxdraw_t     drawlist[GX_MAX_RECORDS];
static int          ndraws;

// Where a point straight ahead at infinity lands for this eye (normalized device coordinates;
// without 3D it is the middle, 0,0). The clip position of the direction (0,0,-1,0) is minus
// the z column of the projection.
static void InfinityParallax(int eye, float* dx, float* dy)
{
    C3D_Mtx proj;
    float w;

    Mtx_PerspStereoTilt(&proj, C3D_AngleFromDegrees(stereo_fovy),
        (float)GX_TOP_W / (float)GX_TOP_H, GX_NEAR, GX_FAR,
        (float)eye * stereo_slider * GX_STEREO_IOD, GX_STEREO_SCREEN, false);

    w = -proj.r[3].z;
    *dx = -proj.r[0].z / w;
    *dy = -proj.r[1].z / w;
}

static void SetPassMatrix(const gxpass_t* p, int eye)
{
    if(eye != 0 && p->kind == PASS_3D)
    {
        C3D_Mtx proj, eyemtx;

        Mtx_PerspStereoTilt(&proj, C3D_AngleFromDegrees(p->fovy),
            (float)GX_TOP_W / (float)GX_TOP_H, GX_NEAR, GX_FAR,
            (float)eye * stereo_slider * GX_STEREO_IOD, GX_STEREO_SCREEN, false);
        Mtx_Multiply(&eyemtx, &proj, &p->view);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &eyemtx);
    }
    else if(eye != 0 && (p->kind == PASS_SKYPLANE || (p->kind == PASS_2D && p->hud == 4)))
    {
        // the sky: shifted by dx, dy in device coordinates (x + dx * w, so that it also
        // works for the perspective of the cloud plane)
        C3D_Mtx skymtx = p->mtx;
        float dx, dy;

        InfinityParallax(eye, &dx, &dy);

        skymtx.r[0].x += dx * skymtx.r[3].x;
        skymtx.r[0].y += dx * skymtx.r[3].y;
        skymtx.r[0].z += dx * skymtx.r[3].z;
        skymtx.r[0].w += dx * skymtx.r[3].w;
        skymtx.r[1].x += dy * skymtx.r[3].x;
        skymtx.r[1].y += dy * skymtx.r[3].y;
        skymtx.r[1].z += dy * skymtx.r[3].z;
        skymtx.r[1].w += dy * skymtx.r[3].w;
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &skymtx);
    }
    else
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &p->mtx);
}

static void Draw(int ri, int pi, u32 first, u32 count, int indexed, int record)
{
    SetupRecordState(&recs[ri], &passes[pi]);

    if(ri == marks_rec)
    {
        // player arrow and things: in map units like the walls (see GX_MarksBegin)
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &wall_mtx);
        C3D_DrawArrays(GPU_TRIANGLES, (int)first, (int)count);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &passes[pi].mtx);
    }
    else if(ri == wall_rec)
    {
        // the map walls: their own buffer and matrix (see GX_WallsDraw)
        C3D_BufInfo* bufinfo = C3D_GetBufInfo();

        BufInfo_Init(bufinfo);
        BufInfo_Add(bufinfo, wall_cache, sizeof(gxvtx_t), 3, 0x210);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &wall_mtx);
        C3D_DrawElements(GPU_TRIANGLES, (int)count, C3D_UNSIGNED_SHORT, wall_index);

        bufinfo = C3D_GetBufInfo();
        BufInfo_Init(bufinfo);
        BufInfo_Add(bufinfo, vbuf, sizeof(gxvtx_t), 3, 0x210);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uloc_proj, &passes[pi].mtx);
    }
    else if(indexed)
        C3D_DrawElements(GPU_TRIANGLES, (int)count, C3D_UNSIGNED_SHORT, &ibuf[first]);
    else
        C3D_DrawArrays(GPU_TRIANGLES, (int)first, (int)count);

    gx_stat_batches++;

    if(record)
    {
        drawlist[ndraws].rec = (u16)ri;
        drawlist[ndraws].pass = (u8)pi;
        drawlist[ndraws].indexed = (u8)indexed;
        drawlist[ndraws].first = first;
        drawlist[ndraws].count = count;
        ndraws++;
    }
}

// The right eye: the draw calls of the left eye again
static void ReplayTarget(C3D_RenderTarget* target, int eye)
{
    int k;
    int lastpass = -1;

    if(!C3D_FrameDrawOn(target))
        GXDiag("C3D_FrameDrawOn failed");

    st_valid = 0;

    for(k = 0; k < ndraws; k++)
    {
        const gxdraw_t* d = &drawlist[k];

        if(d->pass != lastpass)
        {
            SetPassMatrix(&passes[d->pass], eye);
            lastpass = d->pass;
        }

        Draw(d->rec, d->pass, d->first, d->count, d->indexed, 0);
    }
}

// eye: -1 = left (its draw calls are kept for ReplayTarget), 1 = right, 0 = no 3D
static void DrawTarget(C3D_RenderTarget* target, int id, int eye)
{
    int pi, phase, n, k;
    int record = (eye == -1);

    if(!C3D_FrameDrawOn(target))
        GXDiag("C3D_FrameDrawOn failed");

    st_valid = 0;
    ndraws = 0;

    for(pi = 0; pi < npasses; pi++)
    {
        gxpass_t* p = &passes[pi];

        if(p->target != id)
            continue;

        SetPassMatrix(p, eye);

        for(phase = 0; phase < 2; phase++)
        {
            // the batches of this pass and phase (see BuildBuckets)
            int b = pi * 2 + phase;

            n = bucket_start[b + 1] - bucket_start[b];
            memcpy(order, &bucket_recs[bucket_start[b]], sizeof(u16) * (size_t)n);

            if(p->kind == PASS_3D)
                SortRuns(n);

            for(k = 0; k < n; k++)
            {
                gxrec_t* r = &recs[order[k]];

                // sorted batches with the same state become one draw call
                if(p->kind == PASS_3D && IsSortable(r))
                {
                    u64 key = rec_key[order[k]];
                    int e, total = (int)r->count;
                    u32 end = r->first + r->count;     // highest vertex + 1 of the group

                    for(e = k + 1; e < n && IsSortable(&recs[order[e]]) && rec_key[order[e]] == key; e++)
                    {
                        const gxrec_t* m = &recs[order[e]];

                        total += (int)m->count;

                        if(m->first + m->count > end)
                            end = m->first + m->count;
                    }

                    // Usually an index list: 2 bytes per vertex instead of copying the
                    // vertices (24 bytes). Needs all vertices below 65536 (16-bit indices).
                    if(e - k > 1 && end <= 65536 && icount + total <= GX_MAX_INDICES)
                    {
                        int first = icount;
                        int head = order[k];    // the state of the group

                        for(; k < e; k++)
                        {
                            const gxrec_t* m = &recs[order[k]];
                            u32 v;

                            for(v = m->first; v < m->first + m->count; v++)
                                ibuf[icount++] = (u16)v;
                        }

                        k--;
                        Draw(head, pi, (u32)first, (u32)total, 1, record);
                        continue;
                    }

                    // otherwise their vertices are copied behind the used ones (room is
                    // left in the buffer)
                    if(e - k > 1 && vmerge + total <= GX_MAX_VERTS)
                    {
                        int first = vmerge;
                        int head = order[k];    // the state of the group

                        for(; k < e; k++)
                        {
                            const gxrec_t* m = &recs[order[k]];

                            memcpy(&vbuf[vmerge], &vbuf[m->first], m->count * sizeof(gxvtx_t));
                            vmerge += (int)m->count;
                        }

                        k--;
                        Draw(head, pi, (u32)first, (u32)total, 0, record);
                        continue;
                    }
                }

                // all other batches: one draw call each
                Draw(order[k], pi, r->first, r->count, 0, record);
            }
        }
    }
}

static u64 frame_start = 0;     // system tick at the start of the last frame

//
// VSync off: the bottom screen tore (the moving map shows it most). The new picture can be
// copied into the buffer that is still shown, before the vblank has switched the buffers.
// So the bottom screen is only sent again when two of its vblanks have passed since it was
// last sent: the switch of the buffers then surely happened (it is requested when the GPU
// has finished, a few ms after the frame end). Otherwise it keeps its picture for a frame.
//
static u32 bot_vblank = 0;      // vblank counter of the bottom screen when it was last sent
static int bot_sent = 0;

void GX_BeginFrame(void)
{
    gx_frame++;
    vbuf = vbuf_base + (size_t)(gx_frame % GX_NUM_VBUFS) * GX_MAX_VERTS;

    frame_open = 1;
    vcount = 0;
    nrecs = 0;
    wall_rec = -1;
    marks_rec = -1;
    marks_first = -1;
    npasses = 0;
    curpass = -1;
    voverflow = 0;
    quad_n = 0;
    gx_prev_verts = gx_stat_verts;
    gx_prev_batches = gx_stat_batches;
    gx_stat_verts = 0;
    gx_stat_batches = 0;

    cur_poly = POLY_ALPHA(31) | POLY_CULL_NONE;
    UpdateAlpha();
    GX_NoTexture();
    cur_r = cur_g = cur_b = 255;
    cur_light = 0;
    fog_on = 0;
}

// Stereoscopic 3D is active when the 3D slider of the console is up. The right eye target is created at the first use (it needs VRAM, so it
// costs nothing as long as 3D stays off); if that fails, 3D stays off.
static int UpdateStereo(void)
{
    static int lit = 0;         // 3D is enabled in the system (3D LED of the Old 3DS)
    static int failed = 0;      // no memory for the second target: 3D stays off
    float slider = osGet3DSliderState();
    int want = (slider > 0.02f && !failed) ? 1 : 0;      // only the 3D slider decides

    if(want && !tgt_top_r)
    {
        tgt_top_r = C3D_RenderTargetCreate(GX_TOP_H, GX_TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);

        if(tgt_top_r)
            C3D_RenderTargetSetOutput(tgt_top_r, GFX_TOP, GFX_RIGHT, DISPLAY_TRANSFER_FLAGS);
        else
        {
            I_Log("GX: no memory for the second 3D target, 3D stays off");
            failed = 1;
            want = 0;
        }
    }

    // The 3D mode of the screen stays on from the first frame: the green 3D LED of the
    // Old 3DS then shows that the game has 3D, also with the slider down. With the slider
    // at 0 the console shows only the left image, so the right target costs nothing then.
    if(!lit)
    {
        gfxSet3D(true);
        lit = 1;
    }

    stereo_slider = slider;
    return want;
}

// How far each eye is shifted sideways (fixed point map units), 0 when 3D is off. The BSP
// culling of the renderer uses it to keep what only one of the two eyes can see.
int GX_StereoEye(void)
{
    float slider = osGet3DSliderState();

    if(slider <= 0.02f)
        return 0;

    return (int)(slider * (GX_STEREO_IOD_MAP * 0.5f) * 65536.0f) + 1;
}

void GX_EndFrame(void)
{
    unsigned long long tk0, tk1, tk2, tk3, tk4;     // system ticks between the steps, for gx_tk
    C3D_BufInfo* bufinfo;
    int stereo;
    int draw_bot;

    // from here on nothing is recorded any more (see NewPass)
    frame_open = 0;
    curpass = -1;

    gx_stat_verts = vcount;

    if(voverflow)
        I_Log("GX: vertex/batch buffer overflow (%i vertices, %i blocks)", vcount, nrecs);

    tk0 = svcGetSystemTick();
    GSPGPU_FlushDataCache(vbuf, (u32)vcount * sizeof(gxvtx_t));

    if(wall_cache && wall_dirty_hi > wall_dirty_lo)
        GSPGPU_FlushDataCache(&wall_cache[wall_dirty_lo * 4], (u32)(wall_dirty_hi - wall_dirty_lo) * 4 * sizeof(gxvtx_t));
    wall_dirty_lo = wall_dirty_hi = 0;
    tk1 = svcGetSystemTick();

    // bulk texture copies (level load) need the running GX queue
    GXTex_FlushVram();

    // FPS limit (Display menu): the frame starts at the earliest after the time of the
    // chosen rate (4 = no limit). With VSync on (only 30 and 60 can be selected) the
    // vblank wait below adds the rest, so the limit is 10% shorter there.
    if(m_fpslimit < 4)
    {
        static const int limit_fps[4] = { 30, 40, 50, 60 };
        u64 period = SYSCLOCK_ARM11 / (u64)limit_fps[m_fpslimit];
        u64 now = svcGetSystemTick();

        if(m_vsync == 0)
            period -= period / 10;

        if(now < frame_start + period)
            svcSleepThread((s64)(((frame_start + period - now) * 1000000000ULL) / SYSCLOCK_ARM11));
    }

    // VSync (Display menu): on = the frame starts at the vblank (even frame times),
    // off = no waiting (can be faster in heavy scenes, but the picture may tear)
    stereo = UpdateStereo();
    if(!C3D_FrameBegin(m_vsync == 0 ? C3D_FRAME_SYNCDRAW : 0))
        GXDiag("C3D_FrameBegin failed");
    frame_start = svcGetSystemTick();
    // few new textures: copies go into this frame's GX queue
    GXTex_StartVram();
    tk2 = svcGetSystemTick();

    // the vertex buffer of this frame (one of GX_NUM_VBUFS)
    bufinfo = C3D_GetBufInfo();
    BufInfo_Init(bufinfo);
    BufInfo_Add(bufinfo, vbuf, sizeof(gxvtx_t), 3, 0x210);

    C3D_RenderTargetClear(tgt_top, C3D_CLEAR_ALL, clear_color, 0);
    draw_bot = (m_vsync == 0 || !bot_sent || C3D_FrameCounter(1) - bot_vblank >= 2);

    if(draw_bot)
        C3D_RenderTargetClear(tgt_bot, C3D_CLEAR_ALL, 0x000000FF, 0);

    vmerge = vcount;
    ibuf = ibuf_base + (size_t)(gx_frame % GX_NUM_VBUFS) * GX_MAX_INDICES;
    icount = 0;
    BuildBuckets();

    if(stereo)
    {
        C3D_RenderTargetClear(tgt_top_r, C3D_CLEAR_ALL, clear_color, 0);
        DrawTarget(tgt_top, 0, -1);
        ReplayTarget(tgt_top_r, 1);
    }
    else
        DrawTarget(tgt_top, 0, 0);

    if(draw_bot)
        DrawTarget(tgt_bot, 1, 0);

    // the merged vertices and the indices were written after the first flush
    GSPGPU_FlushDataCache(&vbuf[vcount], (u32)(vmerge - vcount) * sizeof(gxvtx_t));
    if(icount)
        GSPGPU_FlushDataCache(ibuf, (u32)icount * sizeof(u16));
    tk3 = svcGetSystemTick();

    C3D_FrameEnd(0);

    if(draw_bot)
    {
        bot_vblank = C3D_FrameCounter(1);
        bot_sent = 1;
    }
    tk4 = svcGetSystemTick();

    gx_tk[0] += (tk1 - tk0);
    gx_tk[1] += (tk2 - tk1);
    gx_tk[2] += (tk3 - tk2);
    gx_tk[3] += (tk4 - tk3);
}

// ----------------------------------------------------------------------
// Init / Shutdown
// ----------------------------------------------------------------------

void GX_Init(void)
{
    C3D_AttrInfo* attr;
    C3D_BufInfo* buf;
    int i;

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4);

    tgt_top = C3D_RenderTargetCreate(GX_TOP_H, GX_TOP_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(tgt_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

    tgt_bot = C3D_RenderTargetCreate(GX_BOT_H, GX_BOT_W, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(tgt_bot, GFX_BOTTOM, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

    vsh_dvlb = DVLB_ParseFile((u32*)gx_shbin, gx_shbin_size);
    shaderProgramInit(&vsh_prog);
    shaderProgramSetVsh(&vsh_prog, &vsh_dvlb->DVLE[0]);
    C3D_BindProgram(&vsh_prog);

    uloc_proj = shaderInstanceGetUniformLocation(vsh_prog.vertexShader, "projection");
    uloc_fog = shaderInstanceGetUniformLocation(vsh_prog.vertexShader, "fogparam");

    attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);

    vbuf_base = (gxvtx_t*)linearAlloc(sizeof(gxvtx_t) * GX_MAX_VERTS * GX_NUM_VBUFS);
    vbuf = vbuf_base;

    if(!vbuf_base)
        I_Error("GX_Init: no linear memory for vertex buffer");

    ibuf_base = (u16*)linearAlloc(sizeof(u16) * GX_MAX_INDICES * GX_NUM_VBUFS);

    if(!ibuf_base)
        I_Error("GX_Init: no linear memory for index buffer");

    wall_bufs = (gxvtx_t*)linearAlloc(sizeof(gxvtx_t) * GX_MAX_MAPWALLS * 4 * 2);
    wall_index = (u16*)linearAlloc(sizeof(u16) * GX_MAX_MAPWALLS * 6);

    if(!wall_bufs || !wall_index)
        I_Error("GX_Init: no linear memory for the map walls");

    for(i = 0; i < GX_MAX_MAPWALLS; i++)
    {
        u16 v = (u16)(i * 4);

        wall_index[i * 6 + 0] = v;
        wall_index[i * 6 + 1] = (u16)(v + 1);
        wall_index[i * 6 + 2] = (u16)(v + 2);
        wall_index[i * 6 + 3] = v;
        wall_index[i * 6 + 4] = (u16)(v + 2);
        wall_index[i * 6 + 5] = (u16)(v + 3);
    }

    GSPGPU_FlushDataCache(wall_index, sizeof(u16) * GX_MAX_MAPWALLS * 6);
    wall_used[0] = wall_used[1] = 0;

    buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, vbuf, sizeof(gxvtx_t), 3, 0x210);

    C3D_CullFace(GPU_CULL_NONE);

    GXTex_Init();
}

//
// GX_CaptureTop
//
// The picture of the last frame (the left eye) as 400 x 240 pixels, 0x00RRGGBB.
//
// The screen buffer itself is not read: the display transfers of citro3d happen at
// the vblank and, without VSync, can lag behind or be skipped, so the buffer may still
// hold an older frame. Instead the render target of the last frame is copied into an own
// buffer with a synchronous display transfer. It is queued behind the drawing of the frame
// and returns when the copy is done. The buffer has the same layout as the screen:
// 240 x 400 pixels, BGR8, column by column; the pixel (x, y) of the picture (y from the
// top) is at ((x * 240) + (239 - y)) * 3.
//
int GX_CaptureTop(uint32* rgb)
{
    u32 dim;
    u8* fb;
    int x, y;
    size_t size = (size_t)GX_TOP_W * GX_TOP_H * 3;

    if(!rgb || !tgt_top)
        return 0;

    fb = (u8*)linearAlloc(size);

    if(!fb)
        return 0;

    dim = GX_BUFFER_DIM(GX_TOP_H, GX_TOP_W);

    C3D_SyncDisplayTransfer((u32*)tgt_top->frameBuf.colorBuf, dim, (u32*)fb, dim, DISPLAY_TRANSFER_FLAGS);
    GSPGPU_InvalidateDataCache(fb, (u32)size);

    for(x = 0; x < GX_TOP_W; x++)
    {
        const u8* col = fb + ((size_t)x * GX_TOP_H * 3);

        for(y = 0; y < GX_TOP_H; y++)
        {
            const u8* p = col + ((size_t)(GX_TOP_H - 1 - y) * 3);

            rgb[(y * GX_TOP_W) + x] = ((uint32)p[2] << 16) | ((uint32)p[1] << 8) | (uint32)p[0];
        }
    }

    linearFree(fb);
    return 1;
}

void GX_Shutdown(void)
{
    GXTex_Shutdown();

    if(tgt_top_r)
    {
        C3D_RenderTargetDelete(tgt_top_r);
        tgt_top_r = NULL;
    }

    if(vbuf_base)
    {
        linearFree(vbuf_base);
        vbuf_base = NULL;
        vbuf = NULL;
    }

    if(ibuf_base)
    {
        linearFree(ibuf_base);
        ibuf_base = NULL;
        ibuf = NULL;
    }

    if(wall_bufs)
    {
        linearFree(wall_bufs);
        wall_bufs = NULL;
        wall_cache = wall_build = NULL;
    }

    if(wall_index)
    {
        linearFree(wall_index);
        wall_index = NULL;
    }

    shaderProgramFree(&vsh_prog);

    if(vsh_dvlb)
    {
        DVLB_Free(vsh_dvlb);
        vsh_dvlb = NULL;
    }

    C3D_Fini();
}
