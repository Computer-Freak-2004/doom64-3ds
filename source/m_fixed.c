//
// m_fixed.c - fixed-point arithmetic
//
// C replacement for the ARM9 assembly routines of the DS original (d_base.s).
//

#include <stdint.h>

#include "doomtype.h"
#include "m_fixed.h"

fixed_t FixedMul(fixed_t a, fixed_t b)
{
    return (fixed_t)(((int64_t)a * (int64_t)b) >> FRACBITS);
}

//
// FixedDiv2: fast division without range check
//

fixed_t FixedDiv2(fixed_t a, fixed_t b)
{
    return (fixed_t)((((int64_t)a) << FRACBITS) / b);
}

//
// FixedDiv: as in the original, with overflow pre-check
//

fixed_t FixedDiv(fixed_t a, fixed_t b)
{
    uint32_t aa = (a < 0) ? (uint32_t)(-(int64_t)a) : (uint32_t)a;
    int32_t bb = (b < 0) ? -b : b;

    if((int32_t)(aa >> 14) >= bb)
        return ((a ^ b) < 0) ? (fixed_t)0x80000000 : (fixed_t)0x7FFFFFFF;

    return FixedDiv2(a, b);
}
