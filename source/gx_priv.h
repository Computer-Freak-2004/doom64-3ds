#ifndef __GX_PRIV_H__
#define __GX_PRIV_H__

//
// Internal data structures of the GX layer (only gx.c and gx_tex.c).
//

#include <3ds.h>
#include <citro3d.h>

#include "gx.h"

void GXTex_FlushVram(void);
void GXTex_StartVram(void);

struct gxtex_s
{
    C3D_Tex         tex;
    u16             w;
    u16             h;
    u32             key;
    u32             frame;      // last frame in which the texture was used
    u32             bytes;
    u8              fixed;      // never evicted
    u8              vram;       // data lives in VRAM
    u8              pending;    // the copy into VRAM is queued (GXTex_FlushVram)
    C3D_Tex         tex2;       // second buffer for textures that are rewritten often
    u8              has2;
    int             fmt;        // GPU_TEXCOLOR
    u8              cur;        // which buffer is current (0 = tex, 1 = tex2)
    u32             upframe;    // frame of the last upload
    u32             zframe;     // frame in which the texture was freed
    struct gxtex_s* znext;      // list of delayed releases
    struct gxtex_s* hnext;      // hash chain
    struct gxtex_s* lprev;      // LRU list (head = most recently used)
    struct gxtex_s* lnext;
};

// Provided by gx.c
extern u32 gx_frame;

// Provided by gx_tex.c: marks a texture as used in the current frame
void GXTex_Touch(gxtex_t* tex);

// Sets the wrap mode (GPU_REPEAT, GPU_MIRRORED_REPEAT, GPU_CLAMP_TO_EDGE)
void GXTex_SetWrap(gxtex_t* tex, GPU_TEXTURE_WRAP_PARAM s, GPU_TEXTURE_WRAP_PARAM t);
C3D_Tex* GXTex_C3D(gxtex_t* tex);

#endif // __GX_PRIV_H__
