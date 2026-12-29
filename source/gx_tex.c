//
// gx_tex.c - texture cache for the 3DS port
//
// The engine's DS textures are paletted (4/8 bit, BGR555 palettes).
// The PICA200 has no palettes, so they are expanded to
// RGBA5551 on load, reordered into 8x8 tiles (Morton order) and
// uploaded to linear memory. The cache evicts the least recently
// used textures as soon as the memory budget is exceeded.
//

#include <stdlib.h>
#include <string.h>

#include "gx_priv.h"
#include "n3ds.h"

#define TEX_HASH_SIZE   4096
#define TEX_MAX_DIM     512

static gxtex_t*     tex_hash[TEX_HASH_SIZE];
static gxtex_t*     lru_first = NULL;       // most recently used
static gxtex_t*     lru_last = NULL;        // least recently used
static u32          tex_bytes_total = 0;
static u32          tex_budget = 24 * 1024 * 1024;
static int          tex_count = 0;
static gxtex_t*     zombies = NULL;     // freed textures that the GPU may still be reading

// Work memory for the reordering (large textures: 512x512x4 bytes).
// In linear memory: the upload into VRAM is a DMA copy.
static u32*         tex_work = NULL;
static u32          vram_bytes = 0;     // texture data currently in VRAM

#define VRAM_RESERVE    (512 * 1024)

static u8           morton_tab[64];
static u8           tile_x[64];         // inverse: position within the tile -> x/y
static u8           tile_y[64];

//
// Helper functions
//

static inline u32 TexHash(u32 key)
{
    key ^= key >> 15;
    key *= 0x2c1b3c6d;
    key ^= key >> 12;
    return key & (TEX_HASH_SIZE - 1);
}

static inline u32 SwizzleIndex(int x, int y, int w)
{
    return (u32)(((((y >> 3) * (w >> 3)) + (x >> 3)) << 6) + morton_tab[((y & 7) << 3) | (x & 7)]);
}

// BGR555 (DS) -> RGBA5551 (PICA)
static inline u16 ConvColor(u16 c, int opaque)
{
    u16 r = c & 31;
    u16 g = (c >> 5) & 31;
    u16 b = (c >> 10) & 31;

    return (u16)((r << 11) | (g << 6) | (b << 1) | (opaque ? 1 : 0));
}

static void LruUnlink(gxtex_t* t)
{
    if(t->lprev)
        t->lprev->lnext = t->lnext;
    else
        lru_first = t->lnext;

    if(t->lnext)
        t->lnext->lprev = t->lprev;
    else
        lru_last = t->lprev;

    t->lprev = t->lnext = NULL;
}

static void LruPushFront(gxtex_t* t)
{
    t->lprev = NULL;
    t->lnext = lru_first;

    if(lru_first)
        lru_first->lprev = t;

    lru_first = t;

    if(!lru_last)
        lru_last = t;
}

static void HashRemove(gxtex_t* t)
{
    gxtex_t** link = &tex_hash[TexHash(t->key)];

    while(*link)
    {
        if(*link == t)
        {
            *link = t->hnext;
            return;
        }

        link = &(*link)->hnext;
    }
}

// counts freed textures: a cached texture pointer is only valid while this is unchanged
int gxtex_gen = 0;

static void DestroyTex(gxtex_t* t)
{
    if(t->vram)
        vram_bytes -= t->bytes;

    C3D_TexDelete(&t->tex);

    if(t->has2)
        C3D_TexDelete(&t->tex2);

    free(t);
}

// Frees delayed textures. The GPU may access the memory for up to 2 frames,
// so only after 3 frames (or with force).
static void ReapZombies(int force)
{
    gxtex_t** link = &zombies;

    while(*link)
    {
        gxtex_t* t = *link;

        if(force || (gx_frame - t->zframe) >= 3)
        {
            *link = t->znext;
            DestroyTex(t);
        }
        else
            link = &t->znext;
    }
}

static void CancelVramJob(gxtex_t* t);

static void FreeTex(gxtex_t* t)
{
    // a cached pointer to this texture (R_LoadTexture) must not be used any more
    gxtex_gen++;

    if(t->pending)
        CancelVramJob(t);

    HashRemove(t);
    LruUnlink(t);
    tex_bytes_total -= t->bytes * (t->has2 ? 2 : 1);
    tex_count--;

    t->zframe = gx_frame;
    t->znext = zombies;
    zombies = t;
}

// Evicts old textures until "need" bytes fit into the budget.
// Textures used in this frame are kept
// (their batches may not have been drawn yet).
static void EvictFor(u32 need)
{
    gxtex_t* t = lru_last;

    while(t && (tex_bytes_total + need) > tex_budget)
    {
        gxtex_t* prev = t->lprev;

        if(!t->fixed && t->frame != gx_frame)
            FreeTex(t);

        t = prev;
    }
}

static gxtex_t* AllocTex(uint32 key, int w, int h, GPU_TEXCOLOR fmt, int bpp)
{
    gxtex_t* t;
    u32 bytes = (u32)w * (u32)h * (u32)bpp;
    u32 kind = key >> 28;
    u32 slot;

    if(w < 8 || h < 8 || w > TEX_MAX_DIM || h > TEX_MAX_DIM ||
        (w & (w - 1)) || (h & (h - 1)))
    {
        I_Log("GXTex: invalid texture size %ix%i (key %08x)", w, h, key);
        return NULL;
    }

    ReapZombies(0);
    EvictFor(bytes);

    t = (gxtex_t*)calloc(1, sizeof(gxtex_t));
    if(!t)
        return NULL;

    // Textures that are written once (world, sprites) go to VRAM while there
    // is room (some VRAM stays free for render targets and fragmentation).
    if((kind == GXK_WORLD || kind == GXK_SPRITE) && vramSpaceFree() >= bytes + VRAM_RESERVE)
    {
        if(C3D_TexInitVRAM(&t->tex, (u16)w, (u16)h, fmt))
        {
            u32 addr = (u32)t->tex.data;

            // VRAM: 6 MB on Old 3DS, 10 MB on New 3DS
            if(addr >= 0x1F000000 && addr < 0x1FA00000)
            {
                t->vram = 1;
                vram_bytes += bytes;
            }
            else
            {
                // not really in VRAM: use it as a normal texture
                I_Log("GXTex: VRAM texture at %08x is outside of VRAM", addr);
                C3D_TexDelete(&t->tex);
            }
        }
    }

    if(!t->vram && !C3D_TexInit(&t->tex, (u16)w, (u16)h, fmt))
    {
        // Linear memory full: free everything dispensable and try once more
        u32 saved = tex_budget;
        tex_budget = 0;
        EvictFor(0);
        tex_budget = saved;
        ReapZombies(1);

        if(!C3D_TexInit(&t->tex, (u16)w, (u16)h, fmt))
        {
            free(t);
            I_Log("GXTex: linear memory exhausted (%ix%i)", w, h);
            return NULL;
        }
    }

    C3D_TexSetFilter(&t->tex, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&t->tex, GPU_REPEAT, GPU_REPEAT);

    t->w = (u16)w;
    t->h = (u16)h;
    t->key = key;
    t->frame = gx_frame;
    t->bytes = bytes;
    t->fmt = (int)fmt;
    t->upframe = gx_frame;

    slot = TexHash(key);
    t->hnext = tex_hash[slot];
    tex_hash[slot] = t;
    LruPushFront(t);

    tex_bytes_total += bytes;
    tex_count++;

    return t;
}

//
// public functions
//

void GXTex_Init(void)
{
    int x, y;
    u32 freemem;

    for(y = 0; y < 8; y++)
    {
        for(x = 0; x < 8; x++)
        {
            morton_tab[(y << 3) | x] =
                (u8)((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) |
                     ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3));
        }
    }

    for(y = 0; y < 8; y++)
    {
        for(x = 0; x < 8; x++)
        {
            tile_x[morton_tab[(y << 3) | x]] = (u8)x;
            tile_y[morton_tab[(y << 3) | x]] = (u8)y;
        }
    }

    if(!tex_work)
    {
        tex_work = (u32*)linearAlloc(sizeof(u32) * TEX_MAX_DIM * TEX_MAX_DIM);

        if(!tex_work)
            I_Error("GXTex: no memory for the work buffer");
    }

    memset(tex_hash, 0, sizeof(tex_hash));
    lru_first = lru_last = NULL;
    tex_bytes_total = 0;
    tex_count = 0;

    // About 60% of the free linear memory as texture budget (max. 48 MB)
    freemem = linearSpaceFree();
    tex_budget = (u32)(((u64)freemem * 6) / 10);

    if(tex_budget > (48u << 20))
        tex_budget = (48u << 20);

    I_Log("GXTex: linear memory free %u KB, texture budget %u KB",
        freemem >> 10, tex_budget >> 10);
}

unsigned GXTex_UsedBytes(void)
{
    return tex_bytes_total;
}

unsigned GXTex_Budget(void)
{
    return tex_budget;
}

void GXTex_Shutdown(void)
{
    while(lru_first)
        FreeTex(lru_first);

    ReapZombies(1);
}

// Frees all world and sprite textures (new level): the VRAM starts empty again
// and does not fill up with textures of earlier levels.
void GXTex_ReleaseLevel(void)
{
    gxtex_t* t = lru_first;

    // the previous frame must be done before the memory goes
    gspWaitForVBlank();
    gspWaitForVBlank();

    while(t)
    {
        gxtex_t* next = t->lnext;
        u32 kind = t->key >> 28;

        if(!t->fixed && (kind == GXK_WORLD || kind == GXK_SPRITE))
            FreeTex(t);

        t = next;
    }

    ReapZombies(1);
}

// texture data in VRAM (KB), shown in the dev stats
int GXTex_VramKB(void)
{
    return (int)(vram_bytes >> 10);
}

int GXTex_VramFreeKB(void)
{
    return (int)(vramSpaceFree() >> 10);
}

void GXTex_Touch(gxtex_t* t)
{
    // Once per frame is enough: textures of the current frame are never freed (the eviction
    // skips them in EvictFor). Moving it in the list every time touched three textures in memory
    // (slow without L2 cache on the Old 3DS), and floors and ceilings alternate.
    if(t->frame == gx_frame)
        return;

    t->frame = gx_frame;

    if(lru_first != t)
    {
        LruUnlink(t);
        LruPushFront(t);
    }
}

gxtex_t* GXTex_Find(uint32 key)
{
    gxtex_t* t;

    for(t = tex_hash[TexHash(key)]; t; t = t->hnext)
    {
        if(t->key == key)
        {
            GXTex_Touch(t);
            return t;
        }
    }

    return NULL;
}

void GXTex_SetWrap(gxtex_t* t, GPU_TEXTURE_WRAP_PARAM s, GPU_TEXTURE_WRAP_PARAM tt)
{
    C3D_TexSetWrap(&t->tex, s, tt);

    if(t->has2)
        C3D_TexSetWrap(&t->tex2, s, tt);
}

C3D_Tex* GXTex_C3D(gxtex_t* t)
{
    return (t->has2 && t->cur) ? &t->tex2 : &t->tex;
}

int GXTex_Width(const gxtex_t* t)
{
    return t ? t->w : 0;
}

int GXTex_Height(const gxtex_t* t)
{
    return t ? t->h : 0;
}

static int TransparentIndex0(int trans0, const uint16* pal)
{
    if(trans0 == GXT_TRANS0_ALWAYS)
        return 1;

    if(trans0 == GXT_TRANS0_IFBLACK)
        return (pal[0] == 0);

    return 0;
}

// If a texture is rewritten in a later frame, it alternates
// between two buffers: the GPU may still be reading the old one.
static void SwitchUploadBuffer(gxtex_t* t)
{
    if(t->upframe != gx_frame)
    {
        if(!t->has2)
        {
            if(C3D_TexInit(&t->tex2, t->w, t->h, (GPU_TEXCOLOR)t->fmt))
            {
                C3D_TexSetFilter(&t->tex2, GPU_NEAREST, GPU_NEAREST);
                C3D_TexSetWrap(&t->tex2, GPU_REPEAT, GPU_REPEAT);
                t->has2 = 1;
                tex_bytes_total += t->bytes;
            }
        }

        if(t->has2)
            t->cur ^= 1;

        t->upframe = gx_frame;
    }
}

//
// Copies into VRAM
// The CPU may not write into VRAM, the data goes there by DMA (C3D_SyncTextureCopy).
// C3D_SyncTextureCopy can return too early while the previous frame is still being
// transferred, which left rows of pixels wrong in textures created during the
// game. Therefore the copies are queued (with their own copy of the data) and
// put into the GX queue of the next frame (GXTex_StartVram), so that they run in order.
//

#define MAX_VRAMJOBS    1024

// The GX queue holds 32 commands, the frame itself needs about 10
#define MAX_FRAMEJOBS   12

static u32* inflight[MAX_FRAMEJOBS];
static int  inflight_count = 0;

// Sources of the bulk copies: C3D_SyncTextureCopy may return before the copy is
// done, so they are only freed once the next frame has started (the GX queue is empty then)
static u32* deferred[MAX_VRAMJOBS];
static int  deferred_count = 0;

typedef struct
{
    gxtex_t*    t;
    u32*        src;
    u32         size;
} vramjob_t;

static vramjob_t    vjobs[MAX_VRAMJOBS];
static int          vjob_count = 0;

static void RunVramJob(const vramjob_t* job)
{
    GSPGPU_FlushDataCache(job->src, job->size);
    C3D_SyncTextureCopy(job->src, 0, (u32*)job->t->tex.data, 0, job->size, 8);
    deferred[deferred_count++] = job->src;
    job->t->pending = 0;
}

static void QueueVramCopy(gxtex_t* t, C3D_Tex* c3d)
{
    vramjob_t job;

    job.t = t;
    job.size = c3d->size;
    job.src = (vjob_count < MAX_VRAMJOBS) ? (u32*)linearAlloc(job.size) : NULL;

    if(!job.src)
    {
        // no room for a queued copy: copy at once
        job.src = tex_work;
        GSPGPU_FlushDataCache(job.src, job.size);
        C3D_SyncTextureCopy(job.src, 0, (u32*)c3d->data, 0, job.size, 8);
        return;
    }

    memcpy(job.src, tex_work, job.size);
    t->pending = 1;
    vjobs[vjob_count++] = job;
}

// Many copies at once (level load): runs them at once and waits for each.
// Called before C3D_FrameBegin, while the GX queue is running.
void GXTex_FlushVram(void)
{
    int i;

    if(vjob_count <= MAX_FRAMEJOBS)
        return;

    // lets the frame that may still be in flight finish
    gspWaitForVBlank();
    gspWaitForVBlank();

    for(i = 0; i < vjob_count; i++)
        RunVramJob(&vjobs[i]);

    vjob_count = 0;
}

// Few copies (during the game): puts them into the GX queue of this frame.
// Called after C3D_FrameBegin. The queue is stopped until C3D_FrameEnd and runs
// in order, so the copies are done before the frame draws, and after the previous frame.
void GXTex_StartVram(void)
{
    int i;

    // the previous frame is done: its copy sources can go
    for(i = 0; i < inflight_count; i++)
        linearFree(inflight[i]);
    inflight_count = 0;

    for(i = 0; i < deferred_count; i++)
        linearFree(deferred[i]);
    deferred_count = 0;

    for(i = 0; i < vjob_count; i++)
    {
        GSPGPU_FlushDataCache(vjobs[i].src, vjobs[i].size);
        GX_TextureCopy(vjobs[i].src, 0, (u32*)vjobs[i].t->tex.data, 0, vjobs[i].size, 8);
        vjobs[i].t->pending = 0;
        inflight[inflight_count++] = vjobs[i].src;
    }

    vjob_count = 0;
}

// drops the queued copy of a texture that is deleted
static void CancelVramJob(gxtex_t* t)
{
    int i;

    for(i = 0; i < vjob_count; i++)
    {
        if(vjobs[i].t == t)
        {
            linearFree(vjobs[i].src);
            vjobs[i] = vjobs[--vjob_count];
            break;
        }
    }

    t->pending = 0;
}

// Uploads the converted image in tex_work into the texture
static void UploadWork(gxtex_t* t)
{
    C3D_Tex* c3d;

    SwitchUploadBuffer(t);
    c3d = GXTex_C3D(t);

    if(c3d == &t->tex && t->vram)
        QueueVramCopy(t, c3d);
    else
    {
        // The CPU writes the texture through its data cache: flush it, or the GPU reads
        // old memory until the cache happens to write it back (a new sky texture stayed
        // black for a few frames after loading a level, longer on the Old 3DS)
        C3D_TexUpload(c3d, tex_work);
        GSPGPU_FlushDataCache(c3d->data, c3d->size);
    }
}

//
// GXTex_Create4
// 4 bits per pixel, low nibble = left pixel (DS format)
//

gxtex_t* GXTex_Create4(uint32 key, int w, int h, const byte* data, int srch,
                       const uint16* pal16, int trans0)
{
    gxtex_t* t;
    u16 lut[16];
    u16* dst;
    int tx, ty, m;
    int clear0;

    if((t = GXTex_Find(key)) != NULL)
        return t;

    if(!(t = AllocTex(key, w, h, GPU_RGBA5551, 2)))
        return NULL;

    clear0 = TransparentIndex0(trans0, pal16);

    for(m = 0; m < 16; m++)
        lut[m] = ConvColor(pal16[m], !(clear0 && m == 0));

    // Write tile by tile in memory order (sequential accesses)
    dst = (u16*)tex_work;

    for(ty = 0; ty < (h >> 3); ty++)
    {
        for(tx = 0; tx < (w >> 3); tx++)
        {
            int bx = tx << 3;
            int by = ty << 3;

            for(m = 0; m < 64; m++)
            {
                int px = bx + tile_x[m];
                int py = by + tile_y[m];
                int i = (py * w) + px;

                *dst++ = (py < srch) ?
                    lut[(data[i >> 1] >> ((i & 1) << 2)) & 15] : lut[0];
            }
        }
    }

    UploadWork(t);
    return t;
}

//
// Common conversion for 8-bit sources
//

static void Convert8(gxtex_t* t, const byte* data, int srcw, int srch,
                     int srcpitch, const uint16* pal256, int trans0)
{
    u16 lut[256];
    u16* dst;
    int tx, ty, m;
    int w = t->w;
    int h = t->h;
    int clear0 = TransparentIndex0(trans0, pal256);

    for(m = 0; m < 256; m++)
        lut[m] = ConvColor(pal256[m], !(clear0 && m == 0));

    // Write tile by tile in memory order (sequential accesses)
    dst = (u16*)tex_work;

    for(ty = 0; ty < (h >> 3); ty++)
    {
        for(tx = 0; tx < (w >> 3); tx++)
        {
            int bx = tx << 3;
            int by = ty << 3;

            if(bx >= srcw || by >= srch)
            {
                // Tile entirely outside the source
                for(m = 0; m < 64; m++)
                    *dst++ = lut[0];

                continue;
            }

            if(bx + 8 <= srcw && by + 8 <= srch)
            {
                // Tile entirely inside the source: no bounds checks
                const byte* src = data + (by * srcpitch) + bx;

                for(m = 0; m < 64; m++)
                    *dst++ = lut[src[(tile_y[m] * srcpitch) + tile_x[m]]];

                continue;
            }

            for(m = 0; m < 64; m++)
            {
                int px = bx + tile_x[m];
                int py = by + tile_y[m];

                *dst++ = (px < srcw && py < srch) ?
                    lut[data[(py * srcpitch) + px]] : lut[0];
            }
        }
    }

    UploadWork(t);
}

gxtex_t* GXTex_Create8(uint32 key, int w, int h, const byte* data,
                       int srcw, int srch, int srcpitch,
                       const uint16* pal256, int trans0)
{
    gxtex_t* t;

    if((t = GXTex_Find(key)) != NULL)
        return t;

    if(!(t = AllocTex(key, w, h, GPU_RGBA5551, 2)))
        return NULL;

    Convert8(t, data, srcw, srch, srcpitch, pal256, trans0);
    return t;
}

void GXTex_Update8(gxtex_t* t, const byte* data, int srcw, int srch,
                   int srcpitch, const uint16* pal256, int trans0)
{
    if(!t)
        return;

    Convert8(t, data, srcw, srch, srcpitch, pal256, trans0);
}

//
// RGBA8 (0xRRGGBBAA per pixel)
//

gxtex_t* GXTex_CreateRGBA(uint32 key, int w, int h)
{
    gxtex_t* t;

    if((t = GXTex_Find(key)) != NULL)
        return t;

    t = AllocTex(key, w, h, GPU_RGBA8, 4);

    if(t)
        t->fixed = 1;

    return t;
}

void GXTex_UpdateRGBA(gxtex_t* t, const uint32* rgba, int srcw, int srch)
{
    int x, y;
    int w, h;

    if(!t)
        return;

    w = t->w;
    h = t->h;

    for(y = 0; y < h; y++)
    {
        for(x = 0; x < w; x++)
        {
            u32 c = 0;

            if(x < srcw && y < srch)
                c = rgba[(y * srcw) + x];

            tex_work[SwizzleIndex(x, y, w)] = c;
        }
    }

    UploadWork(t);
}
