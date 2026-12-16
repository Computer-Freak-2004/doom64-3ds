//
// r_interp.c - in-between frames for 60 fps
//
// The game logic keeps running at 30 Hz. Before each tic,
// R_InterpSnapshot remembers the states (objects, sector heights, player view,
// weapon animation). When drawing, R_InterpBegin inserts values between
// "before" and "now" (r_frac = 0..FRACUNIT) and R_InterpEnd restores the
// real values. So drawing uses the same code as before.
//

#include <stdlib.h>
#include <stdint.h>

#include "doomdef.h"
#include "d_main.h"
#include "p_local.h"
#include "r_local.h"

fixed_t r_frac = FRACUNIT;
int     r_interp_on = 1;

#define TELEPORT_DIST   (128 * FRACUNIT)

static sector_t*    snap_sectors = NULL;
static int          snap_numsectors = 0;
static fixed_t*     prev_floor = NULL;
static fixed_t*     prev_ceil = NULL;
static fixed_t*     save_floor = NULL;
static fixed_t*     save_ceil = NULL;
static int*         changed = NULL;     // sectors that R_InterpBegin moved, restored by R_InterpEnd
static int          nchanged = 0;
static int          sectors_valid = 0;

static fixed_t      prev_viewz = 0;
static fixed_t      save_viewz = 0;
static int          viewz_valid = 0;

static fixed_t      prev_sx[NUMPSPRITES];
static fixed_t      prev_sy[NUMPSPRITES];
static fixed_t      save_sx[NUMPSPRITES];
static fixed_t      save_sy[NUMPSPRITES];
static int          psp_valid = 0;

static int          active = 0;

extern mobj_t       mobjhead;

static inline fixed_t Lerp(fixed_t a, fixed_t b)
{
    return a + (fixed_t)(((int64_t)(b - a) * r_frac) >> 16);
}

static inline angle_t LerpAngle(angle_t a, angle_t b)
{
    return a + (angle_t)(((int64_t)(int32_t)(b - a) * r_frac) >> 16);
}

static void AllocSectors(void)
{
    if(snap_sectors == sectors && snap_numsectors == numsectors && prev_floor)
        return;

    free(prev_floor);
    free(prev_ceil);
    free(save_floor);
    free(save_ceil);
    free(changed);

    prev_floor = (fixed_t*)calloc(numsectors, sizeof(fixed_t));
    prev_ceil = (fixed_t*)calloc(numsectors, sizeof(fixed_t));
    save_floor = (fixed_t*)calloc(numsectors, sizeof(fixed_t));
    save_ceil = (fixed_t*)calloc(numsectors, sizeof(fixed_t));
    changed = (int*)calloc(numsectors, sizeof(int));

    snap_sectors = sectors;
    snap_numsectors = numsectors;
    sectors_valid = 0;
    viewz_valid = 0;
    psp_valid = 0;
}

//
// R_InterpSnapshot - call before each tic
//

void R_InterpSnapshot(void)
{
    mobj_t* mo;
    player_t* pl;
    int i;

    if(gamestate != GS_LEVEL || !sectors || numsectors <= 0 || mobjhead.next == NULL)
        return;

    AllocSectors();

    if(!prev_floor)
        return;

    for(mo = mobjhead.next; mo != &mobjhead && mo != NULL; mo = mo->next)
    {
        mo->ix = mo->x;
        mo->iy = mo->y;
        mo->iz = mo->z;
        mo->iangle = mo->angle;
        mo->ipitch = mo->pitch;
        mo->ivalid = 1;
    }

    for(i = 0; i < numsectors; i++)
    {
        prev_floor[i] = sectors[i].floorheight;
        prev_ceil[i] = sectors[i].ceilingheight;
    }
    sectors_valid = 1;

    pl = &players[consoleplayer];
    prev_viewz = pl->viewz;
    viewz_valid = 1;

    for(i = 0; i < NUMPSPRITES; i++)
    {
        prev_sx[i] = pl->psprites[i].sx;
        prev_sy[i] = pl->psprites[i].sy;
    }
    psp_valid = 1;
}

//
// R_InterpBegin / R_InterpEnd - wrap around drawing the level
//

void R_InterpBegin(void)
{
    mobj_t* mo;
    player_t* pl;
    int i;

    active = 0;

    if(!r_interp_on || gamestate != GS_LEVEL || !prev_floor ||
        snap_sectors != sectors || snap_numsectors != numsectors)
        return;

    if(r_frac < 0) r_frac = 0;
    if(r_frac > FRACUNIT) r_frac = FRACUNIT;

    active = 1;

    for(mo = mobjhead.next; mo != &mobjhead && mo != NULL; mo = mo->next)
    {
        mo->iswapped = 0;

        if(!mo->ivalid)
            continue;

        if(abs(mo->x - mo->ix) > TELEPORT_DIST ||
            abs(mo->y - mo->iy) > TELEPORT_DIST ||
            abs(mo->z - mo->iz) > TELEPORT_DIST)
            continue;

        if(mo->x == mo->ix && mo->y == mo->iy && mo->z == mo->iz &&
            mo->angle == mo->iangle && mo->pitch == mo->ipitch)
            continue;

        mo->cx = mo->x;
        mo->cy = mo->y;
        mo->cz = mo->z;
        mo->cangle = mo->angle;
        mo->cpitch = mo->pitch;

        mo->x = Lerp(mo->ix, mo->cx);
        mo->y = Lerp(mo->iy, mo->cy);
        mo->z = Lerp(mo->iz, mo->cz);
        mo->angle = LerpAngle(mo->iangle, mo->cangle);
        mo->pitch = LerpAngle(mo->ipitch, mo->cpitch);
        mo->iswapped = 1;
    }

    nchanged = 0;

    if(sectors_valid)
    {
        for(i = 0; i < numsectors; i++)
        {
            sector_t* sec = &sectors[i];

            if(sec->floorheight == prev_floor[i] && sec->ceilingheight == prev_ceil[i])
                continue;

            save_floor[i] = sec->floorheight;
            save_ceil[i] = sec->ceilingheight;
            sec->floorheight = Lerp(prev_floor[i], save_floor[i]);
            sec->ceilingheight = Lerp(prev_ceil[i], save_ceil[i]);
            changed[nchanged++] = i;
        }
    }

    pl = &players[consoleplayer];

    if(viewz_valid && abs(pl->viewz - prev_viewz) < TELEPORT_DIST)
    {
        save_viewz = pl->viewz;
        pl->viewz = Lerp(prev_viewz, save_viewz);
    }
    else
        viewz_valid = 0;

    if(psp_valid)
    {
        for(i = 0; i < NUMPSPRITES; i++)
        {
            pspdef_t* psp = &pl->psprites[i];

            save_sx[i] = psp->sx;
            save_sy[i] = psp->sy;

            if(psp->state)
            {
                psp->sx = Lerp(prev_sx[i], save_sx[i]);
                psp->sy = Lerp(prev_sy[i], save_sy[i]);
            }
        }
    }
}

void R_InterpEnd(void)
{
    mobj_t* mo;
    player_t* pl;
    int i;

    if(!active)
        return;

    active = 0;

    for(mo = mobjhead.next; mo != &mobjhead && mo != NULL; mo = mo->next)
    {
        if(!mo->iswapped)
            continue;

        mo->x = mo->cx;
        mo->y = mo->cy;
        mo->z = mo->cz;
        mo->angle = mo->cangle;
        mo->pitch = mo->cpitch;
        mo->iswapped = 0;
    }

    for(i = 0; i < nchanged; i++)
    {
        int sector = changed[i];

        sectors[sector].floorheight = save_floor[sector];
        sectors[sector].ceilingheight = save_ceil[sector];
    }
    nchanged = 0;

    pl = &players[consoleplayer];

    if(viewz_valid)
        pl->viewz = save_viewz;

    if(psp_valid)
    {
        for(i = 0; i < NUMPSPRITES; i++)
        {
            pl->psprites[i].sx = save_sx[i];
            pl->psprites[i].sy = save_sy[i];
        }
    }
}
