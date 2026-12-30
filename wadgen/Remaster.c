//**************************************************************
//**************************************************************
//	Remaster.c
//
//	Builds DOOM64.WAD and DOOMSND.SF2 from the files of the 2020
//	remaster alone (DOOM64.WAD, Doom64.kpf and DOOMSND.DLS), without
//	the N64 ROM.
//	The lumps get the same format and order as the ones WadGen makes
//	from the ROM (see WGen_Process), so the game sees no difference;
//	the Lost Levels (MAP34-MAP40) come with it.
//
//	The remaster keeps textures, sprites and graphics as PNG files
//	with the same pixels and palettes (only the format differs), its
//	palettes are our 5 bit values times 8, and its sound effects are
//	ours with every sample doubled. tools/wadcompare.py shows what
//	still differs from a WAD made from the ROM.
//**************************************************************
//**************************************************************

#include <stdlib.h>
#include <string.h>

#include "WadGen.h"
#include "Files.h"
#include "Mem.h"
#include "Wad.h"
#include "Sound.h"
#include "SndFont.h"
#include "Kpf.h"
#include "Remaster.h"

//
// The remaster WAD
//

typedef struct
{
    char    name[9];
    char    section;        // 'S' sprites, 'T' textures, 'D' sounds (DS), 'M' music (DM), 0 = none
    byte*   data;
    int     size;
} rlump_t;

static cache    rwad = NULL;
static int      rwadsize = 0;
static rlump_t* rlumps = NULL;
static int      numrlumps = 0;

//
// The converted lumps wait here and are written at the end in the order of the ROM's WAD, so
// the conversion can run in the order of the ROM (with the same progress lines).
//

enum
{
    OUT_SPRITES,
    OUT_PALETTES,
    OUT_TEXTURES,
    OUT_GFX,
    OUT_HUD,
    OUT_GFXEND,
    OUT_MUSIC,
    OUT_SOUNDS,
    OUT_SYMBOLS,
    OUT_SFONT,
    OUT_STATUS,
    OUT_LOADING,
    OUT_MAPS,
    NUMOUTGROUPS
};

typedef struct
{
    int         group;
    char        name[9];
    int         size;
    byte*       data;
    const char* file;       // a file of the Content folder instead of data
} outlump_t;

static outlump_t*   outlumps = NULL;
static int          numoutlumps = 0;
static int          maxoutlumps = 0;
static int          outgroup = OUT_SPRITES;

static outlump_t* R_NewOut(void)
{
    outlump_t* out;

    if(numoutlumps == maxoutlumps)
    {
        maxoutlumps = maxoutlumps ? maxoutlumps * 2 : 1024;
        outlumps = (outlump_t*)realloc(outlumps, sizeof(outlump_t) * maxoutlumps);

        if(!outlumps)
            WGen_Complain("Remaster: out of memory");
    }

    out = &outlumps[numoutlumps++];
    memset(out, 0, sizeof(*out));
    out->group = outgroup;
    return out;
}

static void R_Out(const char* name, int size, const byte* data)
{
    outlump_t* out = R_NewOut();

    strncpy(out->name, name, 8);
    out->size = size;

    if(size > 0)
    {
        out->data = (byte*)Mem_Alloc(size);
        memcpy(out->data, data, size);
    }
}

static void R_OutFile(const char* file)
{
    R_NewOut()->file = file;
}

static void R_WriteOut(void (*addlumpfile)(const char*))
{
    int group;
    int i;

    for(group = 0; group < NUMOUTGROUPS; group++)
    {
        for(i = 0; i < numoutlumps; i++)
        {
            outlump_t* out = &outlumps[i];

            if(out->group != group)
                continue;

            if(out->file)
                addlumpfile(out->file);
            else
                Wad_AddOutputLump(out->name, out->size, out->data);

            if(out->data)
                Mem_Free((void**)&out->data);
        }
    }

    free(outlumps);
    outlumps = NULL;
    numoutlumps = maxoutlumps = 0;
}

static int Get32(const byte* p)
{
    return (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

static int GetBE32(const byte* p)
{
    return (int)(((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | (unsigned)p[3]);
}

static bool R_OpenWad(const char* file)
{
    int dir;
    int i;
    char section = 0;

    rwadsize = File_Read(file, &rwad);

    if(rwadsize < 12 || memcmp(rwad, "IWAD", 4))
        return false;

    numrlumps = Get32(rwad + 4);
    dir = Get32(rwad + 8);

    if(numrlumps <= 0 || dir < 12 || dir + numrlumps * 16 > rwadsize)
        return false;

    rlumps = (rlump_t*)Mem_Alloc(sizeof(rlump_t) * numrlumps);

    for(i = 0; i < numrlumps; i++)
    {
        const byte* entry = rwad + dir + i * 16;
        rlump_t* l = &rlumps[i];
        int pos = Get32(entry);

        l->size = Get32(entry + 4);
        memcpy(l->name, entry + 8, 8);
        l->name[8] = 0;
        l->name[0] &= 0x7F;

        if(pos < 0 || l->size < 0 || pos + l->size > rwadsize)
            return false;

        l->data = rwad + pos;

        if(!strcmp(l->name, "S_START")) section = 'S';
        else if(!strcmp(l->name, "T_START")) section = 'T';
        else if(!strcmp(l->name, "DS_START")) section = 'D';
        else if(!strcmp(l->name, "DM_START")) section = 'M';
        else if(strlen(l->name) > 4 && !strcmp(l->name + strlen(l->name) - 4, "_END"))
        {
            l->section = 0;
            section = 0;
            continue;
        }
        else
        {
            l->section = section;
            continue;
        }

        l->section = 0;     // the start marker itself
    }

    return true;
}

static rlump_t* R_Find(const char* name, char section)
{
    int i;

    for(i = 0; i < numrlumps; i++)
    {
        if(rlumps[i].section == section && !strcmp(rlumps[i].name, name))
            return &rlumps[i];
    }

    return NULL;
}

//
// PNG
//

typedef struct
{
    int     w;
    int     h;
    int     depth;
    int     color;          // 3 = indexed, 6 = RGBA
    byte*   pixels;         // indexed: one byte per pixel, RGBA: four
    int     numcolors;      // entries in PLTE
    byte    plte[256 * 3];
    int     transparent;    // first palette entry with alpha 0 in tRNS, -1 = none
    bool    hasgrab;
    int     grabx;
    int     graby;
} png_t;

static int Png_Paeth(int a, int b, int c)
{
    int p = a + b - c;
    int pa = abs(p - a);
    int pb = abs(p - b);
    int pc = abs(p - c);

    if(pa <= pb && pa <= pc)
        return a;

    return (pb <= pc) ? b : c;
}

static bool Png_Read(const rlump_t* lump, png_t* png)
{
    const byte* data = lump->data;
    int size = lump->size;
    byte* idat = NULL;
    int idatlen = 0;
    byte* raw;
    int rawlen;
    int stride;
    int bpp;
    int pos = 8;
    int x;
    int y;

    memset(png, 0, sizeof(*png));
    png->transparent = -1;

    if(size < 8 || memcmp(data, "\x89PNG\r\n\x1a\n", 8))
        return false;

    idat = (byte*)Mem_Alloc(size);

    while(pos + 12 <= size)
    {
        int len = GetBE32(data + pos);
        const byte* body = data + pos + 8;

        if(len < 0 || pos + 12 + len > size)
            break;

        if(!memcmp(data + pos + 4, "IHDR", 4))
        {
            png->w = GetBE32(body);
            png->h = GetBE32(body + 4);
            png->depth = body[8];
            png->color = body[9];
        }
        else if(!memcmp(data + pos + 4, "PLTE", 4))
        {
            png->numcolors = (len / 3 > 256) ? 256 : len / 3;
            memcpy(png->plte, body, png->numcolors * 3);
        }
        else if(!memcmp(data + pos + 4, "tRNS", 4))
        {
            int i;

            for(i = 0; i < len && png->transparent < 0; i++)
            {
                if(body[i] == 0)
                    png->transparent = i;
            }
        }
        else if(!memcmp(data + pos + 4, "grAb", 4) && len >= 8)
        {
            png->hasgrab = true;
            png->grabx = GetBE32(body);
            png->graby = GetBE32(body + 4);
        }
        else if(!memcmp(data + pos + 4, "IDAT", 4))
        {
            memcpy(idat + idatlen, body, len);
            idatlen += len;
        }

        pos += 12 + len;
    }

    if(png->w <= 0 || png->h <= 0 || png->w > 1024 || png->h > 1024 || idatlen < 2 ||
        !((png->color == 3 && (png->depth == 4 || png->depth == 8)) || (png->color == 6 && png->depth == 8)))
    {
        Mem_Free((void**)&idat);
        return false;
    }

    bpp = (png->color == 6) ? 4 : 1;
    stride = (png->w * png->depth * bpp + 7) / 8;
    rawlen = (stride + 1) * png->h;
    raw = (byte*)Mem_Alloc(rawlen);

    // zlib stream: 2 byte header, deflate data, adler32
    if(!Kpf_Inflate(idat + 2, idatlen - 2, raw, rawlen))
    {
        Mem_Free((void**)&raw);
        Mem_Free((void**)&idat);
        return false;
    }

    Mem_Free((void**)&idat);

    // undo the filters, row by row (in place: the previous row is already done)
    for(y = 0; y < png->h; y++)
    {
        byte* line = raw + y * (stride + 1) + 1;
        byte* prev = (y > 0) ? line - (stride + 1) : NULL;
        int filter = line[-1];

        for(x = 0; x < stride; x++)
        {
            int a = (x >= bpp) ? line[x - bpp] : 0;
            int b = prev ? prev[x] : 0;
            int c = (prev && x >= bpp) ? prev[x - bpp] : 0;

            if(filter == 1)
                line[x] = (byte)(line[x] + a);
            else if(filter == 2)
                line[x] = (byte)(line[x] + b);
            else if(filter == 3)
                line[x] = (byte)(line[x] + ((a + b) >> 1));
            else if(filter == 4)
                line[x] = (byte)(line[x] + Png_Paeth(a, b, c));
        }
    }

    png->pixels = (byte*)Mem_Alloc(png->w * png->h * bpp);

    for(y = 0; y < png->h; y++)
    {
        const byte* line = raw + y * (stride + 1) + 1;

        if(png->depth == 8)
            memcpy(png->pixels + y * png->w * bpp, line, png->w * bpp);
        else
        {
            for(x = 0; x < png->w; x++)
                png->pixels[y * png->w + x] = (x & 1) ? (line[x >> 1] & 15) : (line[x >> 1] >> 4);
        }
    }

    Mem_Free((void**)&raw);
    return true;
}

// The game draws palette entry 0 of a sprite as transparent. The sprites the remaster redrew
// (health items) have their transparent color elsewhere: swap it with entry 0. Only for those:
// the weapons keep their pixels as they are (they are the same as from the ROM).
static void Png_TransparentToZero(png_t* png)
{
    int t = png->transparent;
    int i;
    byte c[3];

    if(t <= 0 || t >= png->numcolors)
        return;

    for(i = 0; i < png->w * png->h; i++)
    {
        if(png->pixels[i] == t)
            png->pixels[i] = 0;
        else if(png->pixels[i] == 0)
            png->pixels[i] = (byte)t;
    }

    memcpy(c, png->plte, 3);
    memcpy(png->plte, png->plte + t * 3, 3);
    memcpy(png->plte + t * 3, c, 3);
}

static void Png_Free(png_t* png)
{
    if(png->pixels)
        Mem_Free((void**)&png->pixels);
}

// The PNG palette as DS colors (count entries, missing ones black)
static void Png_Palette(const png_t* png, short* out, int count)
{
    int i;

    for(i = 0; i < count; i++)
    {
        if(i < png->numcolors)
            out[i] = (short)RGBDS(png->plte[i * 3], png->plte[i * 3 + 1], png->plte[i * 3 + 2]);
        else
            out[i] = 0;
    }
}

//
// Our lump formats (the same as Wad_AddOutputSprite, Wad_AddOutputTexture, ...)
//

static int Pad(int n, int to)
{
    return (n + to - 1) / to * to;
}

// The smallest power of two from 8 to 256 that is not smaller than n (Wad_GetPadDims)
static int Pow2(int n)
{
    int mask;

    for(mask = 8; mask <= 256; mask <<= 1)
    {
        if(n <= mask)
            return mask;
    }

    return n;
}

static int SizeDS(int size)
{
    int code = 0;

    while(code < 5 && (8 << code) < size)
        code++;

    return code;
}

static void W16(byte* p, int v)
{
    p[0] = (byte)(v & 0xFF);
    p[1] = (byte)((v >> 8) & 0xFF);
}

static void R_AddSprite(const rlump_t* lump, bool weapon)
{
    png_t png;
    char palname[9];
    byte* out;
    int width;          // the width WadGen keeps (padded to 8 or 16)
    int outw;           // the width in the lump (power of two)
    int ext;
    int numtiles = 0;
    short tiles[8];
    int size;
    int pos;
    int x;
    int y;
    int s;

    if(!Png_Read(lump, &png) || png.color != 3)
        WGen_Complain("Remaster: sprite %s is not an indexed PNG", lump->name);

    width = Pad(png.w, png.depth == 4 ? 16 : 8);
    outw = Pow2(width);

    // 4 bit: 16 colors in the lump. 8 bit: the palette lump PALxxxx0 of the sprite, or, if it
    // has none (weapons, and the health items the remaster redrew), 256 colors in the lump.
    if(png.depth == 4)
        ext = 0;
    else
    {
        sprintf(palname, "PAL%.4s0", lump->name);
        ext = R_Find(palname, 0) ? 1 : 2;

        // the health items the remaster redrew: their transparent color is not entry 0
        if(ext == 2 && !weapon)
            Png_TransparentToZero(&png);

        for(s = 8; s < 256 && s <= width; s <<= 1)
        {
            if(width & s)
                tiles[numtiles++] = (short)SizeDS(s);
        }
    }

    size = 10 + (ext ? 2 + numtiles * 2 : 0) + (ext ? outw * png.h : outw * png.h / 2) +
        (ext == 0 ? 32 : (ext == 2 ? 512 : 0));
    out = (byte*)Mem_Alloc(size);

    W16(out, outw);
    W16(out + 2, png.h);
    W16(out + 4, png.hasgrab ? png.grabx : 0);
    W16(out + 6, png.hasgrab ? png.graby : 0);
    W16(out + 8, ext);
    pos = 10;

    if(ext)
    {
        W16(out + pos, numtiles);
        pos += 2;

        for(s = 0; s < numtiles; s++, pos += 2)
            W16(out + pos, tiles[s]);

        for(y = 0; y < png.h; y++)
            memcpy(out + pos + y * outw, png.pixels + y * png.w, png.w);

        pos += outw * png.h;
    }
    else
    {
        // two pixels per byte, the first in the low nibble
        for(y = 0; y < png.h; y++)
        {
            for(x = 0; x < png.w; x++)
            {
                byte v = png.pixels[y * png.w + x] & 15;
                out[pos + (y * outw + x) / 2] |= (x & 1) ? (byte)(v << 4) : v;
            }
        }

        pos += outw * png.h / 2;
    }

    if(ext != 1)
    {
        short pal[256];
        int count = ext ? 256 : 16;
        int i;

        Png_Palette(&png, pal, count);

        // WadGen makes the first color of the keys black
        if(!strcmp(lump->name, "RKEYA0") || !strcmp(lump->name, "YKEYA0") || !strcmp(lump->name, "BKEYA0"))
            pal[0] = 0;

        for(i = 0; i < count; i++, pos += 2)
            W16(out + pos, pal[i]);
    }

    R_Out(lump->name, size, out);
    Mem_Free((void**)&out);
    Png_Free(&png);
}

static void R_AddPalette(const rlump_t* lump)
{
    byte out[512];
    int i;

    for(i = 0; i < 256; i++)
    {
        const byte* c = lump->data + i * 3;
        W16(out + i * 2, (i * 3 + 2 < lump->size) ? RGBDS(c[0], c[1], c[2]) : 0);
    }

    R_Out(lump->name, 512, out);
}

static void R_AddTexture(const rlump_t* lump)
{
    png_t png;
    byte* out;
    short pal[256];
    int numpal;
    int size;
    int x;
    int y;
    int i;

    if(!Png_Read(lump, &png) || png.color != 3)
        WGen_Complain("Remaster: texture %s is not an indexed PNG", lump->name);

    // several palettes (animated colors) follow each other in PLTE, 16 colors each
    numpal = png.numcolors / 16;

    if(numpal < 1)
        numpal = 1;

    size = 4 + png.w * png.h / 2 + numpal * 32;
    out = (byte*)Mem_Alloc(size);

    out[0] = (byte)SizeDS(png.w);
    out[1] = (byte)SizeDS(png.h);
    W16(out + 2, numpal);

    for(y = 0; y < png.h; y++)
    {
        for(x = 0; x < png.w; x++)
        {
            byte v = png.pixels[y * png.w + x] & 15;
            out[4 + (y * png.w + x) / 2] |= (x & 1) ? (byte)(v << 4) : v;
        }
    }

    Png_Palette(&png, pal, numpal * 16);

    // The first color of SLIMEB is black in the remaster, a very dark green in the ROM. The
    // game draws a texture whose first color is 0 see-through, so take the one of the ROM.
    if(!strcmp(lump->name, "SLIMEB") && pal[0] == 0)
        pal[0] = (short)RGBDS(0, 8, 0);

    for(i = 0; i < numpal * 16; i++)
        W16(out + 4 + png.w * png.h / 2 + i * 2, pal[i]);

    R_Out(lump->name, size, out);
    Mem_Free((void**)&out);
    Png_Free(&png);
}

// The offsets of the HUD sprites as WadGen writes them from the ROM (the remaster's PNGs have
// none). The game draws these pictures at fixed places and does not use them; they only keep
// the lumps the same as from the ROM.
static const struct
{
    const char* name;
    short x;
    short y;
} hudoffsets[] =
{
    { "SPACE", -32, -80 }, { "MOUNTA", -32, -128 }, { "MOUNTB", -32, -112 }, { "MOUNTC", -32, -120 },
    { "SFONT", -160, -208 }, { "STATUS", -122, -192 }, { NULL, 0, 0 }
};

static void R_HudOffsets(const char* name, byte* out)
{
    int i;

    for(i = 0; hudoffsets[i].name; i++)
    {
        if(!strcmp(hudoffsets[i].name, name))
        {
            W16(out, hudoffsets[i].x);
            W16(out + 2, hudoffsets[i].y);
            return;
        }
    }
}

// A 256 color picture: graphics (8 byte header width, height, 0, 0) and HUD sprites (width,
// height, x and y offset); the pixels with the width padded, then the palette.
static void R_AddPicture(const char* name, bool hud)
{
    rlump_t* lump = R_Find(name, 0);
    png_t png;
    byte* out;
    short pal[256];
    int w;
    int h;
    int size;
    int y;
    int i;

    if(!lump || !Png_Read(lump, &png) || png.color != 3)
        WGen_Complain("Remaster: %s is missing or not an indexed PNG", name);

    w = hud ? Pad(png.w, png.depth == 4 ? 16 : 8) : Pad(png.w, 4);
    h = hud ? png.h : Pad(png.h, 4);
    size = 8 + w * h + 512;
    out = (byte*)Mem_Alloc(size);

    W16(out, w);
    W16(out + 2, h);
    if(hud)
        R_HudOffsets(name, out + 4);

    for(y = 0; y < png.h; y++)
        memcpy(out + 8 + y * w, png.pixels + y * png.w, png.w);

    Png_Palette(&png, pal, 256);

    for(i = 0; i < 256; i++)
        W16(out + 8 + w * h + i * 2, pal[i]);

    R_Out(name, size, out);
    Mem_Free((void**)&out);
    Png_Free(&png);
}

// SYMBOLS and SFONT are RGBA in the remaster and larger (new characters below): the original
// area at the top left. The game draws STATUS (labels, keys) with the palette of SYMBOLS, so the
// palette starts as the one of STATUS. A color that is not in it goes into a slot that no pixel
// of STATUS uses. Index 0 is transparent.
static int R_FindColor(const unsigned* pal, int numcolors, unsigned c)
{
    int i;

    for(i = 1; i < numcolors; i++)
    {
        if(pal[i] == c)
            return i;
    }

    return -1;
}

static void R_AddRGBAPicture(const char* name, int w, int h, bool hud)
{
    rlump_t* lump = R_Find(name, 0);
    rlump_t* status = R_Find("STATUS", 0);
    png_t png;
    png_t ref;
    byte* out;
    unsigned colors[256];
    bool used[256];
    int added = 0;
    int size;
    int x;
    int y;
    int i;

    if(!lump || !Png_Read(lump, &png) || png.color != 6 || png.w < w || png.h < h)
        WGen_Complain("Remaster: %s is missing or not the expected RGBA PNG", name);

    if(!status || !Png_Read(status, &ref) || ref.color != 3)
        WGen_Complain("Remaster: STATUS is missing or not an indexed PNG");

    size = 8 + w * h + 512;
    out = (byte*)Mem_Alloc(size);

    W16(out, w);
    W16(out + 2, h);

    if(hud)
        R_HudOffsets(name, out + 4);

    for(i = 0; i < 256; i++)
    {
        const byte* c = ref.plte + i * 3;

        colors[i] = (i < ref.numcolors) ? RGBDS(c[0], c[1], c[2]) : 0;
        used[i] = (i == 0);
    }

    for(i = 0; i < ref.w * ref.h; i++)
        used[ref.pixels[i]] = true;

    Png_Free(&ref);

    for(y = 0; y < h; y++)
    {
        for(x = 0; x < w; x++)
        {
            const byte* p = png.pixels + (y * png.w + x) * 4;
            unsigned c;
            int idx;

            // only fully transparent pixels are transparent: the original has no partly
            // transparent ones
            if(p[3] == 0)
            {
                out[8 + y * w + x] = 0;
                continue;
            }

            c = RGBDS(p[0], p[1], p[2]);
            idx = R_FindColor(colors, 256, c);

            if(idx < 0)
            {
                for(idx = 1; idx < 256 && used[idx]; idx++)
                    ;

                if(idx == 256)
                    WGen_Complain("Remaster: %s has too many colors for the palette", name);

                colors[idx] = c;
                added++;
            }

            used[idx] = true;
            out[8 + y * w + x] = (byte)idx;
        }
    }

    if(added)
        WGen_Log("Remaster: %s: %d colors added to the palette of STATUS", name, added);

    for(i = 0; i < 256; i++)
        W16(out + 8 + w * h + i * 2, (int)colors[i]);

    R_Out(name, size, out);
    Mem_Free((void**)&out);
    Png_Free(&png);
}

//
// Sounds
//

// A sound effect of the remaster: WAV with 22050 Hz, every sample of ours doubled
static void R_AddWavSound(int num)
{
    char name[9];
    rlump_t* lump;
    const byte* pcm = NULL;
    int pcmlen = 0;
    int pos = 12;
    byte* out;
    int i;

    sprintf(name, "SFX_%03d", num);
    lump = R_Find(name, 'D');

    if(!lump || lump->size < 12 || memcmp(lump->data, "RIFF", 4))
        WGen_Complain("Remaster: sound %s is missing or not a WAV file", name);

    while(pos + 8 <= lump->size)
    {
        int len = Get32(lump->data + pos + 4);

        if(!memcmp(lump->data + pos, "data", 4))
        {
            pcm = lump->data + pos + 8;
            pcmlen = (pos + 8 + len > lump->size) ? lump->size - pos - 8 : len;
            break;
        }

        pos += 8 + len + (len & 1);
    }

    if(!pcm)
        WGen_Complain("Remaster: sound %s has no data", name);

    // every second 16 bit sample
    out = (byte*)Mem_Alloc(pcmlen / 2 + 2);

    for(i = 0; i < pcmlen / 4; i++)
    {
        out[i * 2] = pcm[i * 4];
        out[i * 2 + 1] = pcm[i * 4 + 1];
    }

    R_Out(name, (pcmlen / 4) * 2, out);
    Mem_Free((void**)&out);
}

//
// DOOMSND.DLS: the instrument samples SFX_000-SFX_032 (the same bytes as in the ROM) for the
// WAD, and the music instruments for DOOMSND.SF2. The DLS has the key ranges, root keys and
// loops of the ROM, but per instrument only one pan and release time (the remaster's averages
// of the values per key range): the music sounds like in the remaster.
//

#define DLS_MAXWAVES    256

typedef struct
{
    const byte* id;
    const byte* body;
    int         len;
} riff_t;

typedef struct
{
    bool        set;
    int         unity;
    bool        loop;
    int         loopstart;
    int         looplen;
} dlswsmp_t;

typedef struct
{
    int         offset;     // in the wave pool, for the pool table
    const byte* pcm;
    int         len;
    dlswsmp_t   wsmp;
} dlswave_t;

typedef struct
{
    bool        haspan;
    int         pan;
    bool        hasattack;
    int         attack;
    bool        hasrelease;
    int         release;
} dlsart_t;

static int Get16(const byte* p)
{
    return p[0] | (p[1] << 8);
}

static bool Riff_Next(const byte** p, const byte* end, riff_t* c)
{
    int len;

    if(end - *p < 8)
        return false;

    len = Get32(*p + 4);

    if(len < 0 || len > end - *p - 8)
        return false;

    c->id = *p;
    c->body = *p + 8;
    c->len = len;
    *p += 8 + len + (len & 1);

    if(*p > end)
        *p = end;

    return true;
}

static bool Riff_Is(const riff_t* c, const char* id)
{
    return !memcmp(c->id, id, 4);
}

static bool Riff_IsList(const riff_t* c, const char* type)
{
    return Riff_Is(c, "LIST") && c->len >= 4 && !memcmp(c->body, type, 4);
}

static void Dls_Wsmp(const riff_t* c, dlswsmp_t* w)
{
    int size;

    if(c->len < 20)
        return;

    size = Get32(c->body);
    w->set = true;
    w->unity = Get16(c->body + 4);
    w->loop = (Get32(c->body + 16) > 0 && size + 16 <= c->len);

    if(w->loop)
    {
        w->loopstart = Get32(c->body + size + 8);
        w->looplen = Get32(c->body + size + 12);
    }
}

// the absolute connections (no source) of a LIST lart or lar2
static void Dls_Art(const riff_t* list, dlsart_t* art)
{
    const byte* p = list->body + 4;
    const byte* end = list->body + list->len;
    riff_t c;

    while(Riff_Next(&p, end, &c))
    {
        int size;
        int n;
        int i;

        if((!Riff_Is(&c, "art1") && !Riff_Is(&c, "art2")) || c.len < 8)
            continue;

        size = Get32(c.body);
        n = Get32(c.body + 4);

        for(i = 0; i < n && size + i * 12 + 12 <= c.len; i++)
        {
            const byte* conn = c.body + size + i * 12;
            int scale = Get32(conn + 8);
            int value;

            // source and control none; 0x80000000 is "minus infinity"
            if(Get16(conn) || Get16(conn + 2) || scale == (int)0x80000000)
                continue;

            // 16.16, rounded
            value = (scale >= 0) ? (scale + 32768) >> 16 : -((-scale + 32768) >> 16);

            switch(Get16(conn + 4))
            {
            case 0x0004:    // pan, 0.1 % as in SoundFonts
                art->haspan = true;
                art->pan = value;
                break;
            case 0x0206:    // volume envelope attack, timecents
                art->hasattack = true;
                art->attack = value;
                break;
            case 0x0209:    // volume envelope release, timecents
                art->hasrelease = true;
                art->release = value;
                break;
            default:
                break;
            }
        }
    }
}

static int Dls_ReadWaves(const riff_t* wvpl, dlswave_t* waves)
{
    const byte* p = wvpl->body + 4;
    const byte* end = wvpl->body + wvpl->len;
    riff_t c;
    int count = 0;

    while(Riff_Next(&p, end, &c))
    {
        const byte* q;
        riff_t sub;
        dlswave_t* w;

        if(!Riff_IsList(&c, "wave"))
            continue;

        if(count == DLS_MAXWAVES)
            WGen_Complain("DOOMSND.DLS of the remaster could not be read\n(it has too many samples)");

        w = &waves[count++];
        memset(w, 0, sizeof(*w));
        w->offset = (int)(c.id - (wvpl->body + 4));

        q = c.body + 4;

        while(Riff_Next(&q, c.body + c.len, &sub))
        {
            if(Riff_Is(&sub, "fmt "))
            {
                // PCM, mono, 22050 Hz, 16 bit, like the samples of the ROM
                if(sub.len < 16 || Get16(sub.body) != 1 || Get16(sub.body + 2) != 1 ||
                    Get32(sub.body + 4) != 22050 || Get16(sub.body + 14) != 16)
                {
                    WGen_Complain("DOOMSND.DLS of the remaster could not be read\n(sample %d is not 16 bit mono 22050 Hz)", count - 1);
                }
            }
            else if(Riff_Is(&sub, "data"))
            {
                w->pcm = sub.body;
                w->len = sub.len & ~1;
            }
            else if(Riff_Is(&sub, "wsmp"))
                Dls_Wsmp(&sub, &w->wsmp);
        }

        if(!w->pcm)
            WGen_Complain("DOOMSND.DLS of the remaster could not be read\n(sample %d has no data)", count - 1);
    }

    return count;
}

// the wave index of a pool table entry
static int Dls_WaveIndex(const riff_t* ptbl, const dlswave_t* waves, int numwaves, int cue)
{
    int i;

    if(ptbl && ptbl->len >= 8)
    {
        int size = Get32(ptbl->body);
        int n = Get32(ptbl->body + 4);

        if(cue >= 0 && cue < n && size + cue * 4 + 4 <= ptbl->len)
        {
            int offset = Get32(ptbl->body + size + cue * 4);

            for(i = 0; i < numwaves; i++)
            {
                if(waves[i].offset == offset)
                    return i;
            }
        }
    }

    // without a pool table: the cue is the index
    return (cue >= 0 && cue < numwaves) ? cue : -1;
}

static void Dls_AddInstrument(const riff_t* ins, const riff_t* ptbl, const dlswave_t* waves,
                              int numwaves)
{
    const byte* p = ins->body + 4;
    const byte* end = ins->body + ins->len;
    riff_t c;
    riff_t lrgn;
    dlsart_t art;
    int bank = -1;
    int program = 0;
    int zones = 0;

    memset(&art, 0, sizeof(art));
    memset(&lrgn, 0, sizeof(lrgn));

    while(Riff_Next(&p, end, &c))
    {
        if(Riff_Is(&c, "insh") && c.len >= 12)
        {
            bank = Get32(c.body + 4);
            program = Get32(c.body + 8) & 0x7F;
        }
        else if(Riff_IsList(&c, "lart") || Riff_IsList(&c, "lar2"))
            Dls_Art(&c, &art);
        else if(Riff_IsList(&c, "lrgn"))
            lrgn = c;
    }

    // the music uses bank 0 only (no drum instruments)
    if(bank != 0)
    {
        WGen_Log("Remaster: DOOMSND.DLS: instrument with bank %x skipped", bank);
        return;
    }

    SF_BeginPreset(0, program);

    p = lrgn.body ? lrgn.body + 4 : NULL;
    end = lrgn.body ? lrgn.body + lrgn.len : NULL;

    while(p && Riff_Next(&p, end, &c))
    {
        const byte* q;
        riff_t sub;
        dlsart_t rart = art;
        dlswsmp_t wsmp;
        sfzone_t zone;
        int keylo = 0;
        int keyhi = 127;
        int wave = -1;

        if(!Riff_IsList(&c, "rgn ") && !Riff_IsList(&c, "rgn2"))
            continue;

        memset(&wsmp, 0, sizeof(wsmp));
        q = c.body + 4;

        while(Riff_Next(&q, c.body + c.len, &sub))
        {
            if(Riff_Is(&sub, "rgnh") && sub.len >= 4)
            {
                keylo = Get16(sub.body);
                keyhi = Get16(sub.body + 2);
            }
            else if(Riff_Is(&sub, "wlnk") && sub.len >= 12)
                wave = Dls_WaveIndex(ptbl, waves, numwaves, Get32(sub.body + 8));
            else if(Riff_Is(&sub, "wsmp"))
                Dls_Wsmp(&sub, &wsmp);
            else if(Riff_IsList(&sub, "lart") || Riff_IsList(&sub, "lar2"))
                Dls_Art(&sub, &rart);
        }

        if(wave < 0)
        {
            WGen_Log("Remaster: DOOMSND.DLS: program %d has a region without a sample", program);
            continue;
        }

        // the region's sample settings, else the ones of the sample
        if(!wsmp.set)
            wsmp = waves[wave].wsmp;

        memset(&zone, 0, sizeof(zone));
        zone.keylo = keylo;
        zone.keyhi = keyhi;
        zone.haspan = (rart.haspan && rart.pan);
        zone.pan = rart.pan;
        zone.hasattack = rart.hasattack;
        zone.attack = rart.attack;
        zone.hasrelease = rart.hasrelease;
        zone.release = rart.release;
        zone.loop = wsmp.loop;
        zone.rootkey = wsmp.set ? wsmp.unity : 60;
        zone.sample = wave;

        SF_AddZone(&zone);
        zones++;
    }

    if(!zones)
        WGen_Log("Remaster: DOOMSND.DLS: program %d has no regions", program);
}

// All sounds, in the order of the ROM: the instrument samples SFX_000-SFX_032 (DOOMSND.DLS,
// for the WAD and the SoundFont), the sound effects (WAV lumps), then the SoundFont presets
static void R_AddSounds(const char* dlsfile)
{
    cache dls = NULL;
    dlswave_t* waves;
    riff_t c;
    riff_t lins;
    riff_t wvpl;
    riff_t ptbl;
    const byte* p;
    const byte* end;
    bool hasptbl = false;
    int size;
    int numwaves;
    int i;

    size = File_Read(dlsfile, &dls);

    if(size < 12 || memcmp(dls, "RIFF", 4) || memcmp(dls + 8, "DLS ", 4))
        WGen_Complain("DOOMSND.DLS of the remaster could not be read\n(it is not a DLS file)");

    memset(&lins, 0, sizeof(lins));
    memset(&wvpl, 0, sizeof(wvpl));
    memset(&ptbl, 0, sizeof(ptbl));

    p = dls + 12;
    end = dls + size;

    while(Riff_Next(&p, end, &c))
    {
        if(Riff_IsList(&c, "lins"))
            lins = c;
        else if(Riff_IsList(&c, "wvpl"))
            wvpl = c;
        else if(Riff_Is(&c, "ptbl"))
        {
            ptbl = c;
            hasptbl = true;
        }
    }

    if(!lins.body || !wvpl.body)
        WGen_Complain("DOOMSND.DLS of the remaster could not be read\n(it has no instruments or samples)");

    waves = (dlswave_t*)Mem_Alloc(sizeof(dlswave_t) * DLS_MAXWAVES);
    numwaves = Dls_ReadWaves(&wvpl, waves);

    // the samples: in the WAD and in the SoundFont
    SF_Setup();

    for(i = 0; i < numwaves; i++)
    {
        char name[20];
        const dlswave_t* w = &waves[i];

        sprintf(name, "SFX_%03d", i);
        WGen_UpdateProgress("Converting audio...");
        R_Out(name, w->len, w->pcm);

        if(w->wsmp.loop)
        {
            SF_AddSampleLooped(&soundfont, (cache)w->pcm, w->len, name, w->wsmp.loopstart,
                w->wsmp.loopstart + w->wsmp.looplen);
        }
        else
            SF_AddSampleLooped(&soundfont, (cache)w->pcm, w->len, name, -1, 0);
    }

    SF_EndSamples(&soundfont);
    SF_SetupModulators();

    for(i = numwaves; i < 124; i++)
    {
        WGen_UpdateProgress("Converting audio...");
        R_AddWavSound(i);
    }

    WGen_UpdateProgress("Building Soundfont Presets...");

    // the instruments
    p = lins.body + 4;
    end = lins.body + lins.len;

    while(Riff_Next(&p, end, &c))
    {
        if(Riff_IsList(&c, "ins "))
            Dls_AddInstrument(&c, hasptbl ? &ptbl : NULL, waves, numwaves);
    }

    SF_EndPresets(1);
    SF_FinalizeChunkSizes();

    Mem_Free((void**)&waves);
    Mem_Free((void**)&dls);
}

//**************************************************************
//**************************************************************
//	Remaster_Process
//
//	The whole WAD from the remaster files in the folder of wadfile.
//	Returns the number of Lost Levels (for the MAPINFO text).
//**************************************************************
//**************************************************************

static const char* const gfxnames[] =
{
    "USLEGAL", "TITLE", "EVIL", "FIRE", "CLOUD", "IDCRED1", "IDCRED2", "WMSCRED1", "WMSCRED2", "FINAL", NULL
};

static const char* const hudnames[] =
{
    "SPACE", "MOUNTA", "MOUNTB", "MOUNTC", NULL
};

int Remaster_Process(const char* wadfile, const char* folder, void (*addlumpfile)(const char*))
{
    path file;
    char name[9];
    int i;
    int maps = 0;
    int numsprites = 0;
    int numtextures = 0;
    bool weapons = false;

    if(!R_OpenWad(wadfile))
        WGen_Complain("Remaster: %s is not the DOOM64.WAD of the remaster", wadfile);

    if(!R_Find("MAP34", 0))
        WGen_Complain("Remaster: %s has no Lost Levels (MAP34): not the 2020 remaster?", wadfile);

    // the progress steps, for now about the number of lumps; exact once all is converted
    for(i = 0; i < numrlumps; i++)
    {
        if(rlumps[i].section == 'S' && rlumps[i].size > 0 && strncmp(rlumps[i].name, "GBLD", 4))
            numsprites++;
        else if(rlumps[i].section == 'T' && rlumps[i].size > 0)
            numtextures++;
    }

    WGen_SetTotalSteps(WGen_StepsDone() + (124 + 1 + numsprites + 6 + 11 + numtextures) +
        (numsprites + numtextures + 400));

    // Sounds and DOOMSND.SF2
    outgroup = OUT_SOUNDS;
    sprintf(file, "%s" PATH_SEP "DOOMSND.DLS", folder);
    R_AddSounds(file);

    // Music. The sound effect lumps of the ROM (SND...) only keep their place here: the game
    // plays the SFX_ lumps, and MAPINFO counts the music from DS_START.
    outgroup = OUT_MUSIC;
    R_Out("DS_START", 0, NULL);

    for(i = 0; sndlumpnames[i]; i++)
    {
        rlump_t* mus = !strncmp(sndlumpnames[i], "MUS", 3) ? R_Find(sndlumpnames[i], 'M') : NULL;

        if(!strncmp(sndlumpnames[i], "MUS", 3) && !mus)
            WGen_Complain("Remaster: music %s is missing", sndlumpnames[i]);

        R_Out(sndlumpnames[i], mus ? mus->size : 0, mus ? mus->data : NULL);
    }

    R_Out("DS_END", 0, NULL);

    // Sprites (without the green blood of the remaster, which the US ROM does not have)
    outgroup = OUT_SPRITES;
    R_Out("S_START", 0, NULL);

    for(i = 0; i < numrlumps; i++)
    {
        if(rlumps[i].section == 'S' && rlumps[i].size > 0 && strncmp(rlumps[i].name, "GBLD", 4))
        {
            WGen_UpdateProgress("Converting Sprites...");
            R_AddSprite(&rlumps[i], weapons);

            // all sprites after RECTO0 are weapons (as in Sprite.c)
            if(!strcmp(rlumps[i].name, "RECTO0"))
                weapons = true;
        }
    }

    R_Out("S_END", 0, NULL);

    // Sprite palettes (PALPLAY3 comes from the Content folder, as with the ROM)
    outgroup = OUT_PALETTES;

    for(i = 0; i < numrlumps; i++)
    {
        if(!rlumps[i].section && !strncmp(rlumps[i].name, "PAL", 3) &&
            strcmp(rlumps[i].name, "PALPLAY3") && rlumps[i].size == 768)
            R_AddPalette(&rlumps[i]);
    }

    R_OutFile("PALPLAY3.ACT");

    // HUD sprites
    outgroup = OUT_HUD;

    for(i = 0; hudnames[i]; i++)
    {
        WGen_UpdateProgress("Converting Hud Sprites...");
        R_AddPicture(hudnames[i], true);
    }

    outgroup = OUT_SFONT;
    WGen_UpdateProgress("Converting Hud Sprites...");
    R_AddRGBAPicture("SFONT", 256, 16, true);

    outgroup = OUT_STATUS;
    WGen_UpdateProgress("Converting Hud Sprites...");
    R_AddPicture("STATUS", true);

    // Graphics
    outgroup = OUT_GFX;
    R_Out("G_START", 0, NULL);

    for(i = 0; gfxnames[i]; i++)
    {
        WGen_UpdateProgress("Converting GFX...");
        R_AddPicture(gfxnames[i], false);
    }

    outgroup = OUT_SYMBOLS;
    WGen_UpdateProgress("Converting GFX...");
    R_AddRGBAPicture("SYMBOLS", 260, 116, false);

    outgroup = OUT_GFXEND;
    R_OutFile("IDLOGO.LMP");
    R_Out("G_END", 0, NULL);

    // Textures
    outgroup = OUT_TEXTURES;
    R_Out("T_START", 0, NULL);

    for(i = 0; i < numrlumps; i++)
    {
        if(rlumps[i].section == 'T' && rlumps[i].size > 0)
        {
            WGen_UpdateProgress("Converting Textures...");
            R_AddTexture(&rlumps[i]);
        }
    }

    R_Out("T_END", 0, NULL);

    outgroup = OUT_LOADING;
    R_OutFile("LOADING.BIN");

    // Maps, with the Lost Levels and Panic
    outgroup = OUT_MAPS;

    for(i = 1; i <= 40; i++)
    {
        rlump_t* map;

        sprintf(name, "MAP%02d", i);
        map = R_Find(name, 0);

        if(!map)
            continue;

        R_Out(name, map->size, map->data);

        if(i >= 34)
            maps++;
    }

    for(i = 1; i <= 3; i++)
    {
        rlump_t* demo;

        sprintf(name, "DEMO%iLMP", i);
        demo = R_Find(name, 0);

        if(demo)
            R_Out(name, demo->size, demo->data);
    }

    // now the exact number of steps: the lumps, then MAPINFO, ANIMDEFS, SKYDEFS, CHECKSUM,
    // ENDOFWAD and writing both files (WGen_Finish)
    WGen_SetTotalSteps(WGen_StepsDone() + numoutlumps + 7);
    R_WriteOut(addlumpfile);

    return maps;
}
