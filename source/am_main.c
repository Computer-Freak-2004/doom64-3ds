#include "ds.h"
#include "d_main.h"
#include "p_local.h"
#include "r_local.h"
#include "m_fixed.h"
#include "tables.h"
#include "g_game.h"
#include "z_zone.h"

// automap flags

enum
{
    AF_CONTROL  = 1
};

// automap vars

int             amCheating      = 0;        //villsa: no longer static..
dboolean        automapactive   = false;   // stays false: the main view is never replaced
dboolean        am_bottom       = false;   // map permanently on the bottom screen
int             am_zoomstep     = 2;       // 0 = whole level, 1 = far, 2 = medium, 3 = near (saved in settings.cfg)
static fixed_t  am_steps[4];               // map scale of the four zoom steps

// scale on entry
#define INITSCALEMTOF   (.2*FRACUNIT)
// how much the automap moves window per tic in frame-buffer coordinates
// moves 140 pixels in 1 second
#define F_PANINC        8
// how much zoom-in per tic
// goes to 2x in 1 second
#define M_ZOOMIN        ((int)(1.05f*FRACUNIT))
// how much zoom-out per tic
// pulls out to 0.5x in 1 second
#define M_ZOOMOUT       ((int)(FRACUNIT/1.05f))


// translates between frame-buffer and map distances
#define FTOM(x)         FixedMul(((x)<<16),scale_ftom)
#define MTOF(x)         (FixedMul((x),scale_mtof)>>16)
// translates between frame-buffer and map coordinates
#define CXMTOF(x)       (f_x + MTOF((x)-m_x))
#define CYMTOF(y)       (f_y + (f_h - MTOF((y)-m_y)))

typedef struct
{
    fixed_t x, y;
} mpoint_t;

typedef struct
{
    int x, y;
} fpoint_t;

typedef struct
{
    fpoint_t a, b;
} fline_t;

typedef struct
{
    mpoint_t a, b;
} mline_t;

typedef struct
{
    fixed_t slp, islp;
} islope_t;

// location of window on screen
static int  f_x;
static int  f_y;

// size of window on screen
static int  f_w;
static int  f_h;

static mpoint_t m_paninc;       // how far the window pans each tic (map coords)
static fixed_t mtof_zoommul;    // how far the window zooms each tic (map coords)
static fixed_t ftom_zoommul;    // how far the window zooms each tic (fb coords)

static fixed_t m_x, m_y;        // LL x,y window location on the map (map coords)
static fixed_t m_x2, m_y2;      // UR x,y window location on the map (map coords)

// width/height of window on map (map coords)
static fixed_t  m_w;
static fixed_t  m_h;

// used by MTOF to scale from map-to-frame-buffer coords
static fixed_t scale_mtof = (fixed_t)INITSCALEMTOF;
// used by FTOM to scale from frame-buffer-to-map coords (=1/scale_mtof)
static fixed_t scale_ftom;

// old location used by the Follower routine
static mpoint_t f_oldloc;

static player_t *plr = NULL;    // the player represented by an arrow
static dboolean stopped = true;

// The walls are kept in map units relative to the middle of the level (smaller numbers
// for the float math of the GPU) and only rebuilt when they change (see AM_UpdateWalls).
static fixed_t  am_origin_x, am_origin_y;
int             am_newwalls = 0;            // set by the renderer (r_bsp.c)
static int      am_walls_force = 1;         // rebuild at the next frame
static fixed_t  am_walls_scale = 0;         // zoom of the built walls
static int      am_walls_all = -1;          // Computer Map or cheat when they were built
static int      am_walls_time = -1000;      // leveltime of the last check for new walls
static int*     am_wallnum = NULL;          // per line: its wall on the map, -1 = not shown
static byte*    am_wallcolor = NULL;        // per line: color of its wall


//
// AM_ActivateNewScale()
//
// Changes the map scale after zooming or translating
//

static void AM_ActivateNewScale(void)
{
    m_x += m_w/2;
    m_y += m_h/2;
    m_w = FTOM(f_w);
    m_h = FTOM(f_h);
    m_x -= m_w/2;
    m_y -= m_h/2;
    m_x2 = m_x + m_w;
    m_y2 = m_y + m_h;
}

//
// AM_ComputeZoomSteps()
//
// Four zoom steps. Far, medium and near are fixed, the same in every level, each showing the map
// 5/3 times larger than the one before (about 4500 x 3400, 2700 x 2000 and 1600 x 1200 map
// units on the 320x240 screen). Before them comes the whole level, which depends on the level
// size (in a small level at most 3/5 of far, so it stays a step of its own).
//

static void AM_ComputeZoomSteps(void)
{
    fixed_t min_x = INT_MAX, max_x = -INT_MAX;
    fixed_t min_y = INT_MAX, max_y = -INT_MAX;
    fixed_t fit_w, fit_h, fit_scale;
    int i;

    am_steps[1] = 0x1200;   // far
    am_steps[2] = 0x1E00;   // medium (default)
    am_steps[3] = 0x3200;   // near

    // bounding box of the level
    for(i = 0; i < numvertexes; i++)
    {
        min_x = MIN(min_x, vertexes[i].x);
        max_x = MAX(max_x, vertexes[i].x);
        min_y = MIN(min_y, vertexes[i].y);
        max_y = MAX(max_y, vertexes[i].y);
    }

    // scale at which the whole level fits on the screen
    fit_w = FixedDiv(f_w << FRACBITS, max_x - min_x);
    fit_h = FixedDiv(f_h << FRACBITS, max_y - min_y);
    fit_scale = MIN(fit_w, fit_h);

    am_steps[0] = MIN(fit_scale, am_steps[1] * 3 / 5);   // whole level

    am_origin_x = min_x / 2 + max_x / 2;
    am_origin_y = min_y / 2 + max_y / 2;
}

//
// AM_DoFollowPlayer()
//
// Turn on follow mode - the map scrolls opposite to player motion
//

static void AM_DoFollowPlayer(void)
{
    if(f_oldloc.x != plr->mo->x || f_oldloc.y != plr->mo->y)
    {
        m_x = FTOM(MTOF(plr->mo->x + (quakeviewx >> 7))) - m_w/2;
        m_y = FTOM(MTOF(plr->mo->y + quakeviewy)) - m_h/2;
        m_x2 = m_x + m_w;
        m_y2 = m_y + m_h;
        f_oldloc.x = plr->mo->x;
        f_oldloc.y = plr->mo->y;
    }
}

//
// AM_SpecialColor
// Everything that needs a key gets the color of the key (doors, switches and other lines),
// other doors their own color, other specials stay yellow.
//

static int AM_SpecialColor(int special)
{
    if(special & MLU_BLUE)   return 8;
    if(special & MLU_YELLOW) return 9;
    if(special & MLU_RED)    return 10;

    switch(SPECIALMASK(special))
    {
    case 1: case 2: case 3: case 4: case 16:
    case 108: case 109: case 110: case 117: case 118:
        return 7;
    }

    return 5;
}

//
// AM_DrawWalls
//

// Color of the wall of a line, 0 = not shown
static int AM_WallColor(line_t* line, dboolean all)
{
    if(line->flags & ML_DONTDRAW)
        return 0;

    if(!(line->flags & ML_MAPPED) && !all)
        return 0;

    if(all && !(line->flags & ML_MAPPED))
        return 4;

    if(line->flags & ML_SECRET)
        return 2;

    if(line->special)
        return AM_SpecialColor(line->special);

    if(!(line->flags & ML_TWOSIDED))
        return 2;

    return 3;
}

// All walls again (between I_MapWallsBegin and I_MapWallsEnd)
static void AM_DrawWalls(void)
{
    int i;
    dboolean all = (plr->powers[pw_allmap] || amCheating);

    for(i = 0; i < numlines; i++)
    {
        line_t* line = &lines[i];
        int c = AM_WallColor(line, all);

        am_wallnum[i] = -1;
        am_wallcolor[i] = (byte)c;

        if(!c)
            continue;

        am_wallnum[i] = I_AddMapWall(line->v1->x - am_origin_x, line->v1->y - am_origin_y,
            line->v2->x - am_origin_x, line->v2->y - am_origin_y, c);
    }
}

// Newly seen walls are added and changed colors set, without building all walls again
// (that took several ms in big levels and was felt as a short hang)
static void AM_SyncWalls(void)
{
    int i;
    dboolean all = (plr->powers[pw_allmap] || amCheating);

    for(i = 0; i < numlines; i++)
    {
        line_t* line = &lines[i];
        int c = AM_WallColor(line, all);

        if(!c || c == am_wallcolor[i])
            continue;

        if(am_wallnum[i] < 0)
        {
            am_wallnum[i] = I_AppendMapWall(line->v1->x - am_origin_x, line->v1->y - am_origin_y,
                line->v2->x - am_origin_x, line->v2->y - am_origin_y, c);
        }
        else
            I_MapWallColor(am_wallnum[i], c);

        am_wallcolor[i] = (byte)c;
    }
}

//
// AM_UpdateWalls
// Every frame: the walls are rebuilt when the zoom, the Computer Map or the cheat changed,
// newly seen walls are added, and the GPU gets the view of this frame (position, angle,
// zoom). Before, all walls were turned and clipped on the CPU every second tic while
// moving, which made the frames uneven with the whole level shown.
//

void AM_UpdateWalls(void)
{
    int all;
    fixed_t vx, vy;
    angle_t va;
    float s, c, sn, ox, oy, cx, cy, qx, qy;
    float m[6];

    if(!am_bottom || !plr || !plr->mo)
        return;

    all = (plr->powers[pw_allmap] || amCheating) ? 1 : 0;

    if(!am_wallnum)
        return;

    // zoom, Computer Map or cheat changed: all walls again
    if(am_walls_force || am_walls_scale != scale_mtof || am_walls_all != all)
    {
        // waits while the free buffer may still be used by the GPU (next frame)
        if(I_MapWallsBegin(scale_mtof))
        {
            AM_DrawWalls();
            I_MapWallsEnd();
            am_walls_force = 0;
            am_newwalls = 0;
            am_walls_scale = scale_mtof;
            am_walls_all = all;
            am_walls_time = leveltime;
        }
    }
    // Newly seen walls: added every 4 tics (while exploring, new walls are seen in almost
    // every frame)
    else if(am_newwalls && (leveltime - am_walls_time >= 4 || leveltime < am_walls_time))
    {
        AM_SyncWalls();
        am_newwalls = 0;
        am_walls_time = leveltime;
    }

    // the view: the player at the last tic (30 Hz). The interpolated camera of the 3D view
    // was smoother, but on the slow screens of the 3DS that looked too fast and blurry.
    vx = plr->mo->x;
    vy = plr->mo->y;
    va = plr->mo->angle;

    // screen = middle + scale * (rotated (p - view)), y downward; pixel centers at +0.5
    va = ANG90 - va;
    s = (float)scale_mtof / 65536.0f;
    c = (float)finecosine[va >> ANGLETOFINESHIFT] / 65536.0f;
    sn = (float)finesine[va >> ANGLETOFINESHIFT] / 65536.0f;
    ox = (float)(vx - am_origin_x) / 65536.0f;
    oy = (float)(vy - am_origin_y) / 65536.0f;
    cx = (float)f_x + (float)(f_w / 2) + 0.5f;
    cy = (float)f_y + (float)(f_h / 2) + 0.5f;

    // earthquakes shake the map, along the screen (as before: quakeviewx >> 7, quakeviewy)
    qx = (float)(quakeviewx >> 7) / 65536.0f;
    qy = (float)quakeviewy / 65536.0f;

    m[0] = s * c;
    m[1] = -s * sn;
    m[2] = cx - s * (c * ox - sn * oy) - s * qx;
    m[3] = -s * sn;
    m[4] = -s * c;
    m[5] = cy + s * (sn * ox + c * oy) + s * qy;
    I_SetMapView(m);
}

//
// AM_DrawTriangle
//

static void AM_DrawTriangle(fixed_t x, fixed_t y, angle_t angle, int c, int filled)
{
    // in map units like the walls, the GPU turns them with the walls (see AM_UpdateWalls)
    I_AddMapThing(x - am_origin_x, y - am_origin_y, finecosine[angle >> ANGLETOFINESHIFT],
        finesine[angle >> ANGLETOFINESHIFT], filled, c);
}

//
// AM_DrawThings
//

static void AM_DrawThings(void)
{
    mobj_t* m;
    // Only things on the screen: the GPU would clip the others, but building them cost
    // more than the old clipping with near zoom. The screen fits in a circle of 200 pixels
    // around the player (half the diagonal of 320x240), plus the size of a thing.
    // (in whole map units: differences of fixed point values could overflow)
    int range = (FixedDiv(200 << FRACBITS, scale_mtof) >> FRACBITS) + 32;
    int vx = plr->mo->x >> FRACBITS;
    int vy = plr->mo->y >> FRACBITS;

    for(m = mobjhead.next; m != &mobjhead; m = m->next)
    {
        int c;

        if(m->type == MT_PLAYER || m->flags & (MF_NOSECTOR|MF_RENDERLASER))
            continue;

        if(D_abs((m->x >> FRACBITS) - vx) > range || D_abs((m->y >> FRACBITS) - vy) > range)
            continue;

        if(m->flags & (MF_SHOOTABLE|MF_MISSILE))
            c = 2;
        else
            c = 6;

        // with the whole level or far zoom a thing is only a few pixels: filled (cheaper)
        AM_DrawTriangle(m->x, m->y, m->angle, c, am_zoomstep <= 1);
    }
}

//
// AM_DrawPlayer
//

static void AM_DrawPlayer(player_t* player)
{
    angle_t angle;
    fixed_t x, y;

    angle = player->mo->angle;
    x = player->mo->x;
    y = player->mo->y;

    // Color 1 (green), always. The DS version drew color 0 (invisible here) every
    // 4th frame, which made the arrow blink; with the map redrawn once per tic
    // that looked like flickering while moving.
    AM_DrawTriangle(x, y, angle, 1, 0);
}

//
// AM_Stop
//

void AM_Stop(void)
{
    automapactive = false;
    am_bottom = false;
    I_ClearSubBG();
}

//
// AM_Start
//

void AM_Start(void)
{
    int pnum;

    I_SetSubPalette(0, 0, 0, 0);
    I_SetSubPalette(1, 0, 0xFF, 0);
    I_SetSubPalette(2, 0xA4, 0, 0);
    I_SetSubPalette(3, 0x8A, 0x5C, 0x30);
    I_SetSubPalette(4, 0x80, 0x80, 0x80);
    I_SetSubPalette(5, 0xCC, 0xCC, 0x00);
    I_SetSubPalette(6, 0x33, 0x73, 0xB3);
    I_SetSubPalette(7, 0xFF, 0x80, 0x00);   // door
    I_SetSubPalette(8, 0x40, 0x80, 0xFF);   // needs the blue key (doors, switches, ...)
    I_SetSubPalette(9, 0xFF, 0xFF, 0x00);   // needs the yellow key (brighter than the other specials)
    I_SetSubPalette(10, 0xFF, 0x30, 0x30);  // needs the red key
    
    stopped = false;
    automapactive = false;
    am_bottom = true;
    
    // find player to center on initially
    if(!playeringame[pnum = consoleplayer])
    {
        for(pnum = 0; pnum < MAXPLAYERS; pnum++)
        {
            if(playeringame[pnum])
                break;
        }
    }
    
    plr = &players[pnum];

    f_oldloc.x = INT_MAX;

    m_paninc.x = m_paninc.y = 0;
    ftom_zoommul = FRACUNIT;
    mtof_zoommul = FRACUNIT;

    f_x = f_y = 0;
    // the map fills the bottom screen (320x240)
    f_w = 320;
    f_h = 240;

    AM_ComputeZoomSteps();
    scale_mtof = am_steps[am_zoomstep];

    am_walls_force = 1;
    I_ClearSubBG();

    // per line: its wall on the map (freed with the level)
    am_wallnum = Z_Malloc(sizeof(int) * numlines, PU_LEVEL, (void**)&am_wallnum);
    am_wallcolor = Z_Malloc(numlines, PU_LEVEL, (void**)&am_wallcolor);

    scale_ftom = FixedDiv(FRACUNIT, scale_mtof);
    m_w = FTOM(f_w);
    m_h = FTOM(f_h);
}

//
// Map on/off (touch button). While the map is off, nothing of it is built or drawn.
//

int am_visible = 1;

//
// AM_Responder
//

dboolean AM_Responder(event_t* ev)
{
    if(ev->type == ev_btndown && (ev->data & DKEY_MAPTOGGLE))
    {
        buttons &= ~DKEY_MAPTOGGLE;
        am_visible ^= 1;
        am_walls_force = 1;     // the walls were cleared while the map was off
        return true;
    }

    // The map zoom button (Select by default) only cycles the map zoom
    // (whole level / far / medium / near); the main view and player controls are left untouched.
    if(ev->type == ev_btndown && (ev->data & m_bindmask[ACT_MAPZOOM]))
    {
        buttons &= ~m_bindmask[ACT_MAPZOOM];

        if(am_bottom)
        {
            am_zoomstep = (am_zoomstep + 1) % 4;
            scale_mtof = am_steps[am_zoomstep];

            scale_ftom = FixedDiv(FRACUNIT, scale_mtof);
            AM_ActivateNewScale();
            f_oldloc.x = INT_MAX;
        }

        return true;
    }

    return false;
}

//
// AM_Ticker()
//
// Updates on gametic - enter follow mode, zoom, or change map location
//

void AM_Ticker(void)
{
    if(!am_bottom)
        return;

    m_w = FTOM(f_w);
    m_h = FTOM(f_h);

    AM_DoFollowPlayer();
}

//
// AM_Drawer
//

// The player arrow and the things, every frame after I_RefreshBG (in map units: they are
// turned with the walls by the GPU, so building them is cheap)
void AM_Drawer(void)
{
    if(!am_bottom || !plr || !plr->mo)
        return;

    I_MapMarksBegin();
    AM_DrawPlayer(plr);

    if(plr->powers[pw_allmap] || amCheating)
        AM_DrawThings();

    I_MapMarksEnd();
}

