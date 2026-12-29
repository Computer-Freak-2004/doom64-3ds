#include <math.h>

#include "ds.h"
#include "r_local.h"
#include "d_main.h"
#include "z_zone.h"
#include "p_local.h"

sector_t* frontsector;

subsector_t *ssectlist[MAXSUBSECTORS];
subsector_t **nextssect = NULL;
mobj_t *visspritelist[MAXSPRITES];
mobj_t **vissprite = NULL;

fixed_t r_clipscale = FRACUNIT;

//
// Stereoscopic 3D: the projection of each eye is skewed so that points at the distance of zero
// parallax (GX_STEREO_SCREEN_MAP in gx.c, keep both equal) stay in place. A point (x, y) of
// the view space is seen by an eye shifted by 'off' at (x - off) / y + off / distance. The
// skew term moves everything behind that distance sideways: to the right in the right eye. The
// culling has to use the same projection, or a strip at the edge of the screen is missing.
//

// A whole number: FixedDiv(v, STEREO_SCREEN_DIST * FRACUNIT) is exactly v / STEREO_SCREEN_DIST
// (both truncate toward zero), and a division by a constant is a multiplication for the
// compiler. The ARM11 has no divide instruction, every FixedDiv is a slow VFP division.
#define STEREO_SCREEN_DIST  28

static fixed_t R_EyeProject(fixed_t x, fixed_t y, fixed_t off)
{
    if(!off)
        return FixedDiv(x, y);

    return FixedDiv(x - off, y) + off / STEREO_SCREEN_DIST;
}

// How far the edge of the view of an eye can be away from the edge of the view of the middle
// at depth y (sideways, in the same units as x). Used to keep what only one of the eyes sees.
static fixed_t R_EyeMargin(fixed_t eye_shift, fixed_t y)
{
    fixed_t d;

    if(!eye_shift)
        return 0;

    d = y / STEREO_SCREEN_DIST - FRACUNIT;

    if(d < 0)
        d = -d;

    return FixedMul(eye_shift, d);
}

// Sideways shift of the eyes for the culling: with 3D two eyes (left, right), each with its
// own occlusion table; without 3D one at the middle. Returns the number of eyes.
static int R_EyeOffsets(fixed_t eye_shift, fixed_t eye_offset[2])
{
    eye_offset[0] = eye_shift ? -eye_shift : 0;
    eye_offset[1] = eye_shift;

    return eye_shift ? 2 : 1;
}

// True if one of the columns left..right-1 of an occlusion table is still open. Four columns
// are tested at once (an occluded column is 1, so four occluded ones are 0x01010101).
typedef uint32_t __attribute__((may_alias)) occword_t;

static dboolean R_AnyColumnOpen(const byte* occlude, int left, int right)
{
    int i = left;

    while(i < right && (i & 3))
    {
        if(!occlude[i])
            return true;
        i++;
    }

    while(i + 4 <= right)
    {
        if(*(const occword_t*)(occlude + i) != 0x01010101)
            return true;
        i += 4;
    }

    while(i < right)
    {
        if(!occlude[i])
            return true;
        i++;
    }

    return false;
}

// Rotates a vertex into the view space (dx = sideways, dy = depth), once per frame
static void R_ViewVertex(vertex_t* v, fixed_t sin, fixed_t cos)
{
    fixed_t x, y;

    if(v->validcount == validcount)
        return;

    x = v->x - viewx;
    y = v->y - viewy;

    v->dx = FixedMul(FixedMul(sin, x) - FixedMul(cos, y), r_clipscale);
    v->dy = FixedMul(sin, y) + FixedMul(cos, x);
    v->validcount = validcount;
}

// Screen column (fixed point, clamped so that walls seen almost edge-on cannot overflow)
// of the view space point x/y for an eye shifted by eye_offset
static fixed_t R_ScreenColumn(fixed_t x, fixed_t y, fixed_t eye_offset)
{
    const int64_t limit = (int64_t)4096 * FRACUNIT;
    int64_t column = (int64_t)R_EyeProject(x, y, eye_offset) * CLIPSPACE + (int64_t)CLIPSPACE * FRACUNIT;

    if(column < -limit)
        return (fixed_t)-limit;

    if(column > limit)
        return (fixed_t)limit;

    return (fixed_t)column;
}

//
// R_CheckBBox
//
// Tests a BSP box against the column occlusion with all four corners: the box
// is clipped at the near plane and the leftmost and rightmost screen column of
// what is left is taken. (The old two corner test of the software renderer
// threw away boxes with geometry in the gaps between near walls in the wide view.)
//

static dboolean NOINLINE R_CheckBBox(fixed_t* bspcoord)
{
    fixed_t     cx[4];
    fixed_t     cy[4];
    int64_t     lo[2] = {0, 0};
    int64_t     hi[2] = {0, 0};
    int         any = 0;
    int         eye;
    int         num_eyes;
    fixed_t     eye_offset[2];
    int         i;
    fixed_t     cos = dcos(viewangle);
    fixed_t     sin = dsin(viewangle);
    fixed_t     eye_shift = FixedMul(r_stereo_eye, r_clipscale);   // shift of each eye (3D), 0 = off

    // 3D: every eye has its own occlusion table, 2D only uses the first
    num_eyes = R_EyeOffsets(eye_shift, eye_offset);

    // viewer inside the box
    if(viewx > bspcoord[BOXLEFT] && viewx < bspcoord[BOXRIGHT] &&
       viewy > bspcoord[BOXBOTTOM] && viewy < bspcoord[BOXTOP])
        return true;

    for(i = 0; i < 4; i++)
    {
        fixed_t px = (i == 1 || i == 2) ? bspcoord[BOXRIGHT] : bspcoord[BOXLEFT];
        fixed_t py = (i >= 2) ? bspcoord[BOXTOP] : bspcoord[BOXBOTTOM];
        fixed_t dx = px - viewx;
        fixed_t dy = py - viewy;

        cx[i] = FixedMul(sin, dx) - FixedMul(cos, dy);
        cy[i] = FixedMul(sin, dy) + FixedMul(cos, dx);

        if(r_clipscale != FRACUNIT)
            cx[i] = FixedMul(cx[i], r_clipscale);
    }

    // All corners in front of the near plane (the usual case): nothing is clipped, so the
    // edges below would only project every corner twice. Project each corner once.
    if(cy[0] >= CLIP_NEAR_Z && cy[1] >= CLIP_NEAR_Z && cy[2] >= CLIP_NEAR_Z && cy[3] >= CLIP_NEAR_Z)
    {
        for(i = 0; i < 4; i++)
        {
            for(eye = 0; eye < num_eyes; eye++)
            {
                int64_t f = (int64_t)R_EyeProject(cx[i], cy[i], eye_offset[eye]) * CLIPSPACE;

                if(!i)
                    lo[eye] = hi[eye] = f;
                else
                {
                    if(f < lo[eye])
                        lo[eye] = f;
                    if(f > hi[eye])
                        hi[eye] = f;
                }
            }
        }

        any = 1;
        i = 4;      // skip the edges
    }
    else
        i = 0;

    for(; i < 4; i++)
    {
        fixed_t ax = cx[i];
        fixed_t ay = cy[i];
        fixed_t bx = cx[(i + 1) & 3];
        fixed_t by = cy[(i + 1) & 3];
        int k;

        if(ay < CLIP_NEAR_Z && by < CLIP_NEAR_Z)
            continue;

        if(ay < CLIP_NEAR_Z)
        {
            fixed_t t = FixedDiv(CLIP_NEAR_Z - ay, by - ay);
            ax += FixedMul(t, bx - ax);
            ay = CLIP_NEAR_Z;
        }
        else if(by < CLIP_NEAR_Z)
        {
            fixed_t t = FixedDiv(CLIP_NEAR_Z - by, ay - by);
            bx += FixedMul(t, ax - bx);
            by = CLIP_NEAR_Z;
        }

        for(k = 0; k < 2; k++)
        {
            fixed_t ex = k ? bx : ax;
            fixed_t ey = k ? by : ay;

            for(eye = 0; eye < num_eyes; eye++)
            {
                int64_t f = (int64_t)R_EyeProject(ex, ey, eye_offset[eye]) * CLIPSPACE;

                if(!any)
                    lo[eye] = hi[eye] = f;
                else
                {
                    if(f < lo[eye])
                        lo[eye] = f;
                    if(f > hi[eye])
                        hi[eye] = f;
                }
            }
            any = 1;
        }
    }

    if(!any)
        return false;       // completely behind the near plane

    for(eye = 0; eye < num_eyes; eye++)
    {
        int left = (int)(lo[eye] >> 16) + CLIPSPACE;
        int right = (int)((hi[eye] + FRACUNIT - 1) >> 16) + CLIPSPACE;
        const byte* eye_occlude = occludeBuffer[eye];

        if(left < 0)
            left = 0;
        if(right > SCREENWIDTH)
            right = SCREENWIDTH;

        if(R_AnyColumnOpen(eye_occlude, left, right))
            return true;    // part of it is visible for this eye
    }

    return false;
}

//
// R_AddClipLine
// Clips the given segment
// and adds any visible pieces to the line list.
//

static dboolean NOINLINE R_AddClipLine(seg_t *seg)
{
    vertex_t *v1;
    vertex_t *v2;
    fixed_t x1;
    fixed_t x2;
    fixed_t y1;
    fixed_t y2;
    fixed_t left_frac[2];
    fixed_t right_frac[2];
    int eye;
    int num_eyes;
    fixed_t eye_offset[2];
    dboolean occluded;
    fixed_t cos;
    fixed_t sin;
    fixed_t eye_shift = FixedMul(r_stereo_eye, r_clipscale);   // shift of each eye (3D), 0 = off
    int64_t depth_diff;

    num_eyes = R_EyeOffsets(eye_shift, eye_offset);     // 3D: one occlusion table per eye
    occluded = true;
    v1 = seg->v1;
    v2 = seg->v2;

    cos = dcos(viewangle);
    sin = dsin(viewangle);

    // the two vertices relative to the viewer
    R_ViewVertex(v1, sin, cos);
    R_ViewVertex(v2, sin, cos);

    x1 = v1->dx;
    y1 = v1->dy;
    x2 = v2->dx;
    y2 = v2->dy;
    
    // outside of the view on the left or on the right (with 3D the margin of the eyes depends on
    // the depth, see R_EyeMargin)
    if(x1 < -y1 - R_EyeMargin(eye_shift, y1) && x2 < -y2 - R_EyeMargin(eye_shift, y2))
        return false;
    
    if(y1 < x1 - R_EyeMargin(eye_shift, y1) && y2 < x2 - R_EyeMargin(eye_shift, y2))
        return false;

    // check if clipping the near plane
    if(y1 <= CLIP_NEAR_Z && y2 <= CLIP_NEAR_Z)
        return false;
    
    // Back face or zero length: the sign of the cross product of the two
    // vertices, calculated with the full fractional precision (64 bit) instead
    // of whole map units, which is more exact for walls seen almost edge-on.
    // With 3D, an almost edge-on face can be seen by one of the eyes: the cross product for
    // an eye shifted by eye_shift changes by eye_shift * (y1 - y2).
    depth_diff = (int64_t)y1 - y2;

    if(depth_diff < 0)
        depth_diff = -depth_diff;

    if(((int64_t)x2 * y1 - (int64_t)x1 * y2) + (int64_t)eye_shift * depth_diff <= 0)
        return false;

    if(y1 < CLIP_NEAR_Z)	// drag left side over if needed
    {
        fixed_t sdiv = FixedDiv(CLIP_NEAR_Z - y1, y2 - y1);
        fixed_t smul = FixedMul(sdiv, x2 - x1);
        x1 += smul;
        y1 = CLIP_NEAR_Z;
    }
    else if(y2 < CLIP_NEAR_Z) // drag right side over if needed
    {
        fixed_t sdiv = FixedDiv(CLIP_NEAR_Z - y2, y1 - y2);
        fixed_t smul = FixedMul(sdiv, x1 - x2);
        x2 += smul;
        y2 = CLIP_NEAR_Z;
    }
    
    // Project v1 and v2 to screen columns, keeping the fractional part. With 3D every eye
    // has its own table (the same wall seen from a point shifted to the side), so a wall
    // only hides what it really hides for that eye. To test visibility the range is
    // rounded outward.
    for(eye = 0; eye < num_eyes; eye++)
    {
        left_frac[eye] = R_ScreenColumn(x1, y1, eye_offset[eye]);
        right_frac[eye] = R_ScreenColumn(x2, y2, eye_offset[eye]);
    }

    for(eye = 0; eye < num_eyes; eye++)
    {
        int left = F2INT(left_frac[eye]) - (eye_shift ? 1 : 0);
        int right = F2INT(right_frac[eye] + FRACUNIT - 1) + (eye_shift ? 1 : 0);

        if(left < 0)
            left = 0;
        if(right > SCREENWIDTH)
            right = SCREENWIDTH;

        if(left >= right)
            continue; // off-screen for this eye

        if(!R_AnyColumnOpen(occludeBuffer[eye], left, right))
            continue; // completely behind what is already drawn for this eye

        occluded = false; // part of seg is visible

        if(seg->linedef->validcount != validcount)
        {
            seg->linedef->validcount = validcount;

            if(!(seg->linedef->flags & ML_MAPPED))
            {
                seg->linedef->flags |= ML_MAPPED; // flag as visible in automap
                am_newwalls = 1;                  // the map adds the new wall
            }
        }
    }

    if(occluded == true)
        return false; // completly behind something
    
    // don't add to occlusion table if line is flagged as masking or non-occluding
    if(seg->linedef->flags & (ML_DRAWMIDTEXTURE|ML_DONTOCCLUDE))
        return true;
    
    // check sector heights
    if(seg->backsector)
    {
        dboolean heightclipped = false;

        if(seg->backsector->floorheight > seg->frontsector->floorheight &&
            seg->backsector->floorheight > viewz)
        {
            fixed_t xpitch;
            fixed_t ypitch;
            int screeny;
            fixed_t eye_y = 0;

            if(y1 > y2)
                eye_y = y1;
            else if(y2 > y1)
                eye_y = y2;

            xpitch = FixedMul(FRACUNIT, eye_y);
            ypitch = FixedMul(FRACUNIT, (seg->backsector->floorheight - viewz));

            screeny = (F2INT(FixedDiv(ypitch, xpitch) * -CLIPSPACE) + CLIPSPACE) - 40;
            heightclipped = !(screeny > 0 && screeny < SCREENHEIGHT);
        }

        if(!heightclipped)
        {
            if(frontsector->floorheight < seg->backsector->ceilingheight &&
                seg->backsector->floorheight < frontsector->ceilingheight &&
                seg->backsector->floorheight != seg->backsector->ceilingheight)
                return true;
        }
    }
    
    
    // Mark the seg into the occlusion table of every eye. A column only counts as occluded
    // when it is (nearly) completely covered; each column has 32 sub-slots.
    for(eye = 0; eye < num_eyes; eye++)
    {
        fixed_t leftfrac = left_frac[eye];
        fixed_t rightfrac = right_frac[eye];
        int first = F2INT(leftfrac);
        int last = F2INT(rightfrac + FRACUNIT - 1);
        int i;

        if(first < 0)
            first = 0;
        if(last > SCREENWIDTH)
            last = SCREENWIDTH;

        for(i = first; i < last; i++)
        {
            fixed_t lo = i * FRACUNIT;
            fixed_t hi = lo + FRACUNIT;
            uint32_t open;

            if(leftfrac > lo)
                lo = leftfrac;
            if(rightfrac < hi)
                hi = rightfrac;

            if(hi > lo)
            {
                // A slot counts as covered when its center lies inside the wall, so two walls
                // meeting at one point cover every slot exactly once, overlaps cost nothing and
                // the order of the segs does not matter.
                int c0 = (int)(((int64_t)(lo - i * FRACUNIT) * 64) >> 16) >> 1;
                int c1 = (int)(((int64_t)(hi - i * FRACUNIT) * 64) >> 16) >> 1;

                if(c0 < 0)
                    c0 = 0;
                if(c1 > 32)
                    c1 = 32;
                if(c1 > c0)
                    occludeMask[eye][i] |= (uint32_t)((((uint64_t)1 << c1) - 1) & ~(((uint64_t)1 << c0) - 1));
            }

            // at most 1/32 of the column open: at most one bit of the mask is 0 (the ARM11 has
            // no popcount instruction, __builtin_popcount was a library call per column)
            open = ~occludeMask[eye][i];

            if((open & (open - 1)) == 0)
                occludeBuffer[eye][i] = 1; // anything falling on this point will be occluded
        }
    }

    return true;
}

//
// R_AddVisSprite
// Adds a thing of the subsector to the sprites to draw. Returns false if the list is full.
//

static dboolean R_AddVisSprite(mobj_t* thing, subsector_t* sub)
{
    // don't add vissprite if it doesn't meet these requirements
    if(thing->subsector != sub || thing->flags & MF_NOSECTOR ||
        (thing->type == MT_PLAYER && thing == players[consoleplayer].cameratarget))
        return true;

    if(vissprite - visspritelist >= MAXSPRITES)
        return false;

    *vissprite = thing;
    vissprite++;
    return true;
}

//
// Things per subsector
// The things are only linked per sector. Before, every subsector walked the whole list of
// its sector and kept the things of that subsector: in a big sector with many subsectors
// that were thousands of steps per frame (5000 at the start of MAP36), each one a cache
// miss on the Old 3DS. Now the list of a sector is walked once per frame, when the first
// of its subsectors is reached, and its things are sorted into lists per subsector (in the
// order of the sector list, so the sprites come in the same order as before).
//

#define MAXFRAMETHINGS  8192

static mobj_t*  ft_thing[MAXFRAMETHINGS];
static int      ft_next[MAXFRAMETHINGS];
static int      ft_count = 0;
static int      ft_frame = -1;          // validcount of the frame the lists belong to

static int*     sec_frame = NULL;       // per sector: validcount when its things were sorted
static int*     sub_frame = NULL;       // per subsector: validcount of its list
static int*     sub_head = NULL;        // per subsector: first and last entry of its list
static int*     sub_tail = NULL;

// Sorts the things of a sector into the lists of its subsectors. Returns false if the
// lists are full (then the subsector walks the sector list itself, as before).
static dboolean R_SortSectorThings(sector_t* sec)
{
    mobj_t* thing;

    for(thing = sec->thinglist; thing; thing = thing->snext)
    {
        int ss = (int)(thing->subsector - subsectors);

        if(ft_count >= MAXFRAMETHINGS)
            return false;

        ft_thing[ft_count] = thing;
        ft_next[ft_count] = -1;

        if(sub_frame[ss] != validcount)
        {
            sub_frame[ss] = validcount;
            sub_head[ss] = ft_count;
        }
        else
            ft_next[sub_tail[ss]] = ft_count;

        sub_tail[ss] = ft_count;
        ft_count++;
    }

    return true;
}

// Adds a thing to the sprites if it is in the view. Returns false if the list is full.
static dboolean R_AddThing(mobj_t* thing, subsector_t* sub)
{
    int x       = F2INT(thing->x - viewx);
    int y       = F2INT(thing->y - viewy);
    int dir1    = F2INT((x * viewsin[0]) - (y * viewcos[0]));
    int dir2    = F2INT((x * viewcos[0]) + (y * viewsin[0]));

    // Widescreen: dir1 = depth, dir2 = lateral distance -> map onto the 90 degree frustum (x 0.8)
    if(r_clipscale != FRACUNIT)
        dir2 = (dir2 * 4) / 5;

    // 48 units beyond the edge of the view: wide sprites (chaingun, box of rockets) are
    // only dropped when they are completely outside (16 dropped them while half visible)
    if((-dir2 - 48) > dir1 || (dir2 - 48) > dir1)
        return true;

    return R_AddVisSprite(thing, sub);
}

//
// R_Subsector
//

static void NOINLINE R_Subsector(int num)
{
    subsector_t	*sub;
    mobj_t* thing;
    sector_t* sec;
    int i;

    if(num >= numsubsectors)
        I_Error("R_Subsector: ss %i with numss = %i", num, numsubsectors);

    if(nextssect - ssectlist >= MAXSUBSECTORS)
        return;
    
    sub = &subsectors[num];
    frontsector = sub->sector;

    *nextssect = sub;
    nextssect++;

    for(i = 0; i < sub->numlines; i++)
    {
        seg_t* seg = &segs[sub->firstline + i];

        if(R_AddClipLine(seg))
            seg->sidedef->draw = true;
    }

    // Handle all things in the subsector (see R_SortSectorThings)
    sec = sub->sector;

    if(!sec->thinglist)
        return;

    if(!sec_frame)
    {
        // per level (freed with it, the pointers are set back to NULL)
        sec_frame = Z_Malloc(sizeof(int) * numsectors, PU_LEVEL, (void**)&sec_frame);
        sub_frame = Z_Malloc(sizeof(int) * numsubsectors, PU_LEVEL, (void**)&sub_frame);
        sub_head = Z_Malloc(sizeof(int) * numsubsectors, PU_LEVEL, (void**)&sub_head);
        sub_tail = Z_Malloc(sizeof(int) * numsubsectors, PU_LEVEL, (void**)&sub_tail);
        memset(sec_frame, 0, sizeof(int) * numsectors);
        memset(sub_frame, 0, sizeof(int) * numsubsectors);
    }

    if(ft_frame != validcount)
    {
        ft_frame = validcount;
        ft_count = 0;
    }

    if(sec_frame[sec - sectors] != validcount)
    {
        if(!R_SortSectorThings(sec))
        {
            // lists full: walk the sector list (only the things of this subsector are added)
            for(thing = sec->thinglist; thing; thing = thing->snext)
            {
                if(!R_AddThing(thing, sub))
                    return;
            }

            return;
        }

        sec_frame[sec - sectors] = validcount;
    }

    if(sub_frame[num] != validcount)
        return;     // no things in this subsector

    for(i = sub_head[num]; i >= 0; i = ft_next[i])
    {
        if(!R_AddThing(ft_thing[i], sub))
            return;
    }
}

//
// R_RenderBSPNode
//

void R_RenderBSPNode(int bspnum)
{
    node_t  *bsp;
    int     side;
    
    while(!(bspnum & NF_SUBSECTOR))
    {
        bsp = &nodes[bspnum];
        
        // Decide which side the view point is on.
        side = R_PointOnSide(viewx, viewy, bsp);
        
        // check the front space
        if(R_CheckBBox(bsp->bbox[side]))
            R_RenderBSPNode(bsp->children[side]);
        
        // continue down the back space
        if(!R_CheckBBox(bsp->bbox[side^1]))
            return;
        
        bspnum = bsp->children[side^1];
    }
    
    // subsector with contents
    // add all the drawable elements in the subsector
    if(bspnum == -1)
        bspnum = 0;
    
    R_Subsector(bspnum & ~NF_SUBSECTOR);
}

//
// R_RenderBSPNodeNoClip
//
// Same as R_RenderBSPNode, except don't
// do bounding box/seg clipping. Just render
// everything as nodes are being traversed
//

void R_RenderBSPNodeNoClip(int bspnum)
{
    node_t* bsp;
    int side;
    int i;
    subsector_t* sub;
    mobj_t* thing;
    
    while(!(bspnum & NF_SUBSECTOR))
    {
        bsp = &nodes[bspnum];
        
        // Decide which side the view point is on.
        side = R_PointOnSide(viewx, viewy, bsp);
        
        R_RenderBSPNodeNoClip(bsp->children[side]);
        
        bspnum = bsp->children[side^1];
    }

    // subsector with contents
    // add all the drawable elements in the subsector
    if(bspnum == -1)
        bspnum = 0;
    
    if(nextssect - ssectlist >= MAXSUBSECTORS)
        return;

    sub = &subsectors[bspnum & ~NF_SUBSECTOR];
    *nextssect = sub;
    nextssect++;

    for(i = 0; i < sub->numlines; i++)
    {
        seg_t* seg = &segs[sub->firstline + i];
        seg->sidedef->draw = true;
    }

    for(thing = sub->sector->thinglist; thing; thing = thing->snext)
    {
        if(!R_AddVisSprite(thing, sub))
            return;
    }
}

