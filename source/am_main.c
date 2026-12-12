#include "ds.h"
#include "d_main.h"
#include "p_local.h"
#include "r_local.h"
#include "m_fixed.h"
#include "tables.h"
#include "g_game.h"

// automap flags

enum
{
    AF_CONTROL  = 1
};

// automap vars

int             amCheating      = 0;        //villsa: no longer static..
dboolean        automapactive   = false;   // stays false: the main view is never replaced
dboolean        am_bottom       = false;   // map permanently on the bottom screen
static int      am_zoomstep     = 1;       // 0 = far, 1 = medium, 2 = near
static fixed_t  am_steps[3];               // map scale of the three zoom steps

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

// based on level size
static fixed_t  min_x;
static fixed_t  min_y;
static fixed_t  max_x;
static fixed_t  max_y;

static fixed_t  max_w;          // max_x-min_x,
static fixed_t  max_h;          // max_y-min_y

// based on player size
static fixed_t  min_w;
static fixed_t  min_h;


static fixed_t  min_scale_mtof; // used to tell when to stop zooming out
static fixed_t  max_scale_mtof; // used to tell when to stop zooming in

// used by MTOF to scale from map-to-frame-buffer coords
static fixed_t scale_mtof = (fixed_t)INITSCALEMTOF;
// used by FTOM to scale from frame-buffer-to-map coords (=1/scale_mtof)
static fixed_t scale_ftom;

// old location used by the Follower routine
static mpoint_t f_oldloc;

static player_t *plr = NULL;    // the player represented by an arrow
static dboolean stopped = true;

static byte     am_flags = 0;   // action flags for automap. Mostly for controls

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
// AM_MinOutWindowScale()
//
// Set the window scale to the maximum size
//

static void AM_MinOutWindowScale()
{
    scale_mtof = min_scale_mtof;
    scale_ftom = FixedDiv(FRACUNIT, scale_mtof);
    AM_ActivateNewScale();
}

//
// AM_MaxOutWindowScale(void)
//
// Set the window scale to the minimum size
//

static void AM_MaxOutWindowScale(void)
{
    scale_mtof = max_scale_mtof;
    scale_ftom = FixedDiv(FRACUNIT, scale_mtof);
    AM_ActivateNewScale();
}

//
// AM_rotate()
//
// Rotation in 2D.
// Used to rotate player arrow line character.
//
// Passed the coordinates of a point, and an angle
// Returns the coordinates rotated by the angle
//
// CPhipps - made static & enhanced for automap rotation

static void AM_Rotate(fixed_t* x,  fixed_t* y, angle_t a, fixed_t xorig, fixed_t yorig)
{
    fixed_t tmpx;

    tmpx =
        FixedMul(*x - xorig,finecosine[a>>ANGLETOFINESHIFT])
        - FixedMul(*y - yorig,finesine[a>>ANGLETOFINESHIFT]);

    *y = yorig +
        FixedMul(*x - xorig,finesine[a>>ANGLETOFINESHIFT])
        + FixedMul(*y - yorig,finecosine[a>>ANGLETOFINESHIFT]);

    *x = tmpx + xorig;
}

//
// AM_FindMinMaxBoundaries()
//
// Determines bounding box of all vertices,
// sets global variables controlling zoom range.
//

static void AM_FindMinMaxBoundaries(void)
{
    int i;
    fixed_t a;
    fixed_t b;

    min_x = min_y =  INT_MAX;
    max_x = max_y = -INT_MAX;

    for(i = 0; i < numvertexes; i++)
    {
        if(vertexes[i].x < min_x)
            min_x = vertexes[i].x;
        else if (vertexes[i].x > max_x)
            max_x = vertexes[i].x;

        if(vertexes[i].y < min_y)
            min_y = vertexes[i].y;
        else if (vertexes[i].y > max_y)
            max_y = vertexes[i].y;
    }

    max_w = max_x - min_x;
    max_h = max_y - min_y;

    min_w = 2 * PLAYERRADIUS;
    min_h = 2 * PLAYERRADIUS;

    a = FixedDiv(f_w << FRACBITS, max_w);
    b = FixedDiv(f_h << FRACBITS, max_h);

    min_scale_mtof = a < b ? a : b;
    max_scale_mtof = FixedDiv(f_h << FRACBITS, 2 * PLAYERRADIUS);
}

//
// AM_ComputeZoomSteps()
//
// Three zoom steps that always differ from each other, whatever the level size:
// far = the whole level fits, near = fixed close-up, medium = default view
// (clamped so that it lies clearly between far and near).
//

static void AM_ComputeZoomSteps(void)
{
    fixed_t far_s = min_scale_mtof;
    fixed_t near_s = 0x2800;
    fixed_t med_s = 0x1200;

    if(far_s * 3 > max_scale_mtof)
        far_s = max_scale_mtof / 3;

    if(near_s < far_s * 3)
        near_s = far_s * 3;
    if(near_s > max_scale_mtof)
        near_s = max_scale_mtof;

    if(med_s < far_s * 3 / 2)
        med_s = far_s * 3 / 2;
    if(med_s > near_s * 2 / 3)
        med_s = near_s * 2 / 3;

    am_steps[0] = far_s;
    am_steps[1] = med_s;
    am_steps[2] = near_s;
}

//
// AM_ChangeWindowLoc()
//
// Moves the map window by the global variables m_paninc.x, m_paninc.y
//

static void AM_ChangeWindowLoc(void)
{
    if(m_paninc.x || m_paninc.y)
    {
        f_oldloc.x = INT_MAX;
    }

    m_x += m_paninc.x;
    m_y += m_paninc.y;

    if(m_x + m_w/2 > max_x)
        m_x = max_x - m_w/2;
    else if (m_x + m_w/2 < min_x)
        m_x = min_x - m_w/2;

    if(m_y + m_h/2 > max_y)
        m_y = max_y - m_h/2;
    else if(m_y + m_h/2 < min_y)
        m_y = min_y - m_h/2;

    m_x2 = m_x + m_w;
    m_y2 = m_y + m_h;
}

//
// AM_changeWindowScale()
//
// Automap zooming
//
// Passed nothing, returns nothing
//
static void AM_ChangeWindowScale(void)
{
    // Change the scaling multipliers
    scale_mtof = FixedMul(scale_mtof, mtof_zoommul);
    scale_ftom = FixedDiv(FRACUNIT, scale_mtof);

    if(scale_mtof < min_scale_mtof)
        AM_MinOutWindowScale();
    else if(scale_mtof > max_scale_mtof)
        AM_MaxOutWindowScale();
    else
        AM_ActivateNewScale();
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
// AM_ClipMline()
//
// Automap clipping of lines.
//
// Based on Cohen-Sutherland clipping algorithm but with a slightly
// faster reject and precalculated slopes. If the speed is needed,
// use a hash algorithm to handle the common cases.
//
// Passed the line's coordinates on map and in the frame buffer performs
// clipping on them in the lines frame coordinates.
// Returns true if any part of line was not clipped
//

static dboolean ITCM_CODE AM_ClipMline(mline_t* ml, fline_t* fl)
{
    register int outcode1 = 0;
    register int outcode2 = 0;
    register int outside;
    fpoint_t tmp;
    int dx;
    int dy;

    enum
    {
        LEFT    =1,
        RIGHT   =2,
        BOTTOM  =4,
        TOP     =8
    };

#define DOOUTCODE(oc, mx, my)                   \
    (oc) = 0;                                   \
    if((my) < f_y) (oc) |= TOP;                 \
    else if((my) >= f_y + f_h) (oc) |= BOTTOM;  \
    if((mx) < f_x) (oc) |= LEFT;                \
    else if((mx) >= f_x + f_w) (oc) |= RIGHT;


    // do trivial rejects and outcodes
    if(ml->a.y > m_y2)
        outcode1 = TOP;
    else if(ml->a.y < m_y)
        outcode1 = BOTTOM;

    if(ml->b.y > m_y2)
        outcode2 = TOP;
    else if(ml->b.y < m_y)
        outcode2 = BOTTOM;

    if(outcode1 & outcode2)
        return false; // trivially outside

    if(ml->a.x < m_x)
        outcode1 |= LEFT;
    else if(ml->a.x > m_x2)
        outcode1 |= RIGHT;

    if(ml->b.x < m_x)
        outcode2 |= LEFT;
    else if (ml->b.x > m_x2)
        outcode2 |= RIGHT;

    if(outcode1 & outcode2)
        return false; // trivially outside

    // transform to frame-buffer coordinates.
    fl->a.x = CXMTOF(ml->a.x);
    fl->a.y = CYMTOF(ml->a.y);
    fl->b.x = CXMTOF(ml->b.x);
    fl->b.y = CYMTOF(ml->b.y);

    DOOUTCODE(outcode1, fl->a.x, fl->a.y);
    DOOUTCODE(outcode2, fl->b.x, fl->b.y);

    if(outcode1 & outcode2)
        return false;

    while(outcode1 | outcode2)
    {
        // may be partially inside box
        // find an outside point
        if(outcode1)
            outside = outcode1;
        else
            outside = outcode2;

        // clip to each side
        if(outside & TOP)
        {
            dy = fl->a.y - fl->b.y;
            dx = fl->b.x - fl->a.x;
            tmp.x = fl->a.x + div32(dx*(fl->a.y), dy);
            tmp.y = f_y;
        }
        else if(outside & BOTTOM)
        {
            dy = fl->a.y - fl->b.y;
            dx = fl->b.x - fl->a.x;
            tmp.x = fl->a.x + div32(dx*(fl->a.y-(f_y+f_h)), dy);
            tmp.y = f_y + f_h-1;
        }
        else if(outside & RIGHT)
        {
            dy = fl->b.y - fl->a.y;
            dx = fl->b.x - fl->a.x;
            tmp.y = fl->a.y + div32(dy*(f_x+f_w-1 - fl->a.x), dx);
            tmp.x = f_x + f_w-1;
        }
        else if(outside & LEFT)
        {
            dy = fl->b.y - fl->a.y;
            dx = fl->b.x - fl->a.x;
            tmp.y = fl->a.y + div32(dy*(f_x-fl->a.x), dx);
            tmp.x = f_x;
        }

        if(outside == outcode1)
        {
            fl->a = tmp;
            DOOUTCODE(outcode1, fl->a.x, fl->a.y);
        }
        else
        {
            fl->b = tmp;
            DOOUTCODE(outcode2, fl->b.x, fl->b.y);
        }

        if(outcode1 & outcode2)
            return false; // trivially outside
    }

    return true;
}
#undef DOOUTCODE

//
// AM_DrawLine
//

static fline_t fl DTCM_DATA;

static void ITCM_CODE AM_DrawLine(mline_t* ml, int c)
{
    if(!AM_ClipMline(ml, &fl))
        return;

    I_AddMapLine(fl.a.x, fl.a.y, fl.b.x, fl.b.y, c);
}

//
// AM_SpecialColor
// Doors get their own colours (key doors by key), other specials stay yellow.
//

static int AM_SpecialColor(int special)
{
    switch(SPECIALMASK(special))
    {
    case 1: case 2: case 3: case 4: case 16:
    case 108: case 109: case 110: case 117: case 118:
        if(special & MLU_BLUE)   return 8;
        if(special & MLU_YELLOW) return 9;
        if(special & MLU_RED)    return 10;
        return 7;
    }

    return 5;
}

//
// AM_DrawWalls
//

static mline_t l DTCM_DATA;

static void AM_DrawWalls(void)
{
    int i;
    line_t* line;

    for(i = 0; i < numlines; i++)
    {
        byte c = 0;

        line = &lines[i];

        if(line->flags & ML_DONTDRAW)
            continue;

        l.a.x = line->v1->x;
        l.a.y = line->v1->y;
        l.b.x = line->v2->x;
        l.b.y = line->v2->y;

        AM_Rotate(&l.a.x, &l.a.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);
        AM_Rotate(&l.b.x, &l.b.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);

        if(line->flags & ML_MAPPED || plr->powers[pw_allmap] || amCheating)
        {
            c = 3;

            if((plr->powers[pw_allmap] || amCheating) && !(line->flags & ML_MAPPED))
                c = 4;
            else if(line->flags & ML_SECRET)
                c = 2;
            else if(line->special)
                c = AM_SpecialColor(line->special);
            else if(!(line->flags & ML_TWOSIDED))
                c = 2;

            AM_DrawLine(&l, c);
        }
    }
}

//
// AM_DrawTriangle
//

static void AM_DrawTriangle(fixed_t x, fixed_t y, angle_t angle, int c)
{
    l.a.x = (dcos(angle) << 5) + x;
    l.a.y = (dsin(angle) << 5) + y;
    l.b.x = (dcos(angle + 0xA0000000) << 5) + x;
    l.b.y = (dsin(angle + 0xA0000000) << 5) + y;
    AM_Rotate(&l.a.x, &l.a.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);
    AM_Rotate(&l.b.x, &l.b.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);
    AM_DrawLine(&l, c);
    l.a.x = l.b.x;
    l.a.y = l.b.y;
    l.b.x = (dcos(angle + 0x60000000) << 5) + x;
    l.b.y = (dsin(angle + 0x60000000) << 5) + y;
    AM_Rotate(&l.b.x, &l.b.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);
    AM_DrawLine(&l, c);
    l.a.x = l.b.x;
    l.a.y = l.b.y;
    l.b.x = (dcos(angle) << 5) + x;
    l.b.y = (dsin(angle) << 5) + y;
    AM_Rotate(&l.b.x, &l.b.y, ANG90 - plr->mo->angle, plr->mo->x, plr->mo->y);
    AM_DrawLine(&l, c);
}

//
// AM_DrawThings
//

static void AM_DrawThings(void)
{
    mobj_t* m;
    
    for(m = mobjhead.next; m != &mobjhead; m = m->next)
    {
        int c;

        if(m->type == MT_PLAYER || m->flags & (MF_NOSECTOR|MF_RENDERLASER))
            continue;

        if(m->flags & (MF_SHOOTABLE|MF_MISSILE))
            c = 2;
        else
            c = 6;

        AM_DrawTriangle(m->x, m->y, m->angle, c);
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
    AM_DrawTriangle(x, y, angle, 1);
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
    I_SetSubPalette(8, 0x40, 0x80, 0xFF);   // blue key door
    I_SetSubPalette(9, 0xFF, 0xE0, 0x00);   // yellow key door
    I_SetSubPalette(10, 0xFF, 0x30, 0x30);  // red key door
    
    stopped = false;
    automapactive = false;
    am_bottom = true;
    am_zoomstep = 1;
    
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

    AM_FindMinMaxBoundaries();

    AM_ComputeZoomSteps();
    scale_mtof = am_steps[am_zoomstep];

    scale_ftom = FixedDiv(FRACUNIT, scale_mtof);
    m_w = FTOM(f_w);
    m_h = FTOM(f_h);
}

//
// Map on/off (touch button). While the map is off, nothing of it is built or drawn.
//

int am_visible = 1;
static int am_force = 1;        // redraw at the next opportunity

//
// AM_Responder
//

dboolean AM_Responder(event_t* ev)
{
    if(ev->type == ev_btndown && (ev->data & DKEY_MAPTOGGLE))
    {
        buttons &= ~DKEY_MAPTOGGLE;
        am_visible ^= 1;
        am_force = 1;
        return true;
    }

    // The map zoom button (Select by default) only cycles the map zoom
    // (far / medium / near); the main view and player controls are left untouched.
    if(ev->type == ev_btndown && (ev->data & m_bindmask[ACT_MAPZOOM]))
    {
        buttons &= ~m_bindmask[ACT_MAPZOOM];

        if(am_bottom)
        {
            am_zoomstep = (am_zoomstep + 1) % 3;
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

//
// AM_NeedRedraw
// The map only changes when position, view angle or zoom change
// (or occasionally, because of newly discovered walls / items).
//

dboolean AM_NeedRedraw(void)
{
    static fixed_t lx, ly, ls;
    static angle_t la;
    static int lt = -1000;
    dboolean changed;

    if(!am_bottom || !plr || !plr->mo)
        return false;

    changed = am_force || (lx != plr->mo->x || ly != plr->mo->y || la != plr->mo->angle ||
               ls != scale_mtof || leveltime < lt || (leveltime - lt) >= 15);

    if(changed)
    {
        am_force = 0;
        lx = plr->mo->x;
        ly = plr->mo->y;
        la = plr->mo->angle;
        ls = scale_mtof;
        lt = leveltime;
    }

    return changed;
}

void AM_Drawer(void)
{
    if(!am_bottom || !plr)
        return;

    AM_DrawWalls();
    AM_DrawPlayer(plr);

    if(plr->powers[pw_allmap] || amCheating)
        AM_DrawThings();
}

