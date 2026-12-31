#include <ctype.h>

#include "doomdef.h"
#include "d_englsh.h"
#include "d_main.h"
#include "p_local.h"
#include "r_local.h"
#include "sounds.h"
#include "s_sound.h"
#include "w_wad.h"
#include "st_main.h"

extern int menuskullcounter;    // from m_main.c

//
// STATUS BAR DATA
//

#define NUMSYMBOLS      97
#define NUMSTATUSITEMS  8

typedef struct
{
    dboolean    active;
    dboolean    doDraw;
    int         delay;
    int         times;
} keyflash_t;

static keyflash_t flashCards[NUMCARDS];	/* INFO FOR FLASHING CARDS & SKULLS */

#define ST_HUDCOLOR     ARGB16(20, 31, 0, 0)
#define	FLASHDELAY      8       /* # of tics delay (1/30 sec) */
#define FLASHTIMES      6       /* # of times to flash new frag amount (EVEN!) */
#define ST_KEYX         64
#define ST_KEYY         172
#define ST_JMESSAGES    45
#define ST_MSGTIMEOUT   (5*TICRATE)
#define ST_MSGFADESTART (ST_MSGTIMEOUT - (1*TICRATE))
#define ST_MSGFADETIME  5
#define ST_FONTWHSIZE   8
#define ST_FONTNUMSET   32	//# of fonts per row in font pic
#define ST_FONTSTART    '!'	// the first font characters
#define ST_FONTEND      '_'	// the last font characters
#define ST_FONTSIZE     (ST_FONTEND - ST_FONTSTART + 1) // Calculate # of glyphs in font.


static rcolor       st_flashcolor;
// Strength of the screen flashes: alpha of the overlay in 256 steps (0..255). The values the
// formulas give (up to 80% for damage and BFG) cover the screen too much, so they are scaled down:
#define ST_DAMAGE_PERCENT   62      // damage (about 50% alpha at the maximum)
#define ST_FLASH_PERCENT    25      // BFG
#define ST_STRENGTH_PERCENT 50      // berserk
#define ST_BONUS_PERCENT    90      // item pickup
#define ST_INVUL_ALPHA      33      // invulnerability (13%; was 52%)
#define ST_SUITALPHA        33      // green tint of the radiation suit (13%; was 39%)

static int          st_suitalpha;     // radiation suit tint (green), drawn below the other flashes
static byte         st_flashalpha;
static int          st_msgtic = 0;
static int          st_msgalpha = 0xf0;
static char*        st_msg = NULL;

// "You found a secret area!" and "You found a secret item!" have their own line in yellow
// at the top (as in the remaster), so that a message that comes right after them (like the
// item that was picked up) does not replace them
static const char*  st_secretmsg = FOUNDSECRET;
static int          st_secrettic = 0;
static int          st_secretalpha = 0;
static int          lump_bfontnum;
static lumpinfo_t*  lump_bfont;
static short*       lump_sfont;
static short*       lump_status;
static byte*        st_fontbuffer;
static const uint16* st_sfontpal;
static const uint16* st_bfontpal;

//
// Fetch a glyph texture from a section of a sheet (and create it on first use)
//

static gxtex_t* ST_GlyphTexture(uint32 key, byte* sheet, int sheetwidth,
                                int x, int y, int w, int h,
                                int pw, int ph, const uint16* pal)
{
    gxtex_t* tex = GXTex_Find(key);

    if(tex)
        return tex;

    st_fontbuffer = R_CopyPic(sheet, x, y, h, pw, w, sheetwidth);

    return GXTex_Create8(key, pw, ph, st_fontbuffer, pw, ph, pw, pal, GXT_TRANS0_ALWAYS);
}

static void ST_DrawGlyphQuad(gxtex_t* tex, int x, int y, int w, int h)
{
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
    GX_Begin(GX_QUADS);
    GX_TexCoord(0, 0);
    GX_Vertex2((float)x, (float)y);
    GX_TexCoord((float)w, 0);
    GX_Vertex2((float)(w + x), (float)y);
    GX_TexCoord((float)w, (float)h);
    GX_Vertex2((float)(w + x), (float)(h + y));
    GX_TexCoord(0, (float)h);
    GX_Vertex2((float)x, (float)(h + y));
    GX_End();
}

#define ST_FONT1		16
#define ST_FONT2		42
#define ST_MISCFONT		10
#define ST_NUMBERS		0
#define ST_SKULLS		70
#define ST_THERMO		68
#define ST_MICONS		78

typedef struct
{
    int x;
    int y;
    int w;
    int h;
} fontmap_t;

//
// ST_ClearMessage
//

void ST_ClearMessage(void)
{
    st_msgtic = 0;
    st_msgalpha = 0xf0;
    st_msg = NULL;
}

static void ST_ClearSecretMessage(void)
{
    st_secrettic = 0;
    st_secretalpha = 0;
}

// Shows msg in the yellow line (a secret area from P_PlayerInSpecialSector, a secret item
// from P_TouchSpecialThing)
// shows a message right away, also while a menu pauses the game
void ST_ShowMessage(char* msg)
{
    ST_ClearMessage();
    st_msg = msg;
}

void ST_FoundSecret(const char* msg)
{
    st_secretmsg = msg;
    st_secrettic = 0;
    st_secretalpha = 0xf0;
}

//
// ST_Ticker
//

void ST_Ticker(void)
{
    int ind = 0;
    player_t* plyr;
    
    plyr = &players[consoleplayer];
    
    //
    // keycard stuff
    //
    
    /* */
    /* Tried to open a CARD or SKULL door? */
    /* */
    for(ind = 0; ind < NUMCARDS; ind++)
    {
        /* CHECK FOR INITIALIZATION */
        if(plyr->tryopen[ind])
        {
            plyr->tryopen[ind] = false;
            flashCards[ind].active = true;
            flashCards[ind].delay = FLASHDELAY;
            flashCards[ind].times = FLASHTIMES+1;
            flashCards[ind].doDraw = false;
        }
        
        /* MIGHT AS WELL DO TICKING IN THE SAME LOOP! */
        if(flashCards[ind].active && !--flashCards[ind].delay)
        {
            flashCards[ind].delay = FLASHDELAY;
            flashCards[ind].doDraw ^= 1;
            
            if(!--flashCards[ind].times)
                flashCards[ind].active = false;
            
            if(flashCards[ind].doDraw && flashCards[ind].active)
                S_StartSound(NULL, sfx_itemup);
        }
    }
    
    //
    // messages
    //
    if(plyr->message)
    {
        ST_ClearMessage();
        st_msg = plyr->message;
        plyr->message = NULL;
    }

    if(st_secretalpha > 0)
    {
        st_secrettic++;

        if(st_secrettic >= ST_MSGFADESTART)
            st_secretalpha = MAX((st_secretalpha - ST_MSGFADETIME), 0);

        if(st_secrettic >= ST_MSGTIMEOUT)
            ST_ClearSecretMessage();
    }
    
    if(st_msg || plyr->messagepic >= 0)
    {
        st_msgtic++;
        
        if(st_msgtic >= ST_MSGFADESTART)
            st_msgalpha = MAX((st_msgalpha - ST_MSGFADETIME), 0);
        
        if(st_msgtic >= ST_MSGTIMEOUT)
        {
            ST_ClearMessage();
            plyr->messagepic = -1;
        }
    }

    //
    // flashes
    //
    if(plyr->cameratarget == plyr->mo)
        ST_UpdateFlash();
}

//
// ST_UpdateFlash
//

#define ST_MAXDMGCOUNT  160
#define ST_MAXSTRCOUNT  32
#define ST_MAXBONCOUNT  100

// Alpha (0..255) of a flash from its count value: 'units' is the value of the original formula
// before the shift by 3 (31 alpha steps = 8 units each), 'percent' scales it down.
static int ST_FlashAlpha(int units, int percent)
{
    int a = (units * 255 * percent) / (8 * 31 * 100);

    if(units > 0 && a < 1)
        a = 1;

    if(a > 255)
        a = 255;

    return a;
}

void ST_UpdateFlash(void)
{
    player_t* p = &players[consoleplayer];

    st_flashcolor = 0;

    // Suit flash (green/yellow). Independent of the other flashes, so that it does
    // not disappear while damage (red) or a pickup is flashing.
    st_suitalpha = (p->powers[pw_ironfeet] > 61 || (p->powers[pw_ironfeet] & 8)) ? ST_SUITALPHA : 0;

    // invulnerability flash (white)
    if(p->powers[pw_invulnerability] > 61 || (p->powers[pw_invulnerability] & 8))
    {
        st_flashcolor = RGB15(16, 16, 16);
        st_flashalpha = ST_INVUL_ALPHA;
    }
    // bfg flash (green)
    else if(p->bfgcount)
    {
        st_flashcolor = RGB15(0, 31, 0);
        st_flashalpha = ST_FlashAlpha(p->bfgcount << 1, ST_FLASH_PERCENT);
    }
    // damage and strength flash (red)
    else if(p->damagecount || (p->powers[pw_strength] > 1))
    {
        int r1 = p->damagecount;
        int r2 = p->powers[pw_strength];

        if(r1)
        {
            if(r1 > ST_MAXDMGCOUNT)
                r1 = ST_MAXDMGCOUNT;
        }

        if(r2 == 1)
            r2 = 0;
        else if(r2 > ST_MAXSTRCOUNT)
            r2 = ST_MAXSTRCOUNT;

        // take priority based on value
        if(r1 > r2)
        {
            st_flashcolor = RGB15(31, 0, 0);
            st_flashalpha = ST_FlashAlpha(r1 << 1, ST_DAMAGE_PERCENT);
        }
        else
        {
            st_flashcolor = RGB15(31, 0, 0);
            st_flashalpha = ST_FlashAlpha(r2 << 1, ST_STRENGTH_PERCENT);
        }
    }
    // bonus flash (yellow)
    else if(p->bonuscount)
    {
        int c1 = p->bonuscount + 8;

        if(c1 > ST_MAXBONCOUNT)
            c1 = ST_MAXBONCOUNT;

        st_flashcolor = RGB15(31, 31, 15);
        st_flashalpha = ST_FlashAlpha(c1 + (c1 >> 1), ST_BONUS_PERCENT);
    }
}

//
// ST_DrawStatusItem
//

static const fontmap_t statusmap[NUMSTATUSITEMS] =
{
    { 0, 0, 40, 6 },
    { 40, 0, 36, 6 },
    { 0, 6, 9, 10 },
    { 9, 6, 9, 10 },
    { 18, 6, 9, 10 },
    { 27, 6, 9, 10 },
    { 36, 6, 9, 10 },
    { 45, 6, 9, 10 }
};

static void ST_DrawStatusItem(int index, int x, int y)
{
    byte* data;
    fontmap_t* fontmap;
    int pw;
    int ph;
    gxtex_t* tex;

    I_CheckGFX();

    data = (byte*)(lump_status + 4);
    fontmap = (fontmap_t*)&statusmap[index];
    pw = R_PadTextureDims(fontmap->w);
    ph = R_PadTextureDims(fontmap->h);

    tex = ST_GlyphTexture(GX_KEY(GXK_FONT, 0x100 + index, 0), data, lump_status[0],
        fontmap->x, fontmap->y, fontmap->w, fontmap->h, pw, ph, st_bfontpal);

    if(!tex)
        return;

    GX_PolyFormat(POLY_ALPHA(18) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Color15(RGB15(31, 31, 31));
    ST_DrawGlyphQuad(tex, x, y, pw, ph);
}

//
// ST_DrawKey
//

static void ST_DrawKey(player_t* player, int key, int offset)
{
    if(player->cards[key] || (flashCards[key].doDraw && flashCards[key].active))
        ST_DrawStatusItem(2 + key, ST_KEYX + offset, ST_KEYY);
}

//
// ST_DrawFlash
// Full-screen color overlay
//

static void ST_DrawFlash(rcolor color, int alpha)     // alpha 0..255
{
    GX_Begin2DTopLeft();
    I_CheckGFX();

    // POLY_ALPHA(1): blending on; the real alpha (256 steps) is set after it
    GX_PolyFormat(POLY_ALPHA(1) | POLY_ID(63) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Alpha8(alpha);
    GX_NoTexture();
    GX_Color15(color);
    GX_ScreenRect();
}

//
// ST_DrawScreenFade
// Full-screen color overlay for the transition at the end of a level (alpha 1..31)
//

void ST_DrawScreenFade(rcolor color, int alpha)
{
    ST_DrawFlash(color, (alpha * 255) / 31);
}

//
// ST_Drawer
//

extern int m_showmessages;
extern int m_showstatusbar;

void ST_Drawer(void)
{
    player_t* plyr = &players[consoleplayer];

    if(demoplayback)
        return;

    GX_Begin2DTopLeft();

    // messages: a found secret in yellow at the top, the other messages below it
    if(m_showmessages)
    {
        int y = 10;

        if((st_secretalpha >> 3) > 0)
        {
            ST_DrawMessage(10, y, ARGB16((st_secretalpha >> 3), 31, 31, 0), st_secretmsg);
            y += 10;
        }

        if(st_msg && (st_msgalpha >> 3) > 0)
            ST_DrawMessage(10, y, ARGB16((st_msgalpha >> 3), 31, 31, 31), st_msg);
    }

    // no clip: only the messages
    if(plyr->cheats & CF_NOCLIP)
        return;

    if(!automapactive && !menuactive && m_showstatusbar)
    {
        // health and armor: screen coordinates (top left pass), further out than on the DS
        // health label
        ST_DrawStatusItem(0, 76, 212);
        // armor label
        ST_DrawStatusItem(1, 286, 212);
        // health number (centered at x = 96)
        ST_DrawNumber(96, 220, plyr->health, 0, ST_HUDCOLOR);
        // armor number (centered at x = 304)
        ST_DrawNumber(304, 220, plyr->armorpoints, 0, ST_HUDCOLOR);

        // keys and ammo: HUD area
        GX_Begin2DHud();

        // blue card
        ST_DrawKey(plyr, it_bluecard, 0);
        // yellow card
        ST_DrawKey(plyr, it_yellowcard, 10);
        // red card
        ST_DrawKey(plyr, it_redcard, 20);
        // blue skull
        ST_DrawKey(plyr, it_blueskull, 0);
        // yellow skull
        ST_DrawKey(plyr, it_yellowskull, 10);
        // red skull
        ST_DrawKey(plyr, it_redskull, 20);
        // ammo counter
        if(weaponinfo[plyr->readyweapon].ammo != am_noammo)
            ST_DrawNumber(128, 172, plyr->ammo[weaponinfo[plyr->readyweapon].ammo], 0, ST_HUDCOLOR);
    }

    // flash overlays (over the whole screen, hence in the scaled pass): the
    // suit first, the other flash on top of it
    if(st_suitalpha)
        ST_DrawFlash(RGB15(0, 31, 4), st_suitalpha);

    if(st_flashcolor && st_flashalpha)
        ST_DrawFlash(st_flashcolor, st_flashalpha);
}

static const fontmap_t bfontmap[NUMSYMBOLS + 1] =
{
    { 120, 14, 13, 13 },
    { 134, 14, 9, 13 },
    { 144, 14, 14, 13 },
    { 159, 14, 14, 13 },
    { 174, 14, 16, 13 },
    { 191, 14, 13, 13 },
    { 205, 14, 13, 13 },
    { 219, 14, 14, 13 },
    { 234, 14, 14, 13 },
    { 0, 29, 13, 13 },
    { 67, 28, 14, 13 },	// -
    { 36, 28, 15, 14 },	// %
    { 28, 28, 7, 14 },	// !
    { 14, 29, 6, 13 },	// .
    { 52, 28, 13, 13 },	// ?
    { 21, 29, 6, 13 },	// :
    { 0, 0, 13, 13 },
    { 14, 0, 13, 13 },
    { 28, 0, 13, 13 },
    { 42, 0, 14, 13 },
    { 57, 0, 14, 13 },
    { 72, 0, 10, 13 },
    { 87, 0, 15, 13 },
    { 103, 0, 15, 13 },
    { 119, 0, 6, 13 },
    { 126, 0, 13, 13 },
    { 140, 0, 14, 13 },
    { 155, 0, 11, 13 },
    { 167, 0, 15, 13 },
    { 183, 0, 16, 13 },
    { 200, 0, 15, 13 },
    { 216, 0, 13, 13 },
    { 230, 0, 15, 13 },
    { 246, 0, 13, 13 },
    { 0, 14, 14, 13 },
    { 15, 14, 14, 13 },
    { 30, 14, 13, 13 },
    { 44, 14, 15, 13 },
    { 60, 14, 15, 13 },
    { 76, 14, 15, 13 },
    { 92, 14, 13, 13 },
    { 106, 14, 13, 13 },
    { 83, 31, 10, 11 },
    { 93, 31, 10, 11 },
    { 103, 31, 11, 11 },
    { 114, 31, 11, 11 },
    { 125, 31, 11, 11 },
    { 136, 31, 11, 11 },
    { 147, 31, 12, 11 },
    { 159, 31, 12, 11 },
    { 171, 31, 4, 11 },
    { 175, 31, 10, 11 },
    { 185, 31, 11, 11 },
    { 196, 31, 9, 11 },
    { 205, 31, 12, 11 },
    { 217, 31, 13, 11 },
    { 230, 31, 12, 11 },
    { 242, 31, 11, 11 },
    { 0, 43, 12, 11 },
    { 12, 43, 11, 11 },
    { 23, 43, 11, 11 },
    { 34, 43, 10, 11 },
    { 44, 43, 11, 11 },
    { 55, 43, 12, 11 },
    { 67, 43, 13, 11 },
    { 80, 43, 13, 11 },
    { 93, 43, 10, 11 },
    { 103, 43, 11, 11 },
    { 0, 95, 108, 11 },
    { 108, 95, 6, 11 },
    { 0, 54, 32, 26 },
    { 32, 54, 32, 26 },
    { 64, 54, 32, 26 },
    { 96, 54, 32, 26 },
    { 128, 54, 32, 26 },
    { 160, 54, 32, 26 },
    { 192, 54, 32, 26 },
    { 224, 54, 32, 26 },
    { 134, 97, 7, 11 },
    { 114, 95, 20, 18 },
    { 105, 80, 15, 15 },
    { 120, 80, 15, 15 },
    { 135, 80, 15, 15 },
    { 150, 80, 15, 15 },
    { 45, 80, 15, 15 },
    { 60, 80, 15, 15 },
    { 75, 80, 15, 15 },
    { 90, 80, 15, 15 },
    { 165, 80, 15, 15 },
    { 180, 80, 15, 15 },
    { 0, 80, 15, 15 },
    { 15, 80, 15, 15 },
    { 195, 80, 15, 15 },
    { 30, 80, 15, 15 },
    { 156, 96, 13, 13 },
    { 143, 96, 13, 13 },
    { 169, 96, 7, 13 },
    { -1, -1, -1, -1 }
};

//
// ST_CenterString
//

int ST_CenterString(const char* string)
{
    int width = 0;
    char t = 0;
    int id = 0;
    int len = 0;
    int i = 0;
    
    len = strlen(string);
    
    for(i = 0; i < len; i++)
    {
        t = string[i];
        
        switch(t)
        {
        case 0x20: width += 6;
            break;
        case '-': width += bfontmap[ST_MISCFONT].w;
            break;
        case '%': width += bfontmap[ST_MISCFONT + 1].w;
            break;
        case '!': width += bfontmap[ST_MISCFONT + 2].w;
            break;
        case '.': width += bfontmap[ST_MISCFONT + 3].w;
            break;
        case '?': width += bfontmap[ST_MISCFONT + 4].w;
            break;
        case ':': width += bfontmap[ST_MISCFONT + 5].w;
            break;
        default:
            if(t >= 'A' && t <= 'Z')
            {
                id = t - 'A';
                width += bfontmap[ST_FONT1 + id].w;
            }
            if(t >= 'a' && t <= 'z')
            {
                id = t - 'a';
                width += bfontmap[ST_FONT2 + id].w;
            }
            if(t >= '0' && t <= '9')
            {
                id = t - '0';
                width += bfontmap[ST_NUMBERS + id].w;
            }
            break;
        }
    }
    
    return (124 - (width / 2));
}

//
// ST_DrawBigFont
//

int ST_DrawBigFont(int x, int y, rcolor color, const char* string)
{
    byte* data;
    short* lumpdata;
    int width;
    int i;
    int c;
    uint32 flags;

    I_CheckGFX();

    // x = -1 centers the text (other negative values are real positions)
    if(x == -1)
        x = ST_CenterString(string);

    if(lump_bfont->cache == NULL)
        W_CacheLumpNum(lump_bfontnum, PU_CACHE);

    lumpdata = (short*)lump_bfont->cache;

    width   = lumpdata[0];
    data    = (byte*)(lumpdata + 4);

    flags = POLY_ALPHA(color >> 15) |
            POLY_ID(0)              |
            POLY_CULL_NONE          |
            POLY_MODULATION;

    for(i = 0; i < (int)strlen(string); i++)
    {
        int pw;
        int ph;
        fontmap_t* fontmap;
        int index = 0;
        int dy;
        gxtex_t* tex;

        c = string[i];
        dy = 0;

        if(c == '\n' || c == '\t')
            continue;
        else if(c == 0x20)
        {
            x += 6;
            continue;
        }
        else
        {
            if(c >= '0' && c <= '9')    { index = (c - '0') + ST_NUMBERS;       }
            if(c >= 'A' && c <= 'Z')    { index = (c - 'A') + ST_FONT1;         }
            if(c >= 'a' && c <= 'z')    { index = (c - 'a') + ST_FONT2; dy = 2; }
            if(c == '-')                { index = ST_MISCFONT;                  }
            if(c == '%')                { index = ST_MISCFONT + 1;              }
            if(c == '!')                { index = ST_MISCFONT + 2;              }
            if(c == '.')                { index = ST_MISCFONT + 3;              }
            if(c == '?')                { index = ST_MISCFONT + 4;              }
            if(c == ':')                { index = ST_MISCFONT + 5;              }
            if(c == '*')                { index = ST_SKULLS + menuskullcounter; }

            if(c == '/')
            {
                c = string[++i];

                switch(c)
                {
                    // up arrow
                case 'u':
                    index = ST_MICONS + 17;
                    break;
                    // down arrow
                case 'd':
                    index = ST_MICONS + 16;
                    break;
                    // right arrow
                case 'r':
                    index = ST_MICONS + 18;
                    break;
                    // left arrow
                case 'l':
                    index = ST_MICONS;
                    break;
                    // cursor box
                case 'b':
                    index = ST_MICONS + 1;
                    break;
                    // thermbar
                case 't':
                    index = ST_THERMO;
                    break;
                    // thermcursor
                case 's':
                    index = ST_THERMO + 1;
                    flags |= POLY_DEPTHTEST_EQUAL;
                    break;
                default:
                    return 0;
                }
            }
        }

        fontmap = (fontmap_t*)&bfontmap[index];
        pw = R_PadTextureDims(fontmap->w);
        ph = R_PadTextureDims(fontmap->h);

        tex = ST_GlyphTexture(GX_KEY(GXK_FONT, 0x200 + index, 0), data, width,
            fontmap->x, fontmap->y, fontmap->w, fontmap->h, pw, ph, st_bfontpal);

        if(!tex)
            continue;

        GX_PolyFormat(flags);
        GX_Color15(color & 0x7FFF);
        ST_DrawGlyphQuad(tex, x, y + dy, pw, ph);

        x += fontmap->w + 1;
    }

    return x;
}

//
// ST_DrawTouch - touch buttons for the weapon change (bottom screen): a row of
// small boxes along the lower edge (1 2 3 4 5 6 7 8 MAP), below the level text. The
// boxes are dark and semi-transparent so the white numbers stay readable and the
// map is still visible; the box of the current weapon is red, the numbers of
// weapons the player does not have yet are gray.
//

// Does the player have a weapon in this slot? Slot 0 (fist) is always there.
static dboolean ST_SlotOwned(const player_t* pl, int slot)
{
    if(slot == 0)
        return true;

    if(slot == 1)
        return pl->weaponowned[wp_pistol];

    if(slot == 2)
        return pl->weaponowned[wp_shotgun] || pl->weaponowned[wp_supershotgun];

    return pl->weaponowned[slot + wp_fist + 1];
}

void ST_DrawTouch(void)
{
    extern dboolean menuactive;
    const player_t* pl = &players[consoleplayer];
    int weapon = (pl->pendingweapon != wp_nochange) ? pl->pendingweapon : pl->readyweapon;
    int current;
    int k;

    if(menuactive)
        return;

    // slot of the current weapon: chainsaw and fist share slot 1, shotgun and super
    // shotgun slot 3, the others follow in order
    if(weapon <= wp_fist)
        current = 0;
    else if(weapon <= wp_supershotgun)
        current = (weapon == wp_pistol) ? 1 : 2;
    else
        current = weapon - wp_fist - 1;

    GX_BeginBottom();
    GX_NoTexture();
    GX_PolyFormat(POLY_ALPHA(20) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Begin(GX_QUADS);

    for(k = 0; k < TOUCH_BTN_COUNT; k++)
    {
        // one pixel gap between the boxes
        float x0 = (float)(TOUCH_BTN_X0 + (k * TOUCH_BTN_W));
        float x1 = x0 + (float)(TOUCH_BTN_W - 1);

        if(k == current)
            GX_Color15(RGB15(24, 0, 0));
        else
            GX_Color15(RGB15(0, 0, 0));

        GX_Vertex2(x0, (float)TOUCH_BTN_Y0);
        GX_Vertex2(x1, (float)TOUCH_BTN_Y0);
        GX_Vertex2(x1, (float)(TOUCH_BTN_Y0 + TOUCH_BTN_H));
        GX_Vertex2(x0, (float)(TOUCH_BTN_Y0 + TOUCH_BTN_H));
    }

    GX_End();

    // the glyphs are 8x8, centered in the boxes
    for(k = 0; k < TOUCH_BTN_COUNT; k++)
    {
        int gx = TOUCH_BTN_X0 + (k * TOUCH_BTN_W) + (TOUCH_BTN_W / 2) - 4;
        int gy = TOUCH_BTN_Y0 + (TOUCH_BTN_H / 2) - 4;

        if(k < TOUCH_BTN_COUNT - 1)
            ST_DrawMessage(gx, gy, ST_SlotOwned(pl, k) ? ARGB16(31, 31, 31, 31) : ARGB16(31, 12, 12, 12),
                "%i", k + 1);
        else
        {
            // "MAP" (three glyphs) instead of "M": many players did not see that it is a button
            ST_DrawMessage(gx - 8, gy, ARGB16(31, 31, 31, 31), "MAP");
        }
    }
}

//
// ST_DrawArtifacts - the collected Unmaker upgrades (bottom screen, lower right)
//

static void ST_DrawArtifacts(player_t* p)
{
    static const int sprites[3] = { SPR_ART1, SPR_ART2, SPR_ART3 };
    static const int order[3] = { 0, 2, 1 };    // position from the left (the 2nd and 3rd are swapped)
    const int slot = 34;    // distance between the upgrades in pixels
    const int box = 52;     // drawn size (the artwork has a transparent margin)
    int i;

    for(i = 0; i < 3; i++)
    {
        int ox, oy, w, h;
        float scale;
        float x1, y1, x2, y2;

        if(!(p->artifacts & (1 << i)))
            continue;

        if(!R_LoadSprite(sprites[i], 0, 0, 0, &ox, &oy, &w, &h) || w <= 0 || h <= 0)
            continue;

        scale = (float)box / (float)((w > h) ? w : h);

        // fixed slot per upgrade, centered in it
        x1 = (float)(320 - 16 - (2 - order[i]) * slot) - ((float)w * scale) * 0.5f;
        y1 = (float)(240 - 36 - 14) - ((float)h * scale) * 0.5f;
        x2 = x1 + ((float)w * scale);
        y2 = y1 + ((float)h * scale);

        GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
        GX_Color15(RGB15(31, 31, 31));
        GX_Begin(GX_QUADS);
        GX_TexCoord(0, 0);
        GX_Vertex2(x1, y1);
        GX_TexCoord((float)w, 0);
        GX_Vertex2(x2, y1);
        GX_TexCoord((float)w, (float)h);
        GX_Vertex2(x2, y2);
        GX_TexCoord(0, (float)h);
        GX_Vertex2(x1, y2);
        GX_End();
    }
}

//
// ST_DrawMapInfo - level statistics at the lower edge of the map (bottom screen)
//

void ST_DrawMapInfo(void)
{
    player_t* p = &players[consoleplayer];

    GX_BeginBottom();
    ST_DrawMessage(6, 172, ARGB16(31, 31, 31, 31),
        "Level %i: %s", gamemap, P_GetMapInfo(gamemap)->mapname);
    ST_DrawMessage(6, 184, ARGB16(31, 31, 31, 31),
        "K %i/%i  I %i/%i  S %i/%i",
        p->killcount, totalkills, p->itemcount, totalitems, p->secretcount, totalsecret);
    ST_DrawMessage(6, 196, ARGB16(31, 31, 31, 31),
        "Time %2.2d:%2.2d", (leveltime / TICRATE) / 60, (leveltime / TICRATE) % 60);
    ST_DrawArtifacts(p);
}

//
// ST_DrawMessage
//
// The small font is one texture (the whole 256x16 sheet), so all characters of a
// text are drawn as quads of one batch with the same state. The color and the
// texture are set once per call.
//

int ST_DrawMessage(int x, int y, rcolor color, const char* string, ...)
{
    int i;
    int len;
    va_list	va;
    char msg[128];
    gxtex_t* tex;
    const int ix = x;
    const int sheetw = ST_FONTNUMSET * ST_FONTWHSIZE;
    const int sheeth = 2 * ST_FONTWHSIZE;

    I_CheckGFX();

    va_start(va, string);
    vsprintf(msg, string, va);
    va_end(va);

    tex = GXTex_Create8(GX_KEY(GXK_FONT, 0x3F0, 0), sheetw, sheeth,
        (byte*)(lump_sfont + 4), sheetw, sheeth, lump_sfont[0], st_sfontpal, GXT_TRANS0_ALWAYS);

    if(!tex)
        return x;

    GX_PolyFormat(POLY_ALPHA(color >> 15) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Color15(color & 0x7FFF);
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
    GX_Begin(GX_QUADS);

    len = (int)strlen(msg);

    for(i = 0; i < len; i++)
    {
        int c;
        int start;
        float u;
        float v;

        c = toupper((int)msg[i]);

        if(c == '\t')
        {
            while(x % 64) x++;
            continue;
        }

        if(c == '\n')
        {
            y += ST_FONTWHSIZE;
            x = ix;
            continue;
        }

        if(c == 0x20)
        {
            if(x > 320)        // wrap at a space past the width of the bottom screen
            {
                y += ST_FONTWHSIZE;
                x = ix;
                continue;
            }
            else
                x += ST_FONTWHSIZE;
        }
        else
        {
            // position of the glyph in the sheet (32 per row, two rows)
            start = (c - ST_FONTSTART);
            u = (float)((start & (ST_FONTNUMSET - 1)) * ST_FONTWHSIZE);
            v = (start >= ST_FONTNUMSET) ? (float)ST_FONTWHSIZE : 0.0f;

            GX_TexCoord(u, v);
            GX_Vertex2((float)x, (float)y);
            GX_TexCoord(u + ST_FONTWHSIZE, v);
            GX_Vertex2((float)(x + ST_FONTWHSIZE), (float)y);
            GX_TexCoord(u + ST_FONTWHSIZE, v + ST_FONTWHSIZE);
            GX_Vertex2((float)(x + ST_FONTWHSIZE), (float)(y + ST_FONTWHSIZE));
            GX_TexCoord(u, v + ST_FONTWHSIZE);
            GX_Vertex2((float)x, (float)(y + ST_FONTWHSIZE));

            x += ST_FONTWHSIZE;
        }
    }

    GX_End();

    return x;
}

//
// ST_DrawNumber
//
//

void ST_DrawNumber(int x, int y, int num, int type, rcolor c)
{
    int digits[16];
    int nx = 0;
    int count;
    int j;
    char str[2];

    for(count = 0, j = 0; count < 16; count++, j++)
    {
        digits[j] = num % 10;
        nx += bfontmap[ST_NUMBERS + digits[j]].w;

        num /= 10;

        if(!num)
            break;
    }

    if(type == 0)
        x -= (nx >> 1);

    if(type == 0 || type == 1)
    {
        if(count < 0)
            return;

        while(count >= 0)
        {
            sprintf(str, "%i", digits[j]);
            ST_DrawBigFont(x, y, c, str);

            x += bfontmap[ST_NUMBERS + digits[j]].w;

            count--;
            j--;
        }
    }
    else
    {
        if(count < 0)
            return;

        j = 0;

        while(count >= 0)
        {
            x -= bfontmap[ST_NUMBERS + digits[j]].w;

            sprintf(str, "%i", digits[j]);
            ST_DrawBigFont(x, y, c, str);

            count--;
            j++;
        }
    }
}

//
// ST_Init
//

void ST_Init(void)
{
    int i = 0;

    lump_sfont  = (short*)W_CacheLumpName("SFONT", PU_STATIC);
    lump_status = (short*)W_CacheLumpName("STATUS", PU_STATIC);

    lump_bfontnum = W_GetNumForName("SYMBOLS");
    lump_bfont = &lumpinfo[lump_bfontnum];

    st_bfontpal = R_CachePalette("SYMBOLS");
    st_sfontpal = R_CachePalette("SFONT");
    
    // setup keycards
    
    for (i = 0; i < NUMCARDS; i++)
    {
        flashCards[i].active = false;
        players[consoleplayer].tryopen[i] = false;
    }
    
    // setup hud messages
    
    ST_ClearMessage();
    ST_ClearSecretMessage();
}

