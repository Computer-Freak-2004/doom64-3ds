#include <math.h>

#include "m_fixed.h"
#include "tables.h"
#include "r_local.h"
#include "z_zone.h"
#include "w_wad.h"
#include "p_local.h"
#include "d_main.h"

// render view globals
fixed_t         viewx;
fixed_t         viewy;
fixed_t         viewz;
angle_t         viewangle;
angle_t         viewpitch;
fixed_t         quakeviewx;
fixed_t         quakeviewy;
angle_t         viewangleoffset;
fixed_t         viewsin[2];
fixed_t         viewcos[2];
int             frametic = 0;
int             r_newtic = 1;
// per eye (2D only uses [0]); 4-byte aligned for the word-wise scan in r_bsp.c
byte            occludeBuffer[2][SCREENWIDTH] __attribute__((aligned(4)));
uint32_t        occludeMask[2][SCREENWIDTH];      // covered sub-slots (32) of each column
fixed_t         r_stereo_eye = 0;

// sprite info globals
spritedef_t     *spriteinfo;

// gfx texture globals
int             t_start;
int             t_end;
int             numtextures;
int             swx_start;

// gfx sprite globals
int             s_start;
int             s_end;
int             numgfxsprites;
short           *spriteoffset;
short           *spritetopoffset;
short           *spritewidth;
short           *spriteheight;
byte            *spritetiles;
short           **spritetilelist;

// gfx img globals
int             g_start;
int             g_end;
int             numgfximgs;

extern int bsptic;
extern int rendertic;

//
// _SlopeDiv / _R_PointToAngle
// C replacement for the ARM assembly routines (d_base.s)
//

static int _SlopeDiv(unsigned num, unsigned den)
{
    unsigned ans;

    if(den <= 512)
        return SLOPERANGE;

    ans = (num << 3) / (den >> 8);

    return (ans <= SLOPERANGE) ? (int)ans : SLOPERANGE;
}

angle_t _R_PointToAngle(fixed_t x, fixed_t y)
{
    if(!x && !y)
        return 0;

    if(x >= 0)
    {
        if(y >= 0)
        {
            if(x > y)
                return tantoangle[_SlopeDiv(y, x)];

            return (ANG90 - 1) - tantoangle[_SlopeDiv(x, y)];
        }

        y = -y;

        if(x > y)
            return -tantoangle[_SlopeDiv(y, x)];

        return ANG270 + tantoangle[_SlopeDiv(x, y)];
    }

    x = -x;

    if(y >= 0)
    {
        if(x > y)
            return (ANG180 - 1) - tantoangle[_SlopeDiv(y, x)];

        return ANG90 + tantoangle[_SlopeDiv(x, y)];
    }

    y = -y;

    if(x > y)
        return ANG180 + tantoangle[_SlopeDiv(y, x)];

    return (ANG270 - 1) - tantoangle[_SlopeDiv(x, y)];
}

//
// R_PointToAngle2
//
angle_t R_PointToAngle2(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    return _R_PointToAngle(x2 - x1, y2 - y1);
}

//
// R_PointToPitch
//

angle_t R_PointToPitch(fixed_t z1, fixed_t z2, fixed_t dist)
{
    return R_PointToAngle2(0, z1, dist, z2);
}

//
// R_PointOnSide
// Traverse BSP (sub) tree,
// check point against partition plane.
// Returns side 0 (front) or 1 (back).
//

int PUREFUNC R_PointOnSide(fixed_t x, fixed_t y, node_t* node)
{
    fixed_t	dx;
    fixed_t	dy;
    fixed_t	left;
    fixed_t	right;
    
    if(!node->dx)
    {
        if(x <= node->x)
            return node->dy > 0;
        
        return node->dy < 0;
    }
    if(!node->dy)
    {
        if(y <= node->y)
            return node->dx < 0;
        
        return node->dx > 0;
    }
    
    dx = (x - node->x);
    dy = (y - node->y);
    
    left = F2INT(node->dy) * F2INT(dx);
    right = F2INT(dy) * F2INT(node->dx);
    
    if(right < left)
    {
        // front side
        return 0;
    }

    // back side
    return 1;
}

//
// R_PointInSubsector
//

subsector_t* R_PointInSubsector(fixed_t x, fixed_t y)
{
    node_t*	node;
    int		side;
    int		nodenum;
    
    // single subsector is a special case
    if (!numnodes)
        return subsectors;
    
    nodenum = numnodes-1;
    
    while (!(nodenum & NF_SUBSECTOR))
    {
        node = &nodes[nodenum];
        side = R_PointOnSide (x, y, node);
        nodenum = node->children[side];
    }
    
    return &subsectors[nodenum & ~NF_SUBSECTOR];
}

//
// R_AddLasers
//
// A laser has one marker (at the hit point of the beam) and was only drawn when the
// subsector of this marker was visible. A beam whose end lies behind a wall or outside
// the view was therefore missing completely. All active lasers are added here; the
// depth test hides the parts that are covered.
//

static void R_AddLasers(void)
{
    thinker_t* th;

    for(th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        laserthinker_t* lt;
        mobj_t* marker;
        mobj_t** v;

        if(th->function.acp1 != (actionf_p1)T_LaserThinker)
            continue;

        lt = (laserthinker_t*)th;

        if(!lt->laser || !lt->laser->marker)
            continue;

        marker = lt->laser->marker;

        // already in the list through its subsector?
        for(v = visspritelist; v < vissprite; v++)
        {
            if(*v == marker)
                break;
        }

        if(v < vissprite)
            continue;

        if(vissprite - visspritelist >= MAXSPRITES)
            return;

        *vissprite = marker;
        vissprite++;
    }
}

//
// R_RenderView
//

static void R_RenderView(player_t* player)
{
    nextssect = ssectlist;
    vissprite = visspritelist;

    // Stereoscopic 3D: r_stereo_eye is the shift of each eye; the culling has one occlusion
    // table per eye and keeps what at least one of the eyes can see
    r_stereo_eye = GX_StereoEye();

    memset(occludeBuffer, 0, sizeof(occludeBuffer));
    memset(occludeMask, 0, sizeof(occludeMask));
    skyvisible = false;

    if(devparm)
        cpuStartTiming(2);

    if(player->cameratarget != player->mo && gamemap == 33)
        R_RenderBSPNodeNoClip(numnodes - 1);
    else
        R_RenderBSPNode(numnodes - 1);

    R_AddLasers();

    if(devparm)
        bsptic = timerTicks2msec(cpuEndTiming());
}

//
// R_Init
//

void R_Init(void)
{
    int i = 0;
    int a = 0;
    double an;

    //
    // [d64] build finesine table
    //
    for(i = 0; i < (5 * FINEANGLES / 4); i++)
    {
        an = a * M_PI / (double)FINEANGLES;
        finesine[i] = (fixed_t)(sin(an) * (double)FRACUNIT);
        a += 2;
    }

    R_InitData();
}

//
// R_DrawFrame
//

void R_DrawFrame(void)
{
    static int lastfxtic = -1;
    angle_t pitch;
    angle_t angle;
    fixed_t cam_z;
    mobj_t* viewcamera;
    player_t* player;
    pspdef_t* psp;

    // Effects that must run per logic tic (30 Hz), not per frame
    r_newtic = (gametic != lastfxtic);
    lastfxtic = gametic;
    frametic = gametic;

    if(r_newtic)
        R_UpdateSectorLights();

    // vertical 73.7 degrees: at 400x240 exactly 1.25 half-width (widescreen frustum)
    GX_SetFov(73.7f);

    // widescreen frustum: lateral clip scale 0.8 = 4/5
    r_clipscale = 52429;

    if(automapactive)
    {
        GX_SetClearColor(0x1F0000);
        GX_SetFogOff();
        return;
    }
    else if(sky != NULL)
    {
        if(sky->flags & SKF_CLOUD)
            GX_SetClearColor24(sky->skycolor[1]);
        else if(sky->flags & SKF_VOID)
            GX_SetClearColor24(sky->skycolor[2]);
        else
            GX_SetClearColor(0x1F0000);

        GX_SetFog(sky->fogcolor, sky->fognear);
    }
    else
    {
        GX_SetClearColor(0x1F0000);
        GX_SetFog(0, 981);
    }

    //
    // setup view rotation/position
    //
    player = &players[consoleplayer];
    viewcamera = player->cameratarget;
    angle = (viewcamera->angle + quakeviewx) + viewangleoffset;
    pitch = viewcamera->pitch + ANG90;
    cam_z = (viewcamera == player->mo ? player->viewz : viewcamera->z) + quakeviewy;

    if(viewcamera == player->mo)
        pitch += player->recoilpitch;

    viewangle = angle;
    viewpitch = pitch;
    viewx = viewcamera->x;
    viewy = viewcamera->y;
    viewz = cam_z;

    viewsin[0]  = dsin(viewangle + ANG90);
    viewsin[1]  = dsin(viewpitch - ANG90);
    viewcos[0]  = dcos(viewangle + ANG90);
    viewcos[1]  = dcos(viewpitch - ANG90);

    if(skyvisible && sky != NULL)
        R_DrawSky();

    // Camera: position, view direction and pitch (positive = up)
    GX_Begin3D(viewx, viewy, viewz, viewangle, viewpitch - ANG90);

    D_IncValidCount();
    D_UpdateTiccmd();

    R_RenderView(player);

    if(devparm)
        cpuStartTiming(2);

    R_DrawScene();

    if(devparm)
        rendertic = timerTicks2msec(cpuEndTiming());

    for(psp = player->psprites; psp < &player->psprites[NUMPSPRITES]; psp++)
    {
        if(psp->state && player->cameratarget == player->mo)
            R_DrawPSprite(psp, player->mo->subsector->sector, player);
    }
}
