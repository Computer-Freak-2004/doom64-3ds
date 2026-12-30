#ifndef __GX_H__
#define __GX_H__

//
// GX: thin immediate-mode layer on citro3d (PICA200). It replaces the direct DS
// GPU register accesses (GFX_VERTEX16 etc.) of the original engine. Vertices are
// collected, bundled by state and drawn as triangle lists. Transparent polygons
// (alpha < 31) are drawn after all opaque ones, in order, as on the DS.
//

#include "doomtype.h"
#include "m_fixed.h"

// ----------------------------------------------------------------------
// Screen geometry
// ----------------------------------------------------------------------
#define GX_TOP_W        400
#define GX_TOP_H        240
#define GX_BOT_W        320
#define GX_BOT_H        240

// 2D is drawn 1:1 in screen pixels (see the GX_Begin2D... functions below): either from
// the top left of the screen, or in a 256x192 area (the size of the DS screen, which the
// HUD, menu and image positions of the engine use) that is centered or at the bottom.

// ----------------------------------------------------------------------
// Textures (gx_tex.c)
// ----------------------------------------------------------------------
typedef struct gxtex_s gxtex_t;

// Key classes for the texture cache
enum
{
    GXK_WORLD   = 1,
    GXK_SPRITE  = 2,
    GXK_IMAGE   = 3,
    GXK_FONT    = 4,
    GXK_MISC    = 5
};

#define GX_KEY(kind, id, pal)   (((uint32)(kind) << 28) | (((uint32)(id) & 0xFFFFF) << 8) | ((uint32)(pal) & 0xFF))

// How is palette index 0 treated?
#define GXT_TRANS0_NEVER    0
#define GXT_TRANS0_ALWAYS   1
#define GXT_TRANS0_IFBLACK  2   // transparent only if palette color 0 == 0

void        GXTex_Init(void);
void        GXTex_Shutdown(void);
gxtex_t*    GXTex_Find(uint32 key);

// 4 bits per pixel (DS: GL_RGB16), 16 colors. w/h = texture size (power of two),
// srch = rows that are actually present in data (rest = index 0)
gxtex_t*    GXTex_Create4(uint32 key, int w, int h, const byte* data, int srch,
                          const uint16* pal16, int trans0);

// 8 bits per pixel (DS: GL_RGB256), 256 colors. w/h = texture size (power of two);
// srcw/srch/srcpitch describe the actual image section.
gxtex_t*    GXTex_Create8(uint32 key, int w, int h, const byte* data,
                          int srcw, int srch, int srcpitch,
                          const uint16* pal256, int trans0);

// Replace the contents of an existing 8-bit texture (fire sky, automap)
void        GXTex_Update8(gxtex_t* tex, const byte* data, int srcw, int srch,
                          int srcpitch, const uint16* pal256, int trans0);

int         GXTex_VramKB(void);        // texture data in VRAM, for the dev stats
int         GXTex_VramFreeKB(void);    // VRAM that is still free
void        GXTex_ReleaseLevel(void);  // frees world and sprite textures (new level)
extern int  gxtex_gen;                 // changes when a texture is freed

// Directly from 32-bit RGBA (R in bits 0-7). For automap and loading screen.
gxtex_t*    GXTex_CreateRGBA(uint32 key, int w, int h);
void        GXTex_UpdateRGBA(gxtex_t* tex, const uint32* rgba, int srcw, int srch);

unsigned    GXTex_UsedBytes(void);
unsigned    GXTex_Budget(void);
int         GXTex_Width(const gxtex_t* tex);
int         GXTex_Height(const gxtex_t* tex);

// ----------------------------------------------------------------------
// Rendering (gx.c)
// ----------------------------------------------------------------------
enum
{
    GX_TRIANGLES = 0,
    GX_TRISTRIP,
    GX_QUADS
};

// Texture flags for GX_Texture
#define GXT_FLIP_S      0x1     // repeat mirrored
#define GXT_FLIP_T      0x2
#define GXT_CLAMP_S     0x8     // do not repeat
#define GXT_CLAMP_T     0x10

void        GX_Init(void);
void        GX_Shutdown(void);
int         GX_StereoEye(void);     // sideways shift of each eye (fixed point), 0 = 3D off

void        GX_BeginFrame(void);
void        GX_EndFrame(void);

// Background color (DS format: bits 0-14 = BGR555). Must be set before the first
// draw operation of the frame.
void        GX_SetClearColor(rcolor color);
void        GX_SetClearColor24(rcolor color);   // RGB24 (sky colors)

// Fog (DS parameters: color and start offset from sky->fognear)
void        GX_SetFog(rcolor color, int nearparam);
void        GX_SetFogOff(void);

// 3D pass (top screen). Camera in Doom coordinates.
void        GX_Begin3D(fixed_t x, fixed_t y, fixed_t z, unsigned yaw, unsigned pitch);
void        GX_SetFov(float fovy_degrees);
float       GX_GpuMs(void);         // GPU draw time of the last frame (ms)
void        GX_BeginSkyPlane(float fovy_degrees);   // perspective without camera (clouds)

// Copy of the last image of the top screen (400x240, 0x00RRGGBB per pixel, upright); 1 = ok
int         GX_CaptureTop(uint32* rgb);

// 2D passes. Later calls are drawn over earlier ones.
void        GX_Begin2DTopLeft(void);    // top: 1:1, origin at the top left of the screen edge
void        GX_Begin2DSky(void);        // top: like GX_Begin2DTopLeft, but behind the walls in 3D
void        GX_Begin2DCenter(void);     // top: 256x192 unscaled, centered
void        GX_Begin2DHud(void);        // top: 256x192 unscaled, bottom center
void        GX_BeginBottom(void);       // bottom screen: native 320x240

// State
void        GX_PolyFormat(uint32 flags);
void        GX_Texture(gxtex_t* tex, int texflags);
void        GX_NoTexture(void);

// Vertex input
void        GX_Begin(int prim);
void        GX_Alpha8(int a);                       // alpha 0..255, after GX_PolyFormat (POLY_ALPHA 1..30)
void        GX_Color15(rcolor c);                   // BGR555 (alpha comes from POLY_ALPHA)
void        GX_Color24(rcolor c);   // RGB24: 8 bits per channel
void        GX_ColorRGB(int r, int g, int b);       // 0..255
void        GX_SpriteLight(int level);              // 0..255 added to the texture before the color, 0 = off
void        GX_TexCoord(float u, float v);          // in Texeln
// World coordinates as in the map: x = east, y = north, z = up.
void        GX_Vertex3x(fixed_t x, fixed_t y, fixed_t z);       // Fixed 16.16
void        GX_Vertex3f(float x, float y, float z);             // map points (whole units)
void        GX_Vertex2(float x, float y);                       // virtual 256x192
void        GX_Vertex2Raw(float x, float y);                    // target pixels
void        GX_End(void);

// Keeping finished geometry: GX_LastBatch returns the vertices of the last
// GX_Begin/GX_End block (valid until the end of the frame), GX_DrawCached draws
// vertices that were copied from there earlier (GX_VertexSize bytes each).
int         GX_LastBatch(const void** verts);
int         GX_VertexSize(void);
void        GX_DrawCached(const void* verts, int count);

// Map walls of the bottom screen in map units: built once (GX_WallsBegin returns 0 while
// the free buffer may still be in use, then try again later), turned, moved and scaled
// by the GPU every frame (GX_WallsDraw with screen x = m[0]x + m[1]y + m[2],
// y = m[3]x + m[4]y + m[5], after GX_BeginBottom)
int         GX_WallsBegin(float scale);
int         GX_WallAdd(float x0, float y0, float x1, float y1, int r, int g, int b);
// newly seen walls and new colors without a rebuild (n from GX_WallAdd/GX_WallAppend)
int         GX_WallAppend(float x0, float y0, float x1, float y1, int r, int g, int b);
void        GX_WallColor(int n, int r, int g, int b);
void        GX_WallsEnd(void);
void        GX_WallsClear(void);
void        GX_WallsDraw(const float* m);
// Player arrow and things: triangles in map units with the matrix of GX_WallsDraw (every frame,
// after it)
void        GX_MarksBegin(void);
void        GX_MarkTriangle(float x, float y, float ca, float sa, float r, int filled, int cr, int cg, int cb);
void        GX_MarksEnd(void);

// Full-screen rectangle (target pixels of the current screen) in current color/alpha
void        GX_ScreenRect(void);

// Statistics
extern int  gx_stat_verts;
extern int  gx_stat_batches;
extern int  gx_prev_verts;
extern int  gx_prev_batches;
extern unsigned long long gx_tk[4];

#endif // __GX_H__
