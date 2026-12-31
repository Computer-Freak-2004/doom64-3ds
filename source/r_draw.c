#include <math.h>
#include "m_fixed.h"
#include "tables.h"
#include "r_local.h"
#include "z_zone.h"
#include "p_local.h"
#include "p_spec.h"
#include "w_wad.h"
#include "s_sound.h"
#include "sounds.h"

#define FIRESKYSIZE 64

// Strength of the glow of the light effects in percent (R_DrawGlowPlane for floors and ceilings,
// the end of R_DrawLine for walls): the light color of the surface * light level (0..48 of 255)
// * GLOW_PERCENT / 100 is added to the pixels. 100 is what the original does. Switches and
// sprites add the light level to their color instead.
#define GLOW_PERCENT    100

// How the glow is laid over the surface: 1 = same depth (POLY_DEPTHTEST_EQUAL), 0 = moved
// GLOW_OFFSET toward the viewer, normal depth test without writing depth.
#define GLOW_EQUAL      0
#define GLOW_OFFSET     (FRACUNIT / 16)  // fixed point; from FRACUNIT / 64 on the glow goes missing or shows errors on real hardware

#if GLOW_EQUAL
#define GLOW_DEPTH      POLY_DEPTHTEST_EQUAL
#else
#define GLOW_DEPTH      0
#endif

dboolean        skyvisible = false;
int             skypicnum = -1;
int             skybackdropnum = -1;
int             skyflatnum = -1;
skydef_t*       sky;
int             thunderCounter = 0;
int             lightningCounter = 0;
int             thundertic = 1;
dboolean        skyfadeback = false;
fixed_t         scrollfrac;

static int      cloud_offsetx = 0;
static int      cloud_offsety = 0;

extern int m_reduceflash;   // Display menu (m_main.c)

static int spr_polyid = 0;
static subsector_t* spr_prevssect = NULL;

//
// Reduced flashing (Display menu)
// The light level of a sector (flickering, strobing, pulsing lights) is drawn as a glow and
// added to switches and sprites. With "Flashing: Reduced" a sector with a light that switches
// hard between bright and dark (broken lights, strobes, fire flicker, also when combined with
// another sector) is drawn with a slow, soft pulse instead: from dark up to its brightest
// level and back, once every FLASH_PERIOD tics. Only the very bright strobes (127, e.g. in
// level 5) are limited to FLASH_MAX, the others reach the same brightness as in the original. Lights that already
// change smoothly (glowing and running lights) are drawn as they are. The kind of light is taken
// from the sector's light thinker. Only the drawing changes; the game logic is not touched.
//

#define FLASH_PERIOD    90      // length of one pulse in tics (3 seconds)
#define FLASH_MAX       44      // brightest level of a pulse (35% of the 127 strobes)

typedef struct
{
    byte    level;      // drawn light level
    byte    peak;       // brightest level while blinking
    byte    tic;        // position in the pulse (0 = not pulsing)
    byte    hard;       // the sector has a light that switches hard (this tic)
} flashlight_t;

static flashlight_t*    flash_lights = NULL;    // one per sector
static sector_t*        flash_sectors = NULL;   // the sectors they belong to
static int              flash_numsectors = 0;

static int R_ClampLight(int level)
{
    return MIN(MAX(level, 0), 255);
}

// Light thinkers that switch between bright and dark from one tic to the next
static dboolean R_IsHardLight(actionf_p1 func)
{
    return func == (actionf_p1)T_LightFlash ||
        func == (actionf_p1)T_StrobeFlash ||
        func == (actionf_p1)T_FireFlicker;
}

// The sector of a light thinker that switches hard, or NULL
static sector_t* R_HardLightSector(thinker_t* thinker)
{
    actionf_p1 func = thinker->function.acp1;

    // a combined light copies another sector's light, so it counts like the thinker it copies
    if(func == (actionf_p1)T_Combine)
        return R_IsHardLight(((combine_t*)thinker)->func) ? ((combine_t*)thinker)->sector : NULL;

    if(func == (actionf_p1)T_LightFlash)
        return ((lightflash_t*)thinker)->sector;

    if(func == (actionf_p1)T_StrobeFlash)
        return ((strobe_t*)thinker)->sector;

    if(func == (actionf_p1)T_FireFlicker)
        return ((fireflicker_t*)thinker)->sector;

    return NULL;
}

// Marks the sectors that have a hard switching light right now (thinkers come and go:
// lights switched on by a trigger, specials removed by the game)
static void R_MarkHardLights(void)
{
    int i;
    thinker_t* thinker;
    sector_t* sector;

    for(i = 0; i < numsectors; i++)
        flash_lights[i].hard = 0;

    for(thinker = thinkercap.next; thinker != &thinkercap; thinker = thinker->next)
    {
        sector = R_HardLightSector(thinker);

        if(sector)
            flash_lights[sector - sectors].hard = 1;
    }
}

// Once per tic: works out the drawn light level of every sector
void R_UpdateSectorLights(void)
{
    int i;

    if(!m_reduceflash || !sectors || numsectors <= 0)
        return;

    // new level (or the option was just switched on): start at the real levels
    if(flash_sectors != sectors || flash_numsectors != numsectors || !flash_lights)
    {
        free(flash_lights);
        flash_lights = (flashlight_t*)calloc((size_t)numsectors, sizeof(flashlight_t));

        if(!flash_lights)
            return;

        for(i = 0; i < numsectors; i++)
            flash_lights[i].level = (byte)R_ClampLight(sectors[i].lightlevel);

        flash_sectors = sectors;
        flash_numsectors = numsectors;
        return;
    }

    R_MarkHardLights();

    for(i = 0; i < numsectors; i++)
    {
        flashlight_t* light = &flash_lights[i];
        int real = R_ClampLight(sectors[i].lightlevel);
        int pulse;

        // a sector without a hard switching light is drawn as it is
        if(!light->tic)
        {
            if(!light->hard)
            {
                light->level = (byte)real;
                continue;
            }

            light->peak = 0;
        }

        light->peak = (byte)MAX(light->peak, real);

        // 0..256, soft at both ends (0 at the start and end of the pulse)
        pulse = (int)((1.0f - cosf((float)light->tic * (6.2831853f / FLASH_PERIOD))) * 128.0f);
        light->level = (byte)(MIN(light->peak, FLASH_MAX) * pulse / 256);

        // end of a pulse: another one while the light still switches hard
        if(++light->tic >= FLASH_PERIOD)
            light->tic = light->hard ? 1 : 0;
    }
}

// The light level of a sector as it is drawn
static int R_SectorLight(const sector_t* sector)
{
    if(m_reduceflash && flash_lights && flash_sectors == sectors && flash_numsectors == numsectors)
        return flash_lights[sector - sectors].level;

    return sector->lightlevel;
}

//
// The glow passes are collected while the scene is built and drawn together afterwards
// (R_FlushGlow). Drawn in between they split the runs of wall blocks that belong together,
// which showed missing walls on the real hardware.
//

#define GLOW_MAXWALLS   4096
#define GLOW_MAXPLANES  2048

typedef struct
{
    dtexture    texture;
    int         mirror_h, mirror_v, drawmid;
    fixed_t     x1, y1, x2, y2, z1, z2;
    float       u1, u2, v1, v2;
    int         r1, g1, b1, r2, g2, b2;
} glowwall_t;

typedef struct
{
    subsector_t*    ss;
    fixed_t         height;
    uint32          cull;
    int             r, g, b;
} glowplane_t;

static glowwall_t   glowwalls[GLOW_MAXWALLS];
static uint16       glowsort[GLOW_MAXWALLS];
static int          numglowwalls = 0;
static glowplane_t  glowplanes[GLOW_MAXPLANES];
static int          numglowplanes = 0;

//
// R_DrawSwitch
//

static void R_DrawSwitch(seg_t* seg, dtexture texture, fixed_t top, fixed_t bottom)
{
    fixed_t cenx;
    fixed_t ceny;
    fixed_t f1;
    fixed_t f2;
    fixed_t s1;
    fixed_t s2;
    light_t* light;
    fixed_t x1;
    fixed_t x2;
    fixed_t y1;
    fixed_t y2;
    fixed_t z1;
    fixed_t z2;
    int r;
    int g;
    int b;

    // 1 is BLANK (see the middle texture in R_DrawSeg): fully transparent, but drawn here
    // as a black square (doors in MAP36 have switch flags with BLANK as plate)
    if(texture <= 1)
        return;

    I_CheckGFX();

    light = &lights[frontsector->colors[LIGHT_THING]];

    r = light->active_r;
    g = light->active_g;
    b = light->active_b;

    //
    // Switches get no glow of their own (walls and flats do, see R_DrawLine and
    // R_DrawGlowPlane): like on the DS, the light level is added to their color.
    //
    if(R_SectorLight(frontsector))
    {
        r = MIN(r + R_SectorLight(frontsector), 255);
        g = MIN(g + R_SectorLight(frontsector), 255);
        b = MIN(b + R_SectorLight(frontsector), 255);
    }

    if(nolights)
        GX_ColorRGB(255, 255, 255);
    else
        GX_ColorRGB(r, g, b);

    cenx    = (seg->linedef->v1->x + seg->linedef->v2->x) >> 1;
    ceny    = (seg->linedef->v1->y + seg->linedef->v2->y) >> 1;
    // the switch is drawn 1 unit in front of the wall, so it does not flicker with it (the N64
    // uses 2, which shows as a small gap up close at the 3DS resolution)
    f1      = FixedMul(FRACUNIT, dcos(seg->angle + ANG90));
    f2      = FixedMul(FRACUNIT, dsin(seg->angle + ANG90));
    s1      = FixedMul(16*FRACUNIT, dcos(seg->angle));
    s2      = FixedMul(16*FRACUNIT, dsin(seg->angle));
    x1      = (cenx - s1) - f1;
    x2      = (cenx + s1) - f1;
    y1      = (ceny - s2) - f2;
    y2      = (ceny + s2) - f2;
    z1      = top;
    z2      = bottom;

    R_LoadTexture(texture, false, false, false);

    GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_BACK | POLY_MODULATION | POLY_FOG);
    GX_Begin(GX_TRISTRIP);
    GX_TexCoord(0, 0);
    GX_Vertex3x(x2, y2, z1);
    GX_TexCoord(32, 0);
    GX_Vertex3x(x1, y1, z1);
    GX_TexCoord(0, 32);
    GX_Vertex3x(x2, y2, z2);
    GX_TexCoord(32, 32);
    GX_Vertex3x(x1, y1, z2);
    GX_End();
}

#if !GLOW_EQUAL
// Moves the glow of a wall GLOW_OFFSET toward the viewer (the front is right of v1 -> v2)
static void R_GlowWallOffset(const side_t* side, fixed_t* x1, fixed_t* y1, fixed_t* x2, fixed_t* y2)
{
    float dx = (float)(side->v2->x - side->v1->x);
    float dy = (float)(side->v2->y - side->v1->y);
    float len = sqrtf(dx * dx + dy * dy);
    fixed_t ox, oy;

    if(len <= 0)
        return;

    ox = (fixed_t)(dy / len * GLOW_OFFSET);
    oy = (fixed_t)(-dx / len * GLOW_OFFSET);

    *x1 += ox;
    *x2 += ox;
    *y1 += oy;
    *y2 += oy;
}
#endif

//
// R_DrawLine
//

//
// The colors of a blended wall part: the light colors scaled by the share of the wall
// height, c * side / height. Before, every channel took a FixedDiv (a slow VFP division
// on the ARM11): now two divisions for the six channels. Same result as
// F2INT(FixedMul(FixedDiv(INT2F(c), height), side)) up to rounding in the last step.
//
static void R_BlendColors(const light_t* l1, const light_t* l2, fixed_t height,
                          fixed_t side1, fixed_t side2,
                          int* r1, int* g1, int* b1, int* r2, int* g2, int* b2)
{
    float f1, f2;

    if(height <= 0)
    {
        *r1 = *g1 = *b1 = *r2 = *g2 = *b2 = 0;
        return;
    }

    f1 = (float)side1 / (float)height;
    f2 = (float)side2 / (float)height;

    *r1 = (int)((float)l1->active_r * f1);
    *g1 = (int)((float)l1->active_g * f1);
    *b1 = (int)((float)l1->active_b * f1);
    *r2 = (int)((float)l2->active_r * f2);
    *g2 = (int)((float)l2->active_g * f2);
    *b2 = (int)((float)l2->active_b * f2);
}

static void R_DrawLine(seg_t* seg, fixed_t top, fixed_t bottom,
                       dtexture texture, light_t* l1, light_t* l2,
                       fixed_t u1, fixed_t u2, fixed_t v1, fixed_t v2)
{
    fixed_t x1, x2;
    fixed_t y1, y2;
    fixed_t z1, z2;
    int r1, r2;
    int g1, g2;
    int b1, b2;
    int level;
    line_t* line;
    side_t* side;

    I_CheckGFX();

    r1 = l1->active_r;
    g1 = l1->active_g;
    b1 = l1->active_b;
    r2 = l2->active_r;
    g2 = l2->active_g;
    b2 = l2->active_b;

    line = seg->linedef;
    side = seg->sidedef;

    // The light effects of the sector are drawn as a glow on top (below)
    level = R_SectorLight(frontsector) * GLOW_PERCENT / 100;

    if(level > 255)
        level = 255;

    if(line->flags & ML_TWOSIDED)
    {
        int height = 0;
        int sideheight1 = 0;
        int sideheight2 = 0;

        height = frontsector->ceilingheight - frontsector->floorheight;

        if(bottom != frontsector->floorheight)
        {
            if(!(line->flags & ML_BLENDFULLTOP))
            {
                sideheight1 = seg->backsector->ceilingheight - seg->frontsector->floorheight;
                sideheight2 = seg->frontsector->ceilingheight - seg->backsector->ceilingheight;

                //
                // math for RGB values is done in fixed point first
                //
                if(!nolights)
                {
                    R_BlendColors(l1, l2, height, sideheight1, sideheight2, &r1, &g1, &b1, &r2, &g2, &b2);

                    r2 = MIN(r1+r2, 255);
                    g2 = MIN(g1+g2, 255);
                    b2 = MIN(b1+b2, 255);
                    r1 = l1->active_r;
                    g1 = l1->active_g;
                    b1 = l1->active_b;
                }
            }

            if(line->flags & ML_INVERSEBLEND)
            {
                r1 = l2->active_r;
                g1 = l2->active_g;
                b1 = l2->active_b;
                r2 = l1->active_r;
                g2 = l1->active_g;
                b2 = l1->active_b;
            }
        }
        else if(top != frontsector->ceilingheight && !(line->flags & ML_BLENDFULLBOTTOM))
        {
            sideheight1 = seg->backsector->floorheight - seg->frontsector->floorheight;
            sideheight2 = seg->frontsector->ceilingheight - seg->backsector->floorheight;

            //
            // math for RGB values is done in fixed point first
            //
            if(!nolights)
            {
                R_BlendColors(l1, l2, height, sideheight1, sideheight2, &r1, &g1, &b1, &r2, &g2, &b2);

                r1 = MIN(r1+r2, 255);
                g1 = MIN(g1+g2, 255);
                b1 = MIN(b1+b2, 255);
                r2 = l2->active_r;
                g2 = l2->active_g;
                b2 = l2->active_b;
            }
        }
    }

    x1 = side->v1->x;
    x2 = side->v2->x;
    y1 = side->v1->y;
    y2 = side->v2->y;
    z1 = top;
    z2 = bottom;

    R_LoadTexture(texture,
        (line->flags & ML_HMIRROR),
        (line->flags & ML_VMIRROR),
        (line->flags & ML_DRAWMIDTEXTURE));

    if(nolights)
        r1 = r2 = g1 = g2 = b1 = b2 = 255;

    GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_BACK | POLY_MODULATION | POLY_FOG);
    GX_Begin(GX_TRISTRIP);
    GX_ColorRGB(r1, g1, b1);
    GX_TexCoord((float)F2INT(u1), (float)F2INT(v1));
    GX_Vertex3x(x2, y2, z1);
    GX_TexCoord((float)F2INT(u2), (float)F2INT(v1));
    GX_Vertex3x(x1, y1, z1);
    GX_ColorRGB(r2, g2, b2);
    GX_TexCoord((float)F2INT(u1), (float)F2INT(v2));
    GX_Vertex3x(x2, y2, z2);
    GX_TexCoord((float)F2INT(u2), (float)F2INT(v2));
    GX_Vertex3x(x1, y1, z2);
    GX_End();

    //
    // Glow of the light effects: the same wall again, added to the pixels. The color is the
    // light color of the wall * the light level, the texture only decides where (it must not
    // light up the holes of a grate). Added to the color it would be lost where the light
    // color is at its maximum already, or be overwritten by the blending of the colors above.
    //
    if(level > 0 && !nolights)
    {
#if !GLOW_EQUAL
        R_GlowWallOffset(side, &x1, &y1, &x2, &y2);
#endif
        if(numglowwalls < GLOW_MAXWALLS)
        {
            glowwall_t* w = &glowwalls[numglowwalls++];

            w->texture  = texture;
            w->mirror_h = (line->flags & ML_HMIRROR) != 0;
            w->mirror_v = (line->flags & ML_VMIRROR) != 0;
            w->drawmid  = (line->flags & ML_DRAWMIDTEXTURE) != 0;
            w->x1 = x1; w->y1 = y1; w->x2 = x2; w->y2 = y2;
            w->z1 = z1; w->z2 = z2;
            w->u1 = (float)F2INT(u1); w->u2 = (float)F2INT(u2);
            w->v1 = (float)F2INT(v1); w->v2 = (float)F2INT(v2);
            w->r1 = r1 * level / 255; w->g1 = g1 * level / 255; w->b1 = b1 * level / 255;
            w->r2 = r2 * level / 255; w->g2 = g2 * level / 255; w->b2 = b2 * level / 255;
        }
    }
}

//
// R_DrawSeg
//

static void R_DrawSeg(seg_t* seg)
{
    line_t*     linedef;
    side_t*     sidedef;
    fixed_t     top;
    fixed_t     bottom;
    fixed_t     btop;
    fixed_t     bbottom;
    light_t*    l1;
    light_t*    l2;
    fixed_t     col;
    fixed_t     row;
    fixed_t     offset;
    
    linedef = seg->linedef;
    sidedef = seg->sidedef;

    if(!linedef)
        return;

    col = sidedef->length;
    row = sidedef->rowoffset;

    if(linedef->flags & ML_BLENDING)
    {
        l1 = &lights[frontsector->colors[LIGHT_UPRWALL]];
        l2 = &lights[frontsector->colors[LIGHT_LWRWALL]];
    }
    else
    {
        l1 = &lights[frontsector->colors[LIGHT_THING]];
        l2 = &lights[frontsector->colors[LIGHT_THING]];
    }
    
    top = frontsector->ceilingheight;
    bottom = frontsector->floorheight;
    
    if(seg->backsector)
    {
        btop = seg->backsector->ceilingheight;
        bbottom = seg->backsector->floorheight;
        
        if((frontsector->ceilingpic == skyflatnum) && (seg->backsector->ceilingpic == skyflatnum))
            btop = top;
        
        //
        // botom side seg
        //
        if(bottom < bbottom)
        {
            if(seg->sidedef[0].bottomtexture != 1)
            {
                fixed_t v1;
                fixed_t v2;

                if(linedef->flags & ML_DONTPEGBOTTOM)
                {
                    v1 = row + (top - bbottom);
                    v2 = row + (top - bottom);
                }
                else
                {
                    v1 = row;
                    v2 = row + (bbottom - bottom);
                }

                R_DrawLine(
                    seg,
                    bbottom,
                    bottom,
                    sidedef->bottomtexture,
                    l1,
                    l2,
                    col + sidedef->textureoffset,
                    sidedef->textureoffset,
                    v1,
                    v2
                    );
            }
            
            bottom = bbottom;
        }
        
        //
        // upper side seg
        //
        if(top > btop)
        {
            if(seg->sidedef[0].toptexture != 1)
            {
                fixed_t v1;
                fixed_t v2;

                if(linedef->flags & ML_DONTPEGTOP)
                {
                    v1 = row;
                    v2 = row + (top - btop);
                }
                else
                {
                    v2 = row;
                    v1 = row - (top - btop);
                }

                R_DrawLine(
                    seg,
                    top,
                    btop,
                    sidedef->toptexture,
                    l1,
                    l2,
                    col + sidedef->textureoffset,
                    sidedef->textureoffset,
                    v1,
                    v2
                    );
            }
            
            top = btop;
        }

        if(SWITCHMASK(linedef->flags))
        {
            if(SWITCHMASK(linedef->flags) == ML_SWITCHX02)
            {
                offset = seg->backsector->floorheight - (16*FRACUNIT - (seg->sidedef->rowoffset));
                R_DrawSwitch(seg, seg->sidedef->toptexture, offset, offset - (32*FRACUNIT));
            }
            else if(SWITCHMASK(linedef->flags) == ML_SWITCHX04)
            {
                offset = seg->backsector->ceilingheight + (16*FRACUNIT + (seg->sidedef->rowoffset));
                R_DrawSwitch(seg, seg->sidedef->bottomtexture, offset + (32*FRACUNIT), offset);
            }
            else
            {
                if(seg->backsector->floorheight > seg->frontsector->floorheight)
                {
                    offset = seg->backsector->floorheight - (16*FRACUNIT - (seg->sidedef->rowoffset));
                    R_DrawSwitch(seg, seg->sidedef->midtexture, offset, offset - (32*FRACUNIT));
                }
                else if(seg->backsector->ceilingheight < seg->frontsector->ceilingheight)
                {
                    offset = seg->backsector->ceilingheight + (16*FRACUNIT + (seg->sidedef->rowoffset));
                    R_DrawSwitch(seg, seg->sidedef->midtexture, offset + (32*FRACUNIT), offset);
                }
            }
        }
    }

    //
    // middle side seg
    //
    if(sidedef->midtexture != 1)
    {
        fixed_t v1;
        fixed_t v2;

        v1 = row;
        v2 = row + (top - bottom);

        if(seg->backsector)
        {
            if(!(linedef->flags & ML_DRAWMIDTEXTURE))
                return;

            btop = seg->backsector->ceilingheight;
            bbottom = seg->backsector->floorheight;

            if((frontsector->ceilingpic == skyflatnum) && (seg->backsector->ceilingpic == skyflatnum))
                btop = top;
        
            if(bottom < bbottom)
                bottom = bbottom;
        
            if(top > btop)
                top = btop;

            if(linedef->flags & ML_DONTPEGMID)
            {
                v1 = row - (top - btop);
                v2 = row + (((top + btop) - (bottom + bbottom)) >> 1);
            }
        }
        else
        {
            if(linedef->flags & ML_DONTPEGTOP)
            {
                v1 = ((row - bottom) - (top - bottom));
                v2 = ((row - bottom) - (top - bottom)) + (top - bottom);
            }
            else if(linedef->flags & ML_DONTPEGBOTTOM)
            {
                v1 = row - (top - bottom);
                v2 = row;
            }

            if(SWITCHMASK(linedef->flags))
            {
                if(SWITCHMASK(linedef->flags) == ML_SWITCHX02)
                {
                    offset = seg->frontsector->floorheight + (16*FRACUNIT + (seg->sidedef->rowoffset));
                    R_DrawSwitch(seg, seg->sidedef->toptexture, offset + (32*FRACUNIT), offset);
                }
                else if(SWITCHMASK(linedef->flags) == ML_SWITCHX04)
                {
                    offset = seg->frontsector->floorheight + (16*FRACUNIT + (seg->sidedef->rowoffset));
                    R_DrawSwitch(seg, seg->sidedef->bottomtexture, offset + (32*FRACUNIT), offset);
                }
            }
        }
        
        if(!(linedef->flags & ML_SWITCHX02 && linedef->flags & ML_SWITCHX04))
        {
            R_DrawLine(
            seg,
            top,
            bottom,
            sidedef->midtexture,
            l1,
            l2,
            col + sidedef->textureoffset,
            sidedef->textureoffset,
            v1,
            v2
            );
        }
    }
}

//
// Floor/ceiling vertex cache
//
// The vertices of a floor or ceiling do not depend on the camera (the projection
// happens on the GPU), and they hardly change between frames. So the finished
// vertices of each subsector are kept (one entry per subsector for the ceiling and
// one for the floor) and only copied into the frame afterwards. An entry remembers
// what it was built from (texture, height, scroll offsets, color) and is built
// again in place when one of them differs, e.g. for a moving floor or a flickering
// light, so no explicit invalidation is needed. Scrolling and liquid planes change
// every frame and are not cached.
//
// The entries live in one pool that is allocated on first use. When the pool is
// full, all entries are dropped and rebuilt on demand (only what is visible is
// needed again). The pool is released when a level is loaded.
//

typedef struct
{
    int         texture;
    fixed_t     height;
    int         xoffset;
    int         yoffset;
    rcolor      color;
    int         count;      // vertices; they follow this header
} flatcache_t;

int r_cache_kb = 0;

static byte*    fc_pool = NULL;
static int      fc_size = 0;
static int      fc_used = 0;

void R_FlatCacheReset(void)
{
    if(fc_pool)
        free(fc_pool);

    fc_pool = NULL;
    fc_size = 0;
    fc_used = 0;
    r_cache_kb = 0;
}

static flatcache_t* R_FlatCacheAlloc(int bytes)
{
    flatcache_t* e;

    if(!fc_pool)
    {
        // a big level fits completely on the New 3DS; the Old 3DS has little spare memory
        fc_size = I_IsNew3DS() ? (3 * 1024 * 1024) : (640 * 1024);
        fc_pool = (byte*)malloc((size_t)fc_size);

        if(!fc_pool)
        {
            fc_size = 0;
            return NULL;
        }
    }

    if(bytes > fc_size)
        return NULL;

    if(fc_used + bytes > fc_size)
    {
        // pool full: forget all entries
        int i;

        for(i = 0; i < numsubsectors; i++)
        {
            subsectors[i].flatcache[0] = NULL;
            subsectors[i].flatcache[1] = NULL;
        }

        fc_used = 0;
    }

    e = (flatcache_t*)(fc_pool + fc_used);
    fc_used += bytes;
    r_cache_kb = fc_used / 1024;
    return e;
}

// Keeps the vertices of the block that was just drawn (GX_Begin ... GX_End)
static void R_FlatCacheStore(subsector_t* ss, int slot, dtexture texture, fixed_t height,
                             int xoffset, int yoffset, rcolor color)
{
    const void* verts;
    int count = GX_LastBatch(&verts);
    int size = GX_VertexSize();
    flatcache_t* e = (flatcache_t*)ss->flatcache[slot];

    // incomplete (the vertex buffer was full)
    if(count != (ss->numleafs - 2) * 3)
        return;

    if(!e || e->count != count)
    {
        e = R_FlatCacheAlloc((int)sizeof(flatcache_t) + (count * size));

        if(!e)
        {
            ss->flatcache[slot] = NULL;
            return;
        }

        ss->flatcache[slot] = e;
    }

    e->texture = texture;
    e->height = height;
    e->xoffset = xoffset;
    e->yoffset = yoffset;
    e->color = color;
    e->count = count;
    memcpy(e + 1, verts, (size_t)(count * size));
}

//
// R_DrawSubsector
//

static void R_DrawSubsector(subsector_t* ss, fixed_t height,
                            dtexture texture, light_t* light,
                            int xoffset, int yoffset, int slot)
{
    int i;
    int tx;
    int ty;
    fixed_t tsx;
    fixed_t tsy;
    int mapx;
    int mapy;
    int length;
    int r;
    int g;
    int b;
    rcolor color;

    I_CheckGFX();

    // The light effects of the sector are drawn as a glow plane on top (R_DrawGlowPlane)
    r = light->active_r;
    g = light->active_g;
    b = light->active_b;

    color = nolights ? RGB24(255, 255, 255) : RGB24(r, g, b);
    GX_Color24(color);

    if(texture >= 0)
        R_LoadTexture(texture, false, false, true ^ (ss->sector->flags & MS_LIQUIDFLOOR));
    else
        GX_NoTexture();

    // slot: 0 = ceiling, 1 = floor use the cache, -1 = not cached
    if(slot >= 0)
    {
        const flatcache_t* e = (const flatcache_t*)ss->flatcache[slot];

        if(e && e->texture == texture && e->height == height && e->color == color &&
            e->xoffset == xoffset && e->yoffset == yoffset)
        {
            GX_DrawCached(e + 1, e->count);
            return;
        }
    }

    // only needed to build (reading the vertex is a cache miss)
    tx      = F2INT(leafs[ss->leaf].vertex->x) & 0x3F;
    ty      = F2INT(leafs[ss->leaf].vertex->y) & 0x3F;
    tsx     = leafs[ss->leaf].vertex->x;
    tsy     = leafs[ss->leaf].vertex->y;
    mapx    = 0;
    mapy    = 0;

    // Texture coordinates in texels; the scroll offsets have 4 fractional bits
#define SS_U(u) ((float)(u) - ((float)(xoffset & 0x3FF) * (1.0f / 16.0f)))
#define SS_V(v) ((float)(v) + ((float)(yoffset & 0x3FF) * (1.0f / 16.0f)))

#define DRAWSSECT(index)                    \
    v = leafs[index].vertex;                \
    length = F2INT(tsx - v->x) + mapx;      \
    tu = length - tx;                       \
    mapx = length;                          \
    tsx = v->x;                             \
    length = F2INT(tsy - v->y) + mapy;      \
    tv = length - ty;                       \
    mapy = length;                          \
    tsy = v->y;                             \
    GX_TexCoord(SS_U(tu), SS_V(tv));        \
    GX_Vertex3x(v->x, v->y, height)

    GX_Begin(GX_TRIANGLES);

    for(i = 0; i < ss->numleafs - 2; i++)
    {
        fixed_t tu;
        fixed_t tv;
        vertex_t* v;

        DRAWSSECT(ss->leaf + 1 + i);
        DRAWSSECT(ss->leaf + 2 + i);
        DRAWSSECT(ss->leaf + 0);
    }

    GX_End();

    if(slot >= 0)
        R_FlatCacheStore(ss, slot, texture, height, xoffset, yoffset, color);

#undef DRAWSSECT
#undef SS_U
#undef SS_V
}

//
// R_DrawGlowPlane
//
// The light effects of a sector (flickering, pulsing, running lights) change its light level.
// The original draws that as a glowing plane: the surface is drawn once more without a
// texture, in gray, and added to the pixels below. It lies on the floor or ceiling that was
// just drawn (same vertices, so the same depth). The DS version only added the level to the
// color of the surface.
//

static void R_DrawGlowPlane(subsector_t* ss, fixed_t height, uint32 cull, const light_t* light)
{
    int level = R_SectorLight(frontsector) * GLOW_PERCENT / 100;
    int r, g, b;

    if(level <= 0 || nolights)
        return;

    if(level > 255)
        level = 255;

    // the glow has the color of the light of the surface (the original multiplies it with
    // the light, like the texture): a gray glow would make the room look whiter
    r = light->active_r * level / 255;
    g = light->active_g * level / 255;
    b = light->active_b * level / 255;

#if !GLOW_EQUAL
    // cull is POLY_CULL_BACK for ceilings (move down), POLY_CULL_FRONT for floors (move up)
    height += (cull == POLY_CULL_FRONT) ? GLOW_OFFSET : -GLOW_OFFSET;
#endif

    if(numglowplanes < GLOW_MAXPLANES)
    {
        glowplane_t* gp = &glowplanes[numglowplanes++];

        gp->ss = ss;
        gp->height = height;
        gp->cull = cull;
        gp->r = r; gp->g = g; gp->b = b;
    }
}

// Texture and texture flags of a glow wall as one number (equal = same texture state)
static int GlowWallKey(const glowwall_t* w)
{
    return (w->texture << 3) | (w->mirror_h << 2) | (w->mirror_v << 1) | w->drawmid;
}

// walls with the same texture next to each other: one batch, and the texture is set once
static int GlowWallCompare(const void* a, const void* b)
{
    int kx = GlowWallKey(&glowwalls[*(const uint16*)a]);
    int ky = GlowWallKey(&glowwalls[*(const uint16*)b]);

    if(kx != ky)
        return (kx < ky) ? -1 : 1;

    return (int)*(const uint16*)a - (int)*(const uint16*)b;
}

//
// R_FlushGlow
//
// Draws the collected glow planes and walls (after the whole scene, before the sprites).
//

static void R_FlushGlow(void)
{
    int n, i;
    int last = -1;      // key of the texture state that is set

    if(numglowwalls == 0 && numglowplanes == 0)
        return;

    I_CheckGFX();

    for(n = 0; n < numglowplanes; n++)
    {
        const glowplane_t* gp = &glowplanes[n];
        subsector_t* ss = gp->ss;

        GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | gp->cull | POLY_MODULATION | POLY_ADDITIVE | GLOW_DEPTH);
        GX_NoTexture();
        GX_ColorRGB(gp->r, gp->g, gp->b);   // 8 bits: the 15-bit colors would only give a few steps

        GX_Begin(GX_TRIANGLES);

        // the same triangles as in R_DrawSubsector
        for(i = 0; i < ss->numleafs - 2; i++)
        {
            vertex_t* v;

            v = leafs[ss->leaf + 1 + i].vertex;
            GX_Vertex3x(v->x, v->y, gp->height);
            v = leafs[ss->leaf + 2 + i].vertex;
            GX_Vertex3x(v->x, v->y, gp->height);
            v = leafs[ss->leaf + 0].vertex;
            GX_Vertex3x(v->x, v->y, gp->height);
        }

        GX_End();
    }

    // added to the pixels: the order does not matter, so sorted by texture
    for(n = 0; n < numglowwalls; n++)
        glowsort[n] = (uint16)n;

    qsort(glowsort, (size_t)numglowwalls, sizeof(uint16), GlowWallCompare);

    for(n = 0; n < numglowwalls; n++)
    {
        const glowwall_t* w = &glowwalls[glowsort[n]];
        int key = GlowWallKey(w);

        if(key != last)
        {
            R_LoadTexture(w->texture, w->mirror_h, w->mirror_v, w->drawmid);
            GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_BACK | POLY_MODULATION | POLY_ADDITIVE | GLOW_DEPTH);
            last = key;
        }

        GX_Begin(GX_TRISTRIP);
        GX_ColorRGB(w->r1, w->g1, w->b1);
        GX_TexCoord(w->u1, w->v1);
        GX_Vertex3x(w->x2, w->y2, w->z1);
        GX_TexCoord(w->u2, w->v1);
        GX_Vertex3x(w->x1, w->y1, w->z1);
        GX_ColorRGB(w->r2, w->g2, w->b2);
        GX_TexCoord(w->u1, w->v2);
        GX_Vertex3x(w->x2, w->y2, w->z2);
        GX_TexCoord(w->u2, w->v2);
        GX_Vertex3x(w->x1, w->y1, w->z2);
        GX_End();
    }

    numglowwalls = 0;
    numglowplanes = 0;
}

//
// R_DrawLeafs
//

static void R_DrawLeafs(subsector_t* subsector)
{
    int i;
    light_t* l;
    fixed_t x, y;

    for(i = 0; i < subsector->numleafs; i++)
    {
        seg_t* seg = leafs[subsector->leaf + i].seg;

        if(seg && seg->sidedef)
        {
            if(seg->sidedef->draw)
            {
                R_DrawSeg(seg);
                seg->sidedef->draw = false;
            }
        }
    }

    if(!skyvisible && (frontsector->ceilingpic == skyflatnum || frontsector->floorpic == skyflatnum))
        skyvisible = true;

    if(viewz <= frontsector->ceilingheight && frontsector->ceilingpic != skyflatnum)
    {
        if(frontsector->flags & MS_SCROLLCEILING)
        {
            x = frontsector->xoffset >> 12;
            y = frontsector->yoffset >> 12;
        }
        else
            x = y = 0;

        l = &lights[frontsector->colors[LIGHT_CEILING]];

        GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_BACK | POLY_MODULATION | POLY_FOG);

        R_DrawSubsector(subsector,
            frontsector->ceilingheight,
            frontsector->ceilingpic, l, x, y,
            (frontsector->flags & MS_SCROLLCEILING) ? -1 : 0);

        R_DrawGlowPlane(subsector, frontsector->ceilingheight, POLY_CULL_BACK, l);
    }

    if(viewz >= frontsector->floorheight && frontsector->floorpic != skyflatnum)
    {
        if(frontsector->flags & MS_SCROLLFLOOR)
        {
            x = frontsector->xoffset >> 12;
            y = frontsector->yoffset >> 12;
        }
        else
            x = y = 0;

        l = &lights[frontsector->colors[LIGHT_FLOOR]];

        if(frontsector->flags & MS_LIQUIDFLOOR)
        {
            GX_PolyFormat(POLY_ALPHA(20) | POLY_ID(0x3F) | POLY_CULL_FRONT | POLY_MODULATION | POLY_FOG | POLY_DEPTHTEST_EQUAL);

            R_DrawSubsector(subsector,
            frontsector->floorheight,
            frontsector->floorpic, l, x + scrollfrac, y, -1);
            
            GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(3) | POLY_CULL_FRONT | POLY_MODULATION | POLY_FOG);

            R_DrawSubsector(subsector,
                frontsector->floorheight,
                frontsector->floorpic + 1, l, x, y - scrollfrac, -1);
        }
        else
        {
            GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_FRONT | POLY_MODULATION | POLY_FOG);

            R_DrawSubsector(subsector,
                frontsector->floorheight,
                frontsector->floorpic, l, x, y,
                (frontsector->flags & MS_SCROLLFLOOR) ? -1 : 1);

            R_DrawGlowPlane(subsector, frontsector->floorheight, POLY_CULL_FRONT, l);
        }
    }
}

//
// R_DrawSprite
//

static void R_DrawSprite(mobj_t* thing)
{
    spriteframe_t*  sprframe;
    angle_t ang;
    int rot;
    int flipoffs;
    int tu1;
    int tu2;
    int tx1;
    int tx2;
    short alpha;
    rcolor color;
    int spritelight = 0;     // light level of the sector, added to the texture (N64)
    int offx;
    int offy;
    int width;
    int height;
    int x1, x2;
    int y1, y2;
    int z1, z2;

    alpha = thing->alpha >> 3;

    if(alpha <= 0)
        return;

    I_CheckGFX();

    sprframe = &spriteinfo[thing->sprite].spriteframes[thing->frame & FF_FRAMEMASK];
    
    if(sprframe->rotate)
    {
        // choose a different rotation based on player view
        ang = R_PointToAngle2(viewx, viewy, thing->x, thing->y);
        rot = (ang-thing->angle + (unsigned)(ANG45 / 2) * 9) >> 29;
    }
    else
        // use single rotation for all views
        rot = 0;

    if(!R_LoadSprite(thing->sprite, thing->frame & FF_FRAMEMASK, rot, thing->info->palette,
        &offx, &offy, &width, &height))
        return;

    // The N64 adds the light level of the sector also to fullbright frames (only the color is
    // white then): the demon keys in their blinking light get almost white
    if(!nolights)
        spritelight = R_SectorLight(thing->subsector->sector);

    if(thing->frame & FF_FULLBRIGHT || nolights)
        color = RGB24(255, 255, 255);
    else
    {
        sector_t* sector = thing->subsector->sector;
        light_t *light;
        int r;
        int g;
        int b;

        // color and light level of the sector the thing stands in (like on the N64). The light
        // level used to come from frontsector, which here is only the last drawn sector of the
        // scene: all sprites flickered with that one sector instead of their own
        light = &lights[sector->colors[LIGHT_THING]];

        r = light->active_r;
        g = light->active_g;
        b = light->active_b;

        color = RGB24(r, g, b);
    }

    if(sprframe->flip[rot])
    {
        flipoffs = width - offx;
        tu1 = 0;
        tu2 = width;
        tx1 = width - flipoffs;
        tx2 = flipoffs;
    }
    else
    {
        flipoffs = width - offx;
        tu1 = width;
        tu2 = 0;
        tx1 = flipoffs;
        tx2 = width - flipoffs;
    }

    x1 = F2INT(thing->x) - FixedMul(viewcos[0], tx1);
    y1 = F2INT(thing->y) - FixedMul(viewsin[0], tx1);
    x2 = F2INT(thing->x) + FixedMul(viewcos[0], tx2);
    y2 = F2INT(thing->y) + FixedMul(viewsin[0], tx2);
    z1 = F2INT(thing->z) + offy - height;
    z2 = F2INT(thing->z) + offy;

    GX_PolyFormat(POLY_ALPHA(alpha) | POLY_ID(spr_polyid) | POLY_CULL_BACK | POLY_MODULATION | POLY_FOG | POLY_NEW_DEPTH);

    GX_Color24(color);
    GX_SpriteLight(spritelight);
    GX_Begin(GX_QUADS);
    GX_TexCoord((float)tu1, 0);
    GX_Vertex3f((float)x1, (float)y1, (float)z2);
    GX_TexCoord((float)tu2, 0);
    GX_Vertex3f((float)x2, (float)y2, (float)z2);
    GX_TexCoord((float)tu2, (float)height);
    GX_Vertex3f((float)x2, (float)y2, (float)z1);
    GX_TexCoord((float)tu1, (float)height);
    GX_Vertex3f((float)x1, (float)y1, (float)z1);
    GX_End();
    GX_SpriteLight(0);

    if(thing->subsector != spr_prevssect)
    {
        spr_prevssect = thing->subsector;
        spr_polyid++;

        if(spr_polyid > 0x3F)
            spr_polyid = 0x3F;
    }
}

//
// R_DrawLaser
//

static void R_DrawLaser(mobj_t* thing)
{
    laser_t* laser;
    int spritenum;
    fixed_t c;
    fixed_t s;
    fixed_t dx1;
    fixed_t dx2;

    // must have data present
    if(!thing->extradata)
        return;

    laser = (laser_t*)thing->extradata;
    spritenum = spriteinfo[SPR_BOLT].spriteframes[0].lump[0];

    if(!R_LoadSprite(SPR_BOLT, thing->frame & FF_FRAMEMASK, 0, 0, NULL, NULL, NULL, NULL))
        return;

    I_CheckGFX();

    // get angles
    s = dsin(laser->angle + ANG90);
    c = dcos(laser->angle + ANG90);

    dx1 = -INT2F(spritetopoffset[spritenum]);
    dx2 = dx1 + INT2F(spriteheight[spritenum] << 2);

    GX_PolyFormat(POLY_ALPHA((thing->alpha >> 3)) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);

    GX_Color15(RGB15(31, 0, 0));
    GX_Begin(GX_TRISTRIP);
    GX_TexCoord(0, 0);
    GX_Vertex3x(laser->x1 + FixedMul(c, dx1), laser->y1 + FixedMul(s, dx1), laser->z1);
    GX_TexCoord((float)spritewidth[spritenum], 0);
    GX_Vertex3x(laser->x2 + FixedMul(c, dx1), laser->y2 + FixedMul(s, dx1), laser->z2);
    GX_TexCoord(0, (float)spriteheight[spritenum]);
    GX_Vertex3x(laser->x1 + FixedMul(c, dx2), laser->y1 + FixedMul(s, dx2), laser->z1);
    GX_TexCoord((float)spritewidth[spritenum], (float)spriteheight[spritenum]);
    GX_Vertex3x(laser->x2 + FixedMul(c, dx2), laser->y2 + FixedMul(s, dx2), laser->z2);
    GX_End();
}

//
// R_DrawScene
//

void R_DrawScene(void)
{
    for(nextssect = nextssect - 1; nextssect >= ssectlist; nextssect--)
    {
        subsector_t* sub;

        sub = *nextssect;
        frontsector = sub->sector;

        R_DrawLeafs(sub);
    }

    spr_polyid = 0;

    for(vissprite = vissprite - 1; vissprite >= visspritelist; vissprite--)
    {
        mobj_t* mobj;

        mobj = *vissprite;

        if(mobj->flags & MF_RENDERLASER)
            R_DrawLaser(mobj);
        else
            R_DrawSprite(mobj);
    }

    // the glow is drawn after the sprites
    R_FlushGlow();
}

//
// R_DrawPSprite
//

void R_DrawPSprite(pspdef_t *psp, sector_t* sector, player_t *player)
{
    rcolor      color;
    short       alpha;
    fixed_t     x;
    fixed_t     y;
    int         width;
    int         height;
    uint32      polyflags;
    int         spritelight = 0;    // light level of the sector, added to the texture (N64)

    I_CheckGFX();

    alpha = (((player->mo->alpha * psp->alpha) / 0xff) >> 3);

    if(!R_LoadSprite(psp->state->sprite, psp->state->frame & FF_FRAMEMASK,
        0, 0, &x, &y, &width, &height))
        return;

    x = F2INT(psp->sx) - x - 32;
    y = F2INT(psp->sy) - y - 48;

    if(player->onground)
    {
        x += (quakeviewx >> 24);
        y += (quakeviewy >> 16);
    }
    
    if(psp->state->frame & FF_FULLBRIGHT || nolights)
        color = RGB24(255, 255, 255);
    else
    {
        light_t *light;
        int r;
        int g;
        int b;

        // like the sprites in the world: (texture + light level) x color, as on the N64
        light = &lights[sector->colors[LIGHT_THING]];

        r = light->active_r;
        g = light->active_g;
        b = light->active_b;

        color = RGB24(r, g, b);
        spritelight = R_SectorLight(sector);
    }

    GX_Begin2DHud();

    polyflags = POLY_ALPHA(alpha) | POLY_ID(0x3F) | POLY_CULL_NONE | POLY_MODULATION;

    //
    // hack for the plasma gun flash: on the DS the depth test is set to "equal" for it.
    // The 2D HUD pass has no depth test, so here only the draw order decides the overlap.
    //
    if(psp == &players->psprites[ps_flash] && psp->state->sprite == SPR_PLAS)
        polyflags |= POLY_DEPTHTEST_EQUAL;

    GX_PolyFormat(polyflags);
    GX_Color24(color);
    GX_SpriteLight(spritelight);
    GX_Begin(GX_QUADS);
    GX_TexCoord(0, 0);
    GX_Vertex2((float)x, (float)y);
    GX_TexCoord((float)width, 0);
    GX_Vertex2((float)(width + x), (float)y);
    GX_TexCoord((float)width, (float)height);
    GX_Vertex2((float)(width + x), (float)(height + y));
    GX_TexCoord(0, (float)height);
    GX_Vertex2((float)x, (float)(height + y));
    GX_End();
    GX_SpriteLight(0);
}

//
// R_DrawCastSprite
//
// Draws a monster of the cast at the end of the game in 2D, with x,y as the point where
// it stands (like BufferedDrawSprite on the N64). alpha is 0..255.
//

void R_DrawCastSprite(state_t* state, int rotation, int palette, rcolor color, int alpha, int x, int y)
{
    spriteframe_t* sprframe;
    int offx;
    int offy;
    int width;
    int height;
    float tu1;
    float tu2;
    int rot;

    alpha >>= 3;

    if(alpha <= 0)
        return;

    I_CheckGFX();

    sprframe = &spriteinfo[state->sprite].spriteframes[state->frame & FF_FRAMEMASK];
    rot = sprframe->rotate ? (rotation & 7) : 0;

    GX_Begin2DCenter();

    if(!R_LoadSprite(state->sprite, state->frame & FF_FRAMEMASK, rot, palette,
        &offx, &offy, &width, &height))
        return;

    // offx is the distance from the left edge to the center; mirrored frames count it from the right
    if(sprframe->flip[rot])
    {
        x -= width - offx;
        tu1 = (float)width;
        tu2 = 0;
    }
    else
    {
        x -= offx;
        tu1 = 0;
        tu2 = (float)width;
    }

    y -= offy;

    GX_PolyFormat(POLY_ALPHA(alpha) | POLY_ID(0x3F) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Color15(color);
    GX_Begin(GX_QUADS);
    GX_TexCoord(tu1, 0);
    GX_Vertex2((float)x, (float)y);
    GX_TexCoord(tu2, 0);
    GX_Vertex2((float)(width + x), (float)y);
    GX_TexCoord(tu2, (float)height);
    GX_Vertex2((float)(width + x), (float)(height + y));
    GX_TexCoord(tu1, (float)height);
    GX_Vertex2((float)x, (float)(height + y));
    GX_End();
}

//
// Sky images
//

// The data of an image lump (loaded if needed): width, height, 4 more shorts, then the pixels
static short* R_ImageLump(int lump)
{
    lumpinfo_t* info = &lumpinfo[lump];

    if(info->cache == NULL)
        W_CacheLumpNum(lump, PU_CACHE);

    return (short*)info->cache;
}

static gxtex_t* R_ImageTexture(int lump, int mode)
{
    short* lumpdata = R_ImageLump(lump);
    int width = lumpdata[0];
    int height = lumpdata[1];
    byte* data = (byte*)(lumpdata + 4);
    int index = lump - g_start;

    // mode 0: opaque, 1: palette index 0 transparent
    return GXTex_Create8(GX_KEY(GXK_IMAGE, index, mode),
        R_PadTextureDims(width), R_PadTextureDims(height), data,
        width, height, width, gfx_imgpal[index],
        mode ? GXT_TRANS0_ALWAYS : GXT_TRANS0_NEVER);
}

//
// R_DrawSkyStrip
//
// Draws a sky texture across the top screen (400 pixels, top and bottom in screen pixels),
// scrolled with the view angle. One texel is SKY_SCALE pixels wide, like the DS sky (256
// texels across its 256 pixels) stretched to the 320 pixels of the 3D view. It is drawn in
// pieces of at most one texture width (U always 0..texw), so that no texture repeat is
// needed (it did not work reliably in 2D passes). The color goes from topcolor to bottomcolor.
//

#define SKY_SCALE       1.25f
#define SKY_MARGIN      32.0f   // pixels beyond each side of the screen (3D shift)

static void R_DrawSkyStrip(gxtex_t* tex, float texw, float texh, float top, float bottom,
                           rcolor topcolor, rcolor bottomcolor)
{
    // starts SKY_MARGIN pixels left of the screen and ends as far right of it: in 3D the
    // sky is shifted to the side for each eye (see GX_Begin2DSky)
    float x = -SKY_MARGIN;
    float u = (float)(-(int)((viewangle >> 22) & 0xff)) - 32.0f - (SKY_MARGIN / SKY_SCALE);   // texel at x

    GX_Begin2DSky();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);

    while(x < 400.0f + SKY_MARGIN)
    {
        float piece_u = u - texw * floorf(u / texw);    // 0..texw
        float piece_texels = texw - piece_u;
        float piece_x;

        if(piece_texels > (400.0f + SKY_MARGIN - x) / SKY_SCALE)
            piece_texels = (400.0f + SKY_MARGIN - x) / SKY_SCALE;

        piece_x = piece_texels * SKY_SCALE;

        GX_Begin(GX_QUADS);
        GX_Color24(topcolor);
        GX_TexCoord(piece_u, 0);
        GX_Vertex2(x, top);
        GX_TexCoord(piece_u + piece_texels, 0);
        GX_Vertex2(x + piece_x, top);
        GX_Color24(bottomcolor);
        GX_TexCoord(piece_u + piece_texels, texh);
        GX_Vertex2(x + piece_x, bottom);
        GX_TexCoord(piece_u, texh);
        GX_Vertex2(x, bottom);
        GX_End();

        x += piece_x;
        u += piece_texels;
    }
}

//
// R_DrawSkyPic
// A sky image (or the backdrop in front of it), yoffset pixels above the horizon
//

static void R_DrawSkyPic(int lump, int yoffset)
{
    short* lumpdata;
    gxtex_t* tex;
    int ph;

    if(lump == -1)
        return;

    I_CheckGFX();

    if(!(tex = R_ImageTexture(lump, 1)))
        return;

    lumpdata = (short*)lumpinfo[lump].cache;
    ph = R_PadTextureDims(lumpdata[1]);

    // the horizon is at y 120; one texel is 0.9375 pixels high (DS: 0.75 of 192 lines, here
    // stretched to the 240 lines of the screen)
    R_DrawSkyStrip(tex, (float)R_PadTextureDims(lumpdata[0]), (float)ph,
        120.0f - (0.9375f * (float)(ph - yoffset)), 120.0f + (0.9375f * (float)yoffset),
        RGB15(31, 31, 31), RGB15(31, 31, 31));
}

//
// R_CloudThunder
//
// A lightning flickers the sky 6 times (lightning_flash is on or off). With reduced flashing
// it brightens softly once instead (lightning_soft counts the tics down). Both only change
// the color the clouds are drawn with (see R_LightningAmount and R_SkyColor).
//

#define LIGHTNING_TICS      20      // length of the soft brightening
#define LIGHTNING_RISE      5       // tics up to the brightest point
#define LIGHTNING_PEAK      0x30    // brightest point (8 bit, the original added 0x11, too weak here)

static int lightning_soft = 0;
static dboolean lightning_flash = false;

// How much the sky is brightened now (8 bit, 0 = not at all)
static int R_LightningAmount(void)
{
    int elapsed = LIGHTNING_TICS - lightning_soft;

    if(!(sky->flags & SKF_THUNDER))
        return 0;

    if(!m_reduceflash)
        return lightning_flash ? LIGHTNING_PEAK : 0;

    if(lightning_soft <= 0)
        return 0;

    if(elapsed < LIGHTNING_RISE)
        return LIGHTNING_PEAK * elapsed / LIGHTNING_RISE;

    return LIGHTNING_PEAK * lightning_soft / (LIGHTNING_TICS - LIGHTNING_RISE);
}

// Sets a sky color (RGB24) brightened by the soft lightning (red and green, like the original)
static void R_SkyColor(rcolor color, int amount)
{
    int r = (int)(color & 255);
    int g = (int)((color >> 8) & 255);
    int b = (int)((color >> 16) & 255);

    if(amount <= 0)
        amount = 0;

    GX_ColorRGB(MIN(r + amount, 255), MIN(g + amount, 255), b);
}

static void R_CloudThunder(void)
{
    if(r_newtic && lightning_soft > 0)
        lightning_soft--;

    if(!r_newtic || !(frametic & ((thunderCounter & 1) ? 1 : 3)))
        return;
    
    if((thunderCounter - thundertic) > 0)
    {
        thunderCounter = (thunderCounter - thundertic);
        return;
    }
    
    if(lightningCounter == 0)
    {
        S_StartSound(NULL, sfx_thndrlow + (M_Random() & 1));
        thundertic = (1 + (M_Random() & 1));

        if(m_reduceflash)
            lightning_soft = LIGHTNING_TICS;
    }
    
    if(!(lightningCounter < 6))	// Reset loop after 6 lightning flickers
    {
        int rand = (M_Random() & 7);
        thunderCounter = (((rand << 4) - rand) << 2) + 60;
        lightningCounter = 0;
        lightning_flash = false;
        return;
    }
    
    // the lightning flickers the sky: on, off, on, ... (with reduced flashing it brightens
    // softly instead, see R_LightningAmount)
    lightning_flash = ((lightningCounter & 1) == 0);
    
    thunderCounter = (M_Random() & 7) + 1;	// Do short delay loops for lightning flickers
    lightningCounter++;
}

//
// R_DrawCloud
//

// a + (b - a) * num / den per channel (RGB24)
static rcolor R_BlendColor24(rcolor a, rcolor b, int num, int den)
{
    int r = (int)(a & 255) + ((((int)(b & 255) - (int)(a & 255)) * num) / den);
    int g = (int)((a >> 8) & 255) + ((((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * num) / den);
    int bl = (int)((a >> 16) & 255) + ((((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * num) / den);

    return RGB24(r, g, bl);
}

static void R_DrawCloud(int lump)
{
    short* lumpdata;
    byte* data;
    int offset;
    int index;
    gxtex_t* tex;
    float offx;
    float offy;
    rcolor topcolor;

    if(lump == -1)
        return;

    I_CheckGFX();

    lumpdata = R_ImageLump(lump);
    data = (byte*)(lumpdata + 4);
    index = lump - g_start;

    tex = GXTex_Create8(GX_KEY(GXK_IMAGE, index, 2), 64, 64, data, 64, 64, 64,
        gfx_imgpal[index], GXT_TRANS0_NEVER);

    if(!tex)
        return;

    if(r_newtic)
    {
        cloud_offsetx = (cloud_offsetx - (dcos(viewangle) >> 15)) & 0x3FF;
        cloud_offsety = (cloud_offsety + (dsin(viewangle) >> 14)) & 0x3FF;
    }
    offset = cloud_offsetx - ((viewangle >> ANGLETOFINESHIFT) >> 1);

    offx = (float)offset * (1.0f / 16.0f);
    offy = (float)cloud_offsety * (1.0f / 16.0f);

    //
    // The cloud plane (GL units: (-6,2,0) (5,2,0) (5,0,-8) (-6,0,-8)) reaches
    // up to the camera. The front edge is cut off at z = -0.5
    // (same plane, it lies far above the image there); 1 GL unit = 1024.
    //
    topcolor = R_BlendColor24(sky->skycolor[0], sky->skycolor[2], 1, 16);

    GX_BeginSkyPlane(45.0f);
    GX_PolyFormat(POLY_ALPHA(18) | POLY_ID(0x3F) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Texture(tex, 0);
    GX_Begin(GX_QUADS);
    R_SkyColor(topcolor, R_LightningAmount());
    // widened by 1024 units on each side (widescreen), texture accordingly
    GX_TexCoord(offx - 23.27f, 16.0f + offy);
    GX_Vertex3f(-7168.0f, 1920.0f, -512.0f);
    GX_TexCoord(256.0f + offx + 23.27f, 16.0f + offy);
    GX_Vertex3f(6144.0f, 1920.0f, -512.0f);
    R_SkyColor(sky->skycolor[2], R_LightningAmount());
    GX_TexCoord(256.0f + offx + 23.27f, 256.0f + offy);
    GX_Vertex3f(6144.0f, 0.0f, -8192.0f);
    GX_TexCoord(offx - 23.27f, 256.0f + offy);
    GX_Vertex3f(-7168.0f, 0.0f, -8192.0f);
    GX_End();
}

//
// R_SpreadFire
//

static void R_SpreadFire(byte* src1, byte* src2, int pixel, int counter, int* rand, int width)
{
    int randIdx = 0;
    byte *tmpSrc;
    
    if(pixel != 0)
    {
        randIdx = rndtable[*rand];
        *rand = ((*rand+2) & 0xff);
        
        tmpSrc = (src1 + (((counter - (randIdx & 3)) + 1) & (width-1)));
        *(byte*)(tmpSrc - width) = (pixel - ((randIdx & 1) << 4));
    }
    else
        *(byte*)(src2 - width) = 0;
}

//
// R_DrawFire
//

static byte     fire_data[FIRESKYSIZE * FIRESKYSIZE];
static int      fire_lump = -1;

static void R_DrawFire(void)
{
    short* lumpdata;
    int index;
    gxtex_t* tex;
    dboolean changed = false;

    lumpdata = R_ImageLump(skypicnum);
    index = skypicnum - g_start;

    // The fire texture is modified on the CPU: own copy of the pixels
    if(fire_lump != skypicnum)
    {
        memcpy(fire_data, (byte*)(lumpdata + 4), sizeof(fire_data));
        fire_lump = skypicnum;
        changed = true;
    }

    if(r_newtic && (frametic & 1))
    {
        int counter = 0;
        int rand = 0;
        int step = 0;
        int pixel = 0;
        const int width = FIRESKYSIZE;
        byte *src;
        byte *srcoffset;

        changed = true;

        rand = (M_Random() & 0xff);
        src = fire_data;
        counter = 0;
        src += width;

        do  // height
        {
            srcoffset = (src + counter);
            pixel = *(byte*)srcoffset;

            step = 2;

            R_SpreadFire(src, srcoffset, pixel, counter, &rand, width);

            src += width;
            srcoffset += width;

            do  // width
            {
                pixel = *(byte*)srcoffset;
                step += 2;

                R_SpreadFire(src, srcoffset, pixel, counter, &rand, width);

                pixel = *(byte*)(srcoffset + width);
                src += width;
                srcoffset += width;

                R_SpreadFire(src, srcoffset, pixel, counter, &rand, width);

                src += width;
                srcoffset += width;

            } while(step != width);

            counter++;
            src -= ((width*width)-width);

        } while(counter != width);

    }

    tex = GXTex_Create8(GX_KEY(GXK_IMAGE, index, 3), 64, 64, fire_data, 64, 64, 64,
        gfx_imgpal[index], GXT_TRANS0_NEVER);

    if(!tex)
        return;

    if(changed)
        GXTex_Update8(tex, fire_data, 64, 64, 64, gfx_imgpal[index], GXT_TRANS0_NEVER);

    // upper half of the screen, 64x64 texture
    R_DrawSkyStrip(tex, 64.0f, 64.0f, 0.0f, 120.0f, sky->skycolor[0], sky->skycolor[1]);
}

//
// R_DrawSkyFadeBack
//
// Title map (line special 254): the horned demon fades in over the sky.
// Like the N64: +4 per tic up to 255, alpha is capped at 128 of 255.
//

static void R_DrawSkyFadeBack(void)
{
    static int fade = 0;
    int a;

    if(!skyfadeback)
    {
        fade = 0;
        return;
    }

    if(r_newtic)
    {
        fade += 4;

        if(fade > 255)
            fade = 255;
    }

    a = ((fade > 128) ? 128 : fade) * 31 / 255;

    if(a < 1)
        return;

    R_SlamBackground("EVIL", 31, 1, 0x7FFF | (a << 15));
}

//
// R_DrawSky
//

void R_DrawSky(void)
{
    if(sky == NULL)
        return;

    if(sky->flags & SKF_CLOUD)
    {
        R_DrawCloud(skypicnum);

        if(sky->flags & SKF_THUNDER)
            R_CloudThunder();
    }
    else if(sky->flags & SKF_FIRE)
        R_DrawFire();
    else
        R_DrawSkyPic(skypicnum, 0);

    if(sky->flags & SKF_BACKGROUND && !(sky->flags & SKF_FADEBACK))
        R_DrawSkyPic(skybackdropnum, 80);

    R_DrawSkyFadeBack();
}

//
// R_SlamBackground
//

// color: bits 0-14 BGR555, bits 15-19 alpha (1..31), bit 20: palette index 0 is transparent
void R_SlamBackground(const char* name, int x, int y, rcolor color)
{
    int width;
    int height;
    int lump;
    short* lumpdata;
    gxtex_t* tex;

    I_CheckGFX();

    lump = W_GetNumForName(name);

    if(!(tex = R_ImageTexture(lump, (color >> 20) & 1)))
        return;

    lumpdata = (short*)lumpinfo[lump].cache;
    width = lumpdata[0];
    height = lumpdata[1];

    // drawn 1:1 (the DS scaled images wider than its 256 pixels; here that squeezed the
    // picture into a corner of the quad and smeared its edges)

    GX_Begin2DCenter();
    GX_PolyFormat(POLY_ALPHA((color >> 15) & 31) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
    GX_Color15(color & 0x7FFF);
    GX_Begin(GX_QUADS);
    GX_TexCoord(0, 0);
    GX_Vertex2((float)x, (float)y);
    GX_TexCoord((float)width, 0);
    GX_Vertex2((float)(width + x), (float)y);
    GX_TexCoord((float)width, (float)height);
    GX_Vertex2((float)(width + x), (float)(height + y));
    GX_TexCoord(0, (float)height);
    GX_Vertex2((float)x, (float)(height + y));
    GX_End();
}


