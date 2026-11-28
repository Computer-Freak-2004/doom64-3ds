//
// m_fixed.c - fixed-point arithmetic
//
// C replacement for the ARM9 assembly routines of the DS original (d_base.s).
//

#include <stdint.h>

#include "doomtype.h"
#include "m_fixed.h"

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

    // The ARM11 has no divide instruction: a 64-bit integer division is a slow
    // library call. A double division gives the same result here: a << 16 fits
    // exactly into a double, and the quotient is rounded correctly, so after the
    // truncation it is the same as the integer quotient.
    return (fixed_t)(((double)a * 65536.0) / (double)b);
}
