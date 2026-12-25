#ifndef __R_LOCAL__
#define __R_LOCAL__

#include "doomdata.h"
#include "t_bsp.h"
#include "tables.h"
#include "p_pspr.h"
#include "d_player.h"
#include "w_wad.h"

#define CLIPSPACE       160
#define CLIP_NEAR_Z     (8*FRACUNIT)

extern fixed_t      viewx;
extern fixed_t      viewy;
extern fixed_t      viewz;
extern angle_t      viewangle;
extern angle_t      viewpitch;
extern fixed_t      quakeviewx;
extern fixed_t      quakeviewy;
extern angle_t      viewangleoffset;
extern fixed_t      viewsin[2];
extern fixed_t      viewcos[2];
extern int          frametic;
extern byte         occludeBuffer[2][SCREENWIDTH];
extern uint32_t     occludeMask[2][SCREENWIDTH];
extern fixed_t      r_stereo_eye;       // stereoscopic 3D: sideways shift of each eye, 0 = off

extern int          numvertexes;
extern vertex_t     *vertexes;
extern int          numsegs;
extern seg_t        *segs;
extern int          numsectors;
extern sector_t     *sectors;
extern int          numsubsectors;
extern subsector_t  *subsectors;
extern int          numnodes;
extern node_t       *nodes;
extern int          numleafs;
extern leaf_t       *leafs;
extern int          numsides;
extern side_t       *sides;
extern int          numlines;
extern line_t       *lines;
extern light_t      *lights;
extern int          numlights;
extern macroinfo_t  macros;

//
// R_MAIN
//

extern spritedef_t	*spriteinfo;
extern short        *spritewidth;
extern short        *spriteheight;
extern short        *spriteoffset;
extern short        *spritetopoffset;
extern byte         *spritetiles;
extern short        **spritetilelist;

subsector_t*    R_PointInSubsector(fixed_t x, fixed_t y);
angle_t         R_PointToAngle2(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2);
angle_t         _R_PointToAngle(fixed_t x, fixed_t y);
angle_t         R_PointToPitch(fixed_t z1, fixed_t z2, fixed_t dist);
int PUREFUNC    R_PointOnSide(fixed_t x, fixed_t y, node_t* node);
void            R_Init(void);
void            R_DrawFrame(void);

// Floor/ceiling vertex cache (r_draw.c)
void            R_FlatCacheReset(void);
extern int      r_cache_kb;                 // memory used by the cache (dev stats)

//
// R_DATA
//


extern int          t_start;
extern int          t_end;
extern int          numtextures;
extern int          swx_start;
extern int          s_start;
extern int          s_end;
extern int          numgfxsprites;
extern int          g_start;
extern int          g_end;
extern int          numgfximgs;
extern const uint16** gfx_imgpal;

void            R_PrecacheLevel(void);
const uint16*   R_CachePalette(const char* name);
int             R_PadTextureDims(int n);
void            R_LoadTexture(dtexture texture, dboolean flip_s, dboolean flip_t, dboolean masked);
void            R_SetTextureFrame(int texture, int frame, dboolean palette);
dboolean        R_LoadSprite(int sprite, int frame, int rotation, int palindex, int *x, int *y, int *w, int *h);
void            R_InitData(void);
byte*           R_CopyPic(byte* pic, int x, int y, int rows, int colsize,
                          int copysize, int mainwidth);

//
// R_BSP
//
#define MAXSUBSECTORS   1024
#define MAXSPRITES      128

extern subsector_t  *ssectlist[MAXSUBSECTORS];
extern subsector_t  **nextssect;
extern mobj_t       *visspritelist[MAXSPRITES];
extern mobj_t       **vissprite;
extern sector_t     *frontsector;

void            R_RenderBSPNode(int bspnum);
void            R_RenderBSPNodeNoClip(int bspnum);

//
// R_DRAW
//
// Needed to store the number of the dummy sky flat.
// Used for rendering, as well as tracking projectiles etc.
//
extern dboolean     skyvisible;
extern int          skyflatnum;
extern skydef_t*    sky;
extern int          skypicnum;
extern int          skybackdropnum;
extern dboolean     skyfadeback;
extern fixed_t      scrollfrac;
extern int          thunderCounter;

void            R_DrawScene(void);
void            R_DrawSky(void);
void            R_UpdateSectorLights(void);
void            R_DrawPSprite(pspdef_t *psp, sector_t* sector, player_t *player);
void            R_SlamBackground(const char* name, int x, int y, rcolor color);
void            R_DrawCastSprite(state_t* state, int rotation, int palette, rcolor color, int alpha, int x, int y);

//
// R_COLORS
//
enum
{
    LIGHT_FLOOR,
    LIGHT_CEILING,
    LIGHT_THING,
    LIGHT_UPRWALL,
    LIGHT_LWRWALL
};

void            R_RefreshBrightness(void);

// 60 fps in-between frames (r_interp.c)
extern fixed_t  r_frac;
extern int      r_interp_on;
extern fixed_t  r_clipscale;
extern int      r_newtic;
void            R_InterpSnapshot(void);
void            R_InterpBegin(void);
void            R_InterpEnd(void);
void            R_SetLightFactor(float lightfactor);

#endif