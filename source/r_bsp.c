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

int	checkcoord[12][4] =
{
    {3,0,2,1},
    {3,0,2,0},
    {3,1,2,0},
    {0},
    {2,0,2,1},
    {0,0,0,0},
    {3,1,3,0},
    {0},
    {2,0,3,1},
    {2,1,3,1},
    {2,1,3,0}
};

fixed_t r_clipscale = FRACUNIT;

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
    int64_t     lo = 0;
    int64_t     hi = 0;
    int         any = 0;
    int         i;
    int         left;
    int         right;
    fixed_t     cos = dcos(viewangle);
    fixed_t     sin = dsin(viewangle);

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

    for(i = 0; i < 4; i++)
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
            int64_t f = (int64_t)FixedDiv(k ? bx : ax, k ? by : ay) * CLIPSPACE;

            if(!any)
                lo = hi = f;
            else
            {
                if(f < lo)
                    lo = f;
                if(f > hi)
                    hi = f;
            }
            any = 1;
        }
    }

    if(!any)
        return false;       // completely behind the near plane

    left = (int)(lo >> 16) + CLIPSPACE;
    right = (int)((hi + FRACUNIT - 1) >> 16) + CLIPSPACE;

    if(left < 0)
        left = 0;
    if(right > SCREENWIDTH)
        right = SCREENWIDTH;
    if(!(left < right))
        return false;       // completely outside of the view

    for(i = left; i < right; i++)
        if(!occludeBuffer[i])
            break;

    if(i < right)
        return true;        // part of it is visible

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
    fixed_t x;
    fixed_t y;
    fixed_t x1;
    fixed_t x2;
    fixed_t y1;
    fixed_t y2;
    fixed_t left;
    fixed_t right;
    fixed_t leftfrac;
    fixed_t rightfrac;
    int i;
    byte bit;
    dboolean occluded;
    byte *occlude;
    fixed_t cos;
    fixed_t sin;
    
    occluded = true;
    v1 = seg->v1;
    v2 = seg->v2;

    cos = dcos(viewangle);
    sin = dsin(viewangle);
    
    // rotate v1 to relative viewpoint
    if(v1->validcount != validcount)
    {
        x = v1->x - viewx;
        y = v1->y - viewy;
        
        v1->dx = FixedMul(FixedMul(sin, x) - FixedMul(cos, y), r_clipscale);
        v1->dy = FixedMul(sin, y) + FixedMul(cos, x);
        
        v1->validcount = validcount;
    }
    
    x1 = v1->dx;
    y1 = v1->dy;
    
    // rotate v2 to relative viewpoint
    if(v2->validcount != validcount)
    {
        x = v2->x - viewx;
        y = v2->y - viewy;
        
        v2->dx = FixedMul(FixedMul(sin, x) - FixedMul(cos, y), r_clipscale);
        v2->dy = FixedMul(sin, y) + FixedMul(cos, x);
        
        v2->validcount = validcount;
    }
    
    x2 = v2->dx;
    y2 = v2->dy;
    
    // check if viewing backside of seg
    if(x1 < -y1 && x2 < -y2)
        return false;
    
    // check if viewing backside of seg
    if(y1 < x1 && y2 < x2)
        return false;

    // check if clipping the near plane
    if(y1 <= CLIP_NEAR_Z && y2 <= CLIP_NEAR_Z)
        return false;
    
    // Back face or zero length: the sign of the cross product of the two
    // vertices, calculated with the full fractional precision (64 bit) instead
    // of whole map units, which is more exact for walls seen almost edge-on.
    if(((int64_t)x2 * y1 - (int64_t)x1 * y2) <= 0)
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
    
    // Project v1 and v2 to screen columns, keeping the fractional part
    // (clamped, so that walls seen almost edge-on cannot overflow).
    // To test visibility, the range is rounded outward (left down, right up),
    // so a column that is only partly covered still counts as visible.
    {
        int64_t lf = (int64_t)FixedDiv(x1, y1) * CLIPSPACE + (int64_t)CLIPSPACE * FRACUNIT;
        int64_t rf = (int64_t)FixedDiv(x2, y2) * CLIPSPACE + (int64_t)CLIPSPACE * FRACUNIT;
        int64_t lim = (int64_t)4096 * FRACUNIT;

        leftfrac = (fixed_t)(lf < -lim ? -lim : lf > lim ? lim : lf);
        rightfrac = (fixed_t)(rf < -lim ? -lim : rf > lim ? lim : rf);
    }

    left = F2INT(leftfrac);
    right = F2INT(rightfrac + FRACUNIT - 1);

    // clamp left
    if(left < 0)
        left = 0;
    
    // clamp right
    if(right > SCREENWIDTH)
        right = SCREENWIDTH;
    
    if(left == right)
        return false; // everything is off-screen
    
    // set occlusion table
    occlude = occludeBuffer + left;
    
    i = left;
    if(left < right)
    {
        do
        {
            i++;
            bit = *occlude;
            occlude++;
            if(!(bit < 1))
                continue; // touching occluded point

            occluded = false; // part of seg is visible

            if(seg->linedef->validcount == validcount)
                continue;

            seg->linedef->validcount = validcount;
            seg->linedef->flags |= ML_MAPPED; // flag as visible in automap
            break;
            
        } while(i != right);
        
        if(occluded == true)
            return false; // completly behind something
    }
    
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
    
    // sanity check
    if(!(left < right))
        return false;
    
    // Mark the seg into the occlusion table. A column only counts as occluded
    // when it is (nearly) completely covered. The covered parts of the walls
    // are added up per column, so a column that is shared by two neighbouring
    // pieces of the same wall is closed too. (Without this, every joint between
    // two segs left a one column gap, and everything behind the wall showed
    // through the gaps.)
    {
        int first = F2INT(leftfrac);
        int last = F2INT(rightfrac + FRACUNIT - 1);

        if(first < 0)
            first = 0;
        if(last > SCREENWIDTH)
            last = SCREENWIDTH;

        for(i = first; i < last; i++)
        {
            fixed_t lo = i * FRACUNIT;
            fixed_t hi = lo + FRACUNIT;

            if(leftfrac > lo)
                lo = leftfrac;
            if(rightfrac < hi)
                hi = rightfrac;

            if(hi > lo)
            {
                // union of covered intervals (overlapping faces of the same
                // pillar must not be counted twice)
                fixed_t eps = FRACUNIT / 64;

                if(occludeHi[i] <= occludeLo[i])
                {
                    occludeLo[i] = lo;
                    occludeHi[i] = hi;
                }
                else if(lo <= occludeHi[i] + eps && hi >= occludeLo[i] - eps)
                {
                    if(lo < occludeLo[i])
                        occludeLo[i] = lo;
                    if(hi > occludeHi[i])
                        occludeHi[i] = hi;
                }
                else if(hi - lo > occludeHi[i] - occludeLo[i])
                {
                    occludeLo[i] = lo;
                    occludeHi[i] = hi;
                }
                occludeCover[i] = occludeHi[i] - occludeLo[i];
            }

            if(occludeCover[i] >= FRACUNIT - FRACUNIT / 32)
                occludeBuffer[i] = 1; // anything falling on this point will be occluded
        }
    }
    
    return true;
}

//
// R_Subsector
//

static void NOINLINE R_Subsector(int num)
{
    subsector_t	*sub;
    mobj_t* thing;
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

    // Handle all things in sector.
    for(thing = sub->sector->thinglist; thing; thing = thing->snext)
    {
        int x       = F2INT(thing->x - viewx);
        int y       = F2INT(thing->y - viewy);
        int dir1    = F2INT((x * viewsin[0]) - (y * viewcos[0]));
        int dir2    = F2INT((x * viewcos[0]) + (y * viewsin[0]));

        // Widescreen: dir1 = depth, dir2 = lateral distance -> map onto the 90 degree frustum (x 0.8)
        if(r_clipscale != FRACUNIT)
            dir2 = (dir2 * 4) / 5;

        if((-dir2 - 16) > dir1 || (dir2 - 16) > dir1)
            continue;

        // don't add vissprite if it doesn't meet these requirements
        if(thing->subsector != sub || thing->flags & MF_NOSECTOR ||
            (thing->type == MT_PLAYER && thing == players[consoleplayer].cameratarget))
            continue;
        
        if(vissprite - visspritelist >= MAXSPRITES)
            return;

        *vissprite = thing;
        vissprite++;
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
        // don't add vissprite if it doesn't meet these requirements
        if(thing->subsector != sub || thing->flags & MF_NOSECTOR ||
            (thing->type == MT_PLAYER && thing == players[consoleplayer].cameratarget))
            continue;
        
        if(vissprite - visspritelist >= MAXSPRITES)
            return;

        *vissprite = thing;
        vissprite++;
    }
}

