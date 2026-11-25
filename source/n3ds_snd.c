//
// n3ds_snd.c - sound effects via ndsp (DSP of the 3DS)
//
// The SFX lumps are 16-bit PCM (mono). The DSP needs the data in
// linear memory, so each effect is copied into a
// channel-owned linear buffer.
//
// Note: real hardware needs sdmc:/3ds/dspfirm.cdc (dump DSP1).
//

#include <3ds.h>
#include <string.h>

#include "n3ds.h"

#define SND_CHANNELS    16

typedef struct
{
    ndspWaveBuf wb;
    void*       buf;
    int         cap;
    int         used;
    int         started;
    u32         serial;
} sndchan_t;

static sndchan_t    chans[SND_CHANNELS];
static int          snd_ok = 0;
static u32          snd_serial = 0;

void I_SoundInit(void)
{
    int i;

    memset(chans, 0, sizeof(chans));

    if(R_FAILED(ndspInit()))
    {
        I_Log("Sound: ndspInit failed (dspfirm.cdc missing?) - no sound");
        snd_ok = 0;
        return;
    }

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);

    for(i = 0; i < SND_CHANNELS; i++)
    {
        ndspChnReset(i);
        ndspChnSetInterp(i, NDSP_INTERP_LINEAR);
        ndspChnSetFormat(i, NDSP_FORMAT_MONO_PCM16);
    }

    snd_ok = 1;
    I_Log("Sound: ndsp ready, %i channels", SND_CHANNELS);
}

int SoundReady(void)
{
    return snd_ok;
}

void I_SoundShutdown(void)
{
    int i;

    if(!snd_ok)
        return;

    I_MusicShutdown();

    for(i = 0; i < SND_CHANNELS; i++)
    {
        ndspChnReset(i);

        if(chans[i].buf)
            linearFree(chans[i].buf);
    }

    ndspExit();
    snd_ok = 0;
}

static int FindChannel(void)
{
    int i;
    int oldest = 0;
    u32 best = 0xFFFFFFFF;

    for(i = 0; i < SND_CHANNELS; i++)
    {
        if(!chans[i].started || chans[i].wb.status == NDSP_WBUF_DONE)
            return i;

        if(chans[i].serial < best)
        {
            best = chans[i].serial;
            oldest = i;
        }
    }

    return oldest;      // evict the oldest effect
}

static int I_SoundPlay_(int sfx_id, const void* pcm16, int bytes, int rate,
                int volume, int pan, dboolean loop);

int I_SoundPlay(int sfx_id, const void* pcm16, int bytes, int rate,
                int volume, int pan, dboolean loop)
{
    unsigned long long d0 = I_GetSysTick();
    int r = I_SoundPlay_(sfx_id, pcm16, bytes, rate, volume, pan, loop);
    dbg_tk[2] += I_GetSysTick() - d0; dbg_n[2]++;
    return r;
}

static int I_SoundPlay_(int sfx_id, const void* pcm16, int bytes, int rate,
                int volume, int pan, dboolean loop)
{
    sndchan_t* c;
    float mix[12];
    float vol;
    float l, r;
    int ch;

    (void)sfx_id;

    if(!snd_ok || !pcm16 || bytes < 2)
        return -1;

    ch = FindChannel();
    c = &chans[ch];

    ndspChnReset(ch);
    ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);

    if(c->cap < bytes)
    {
        if(c->buf)
            linearFree(c->buf);

        c->buf = linearAlloc(bytes);
        c->cap = c->buf ? bytes : 0;

        if(!c->buf)
            return -1;
    }

    memcpy(c->buf, pcm16, bytes);
    DSP_FlushDataCache(c->buf, bytes);

    vol = (float)volume / 127.0f;

    if(vol > 1.0f)
        vol = 1.0f;

    // pan: 0 = left, 64 = center, 127 = right
    r = (float)pan / 127.0f;
    l = 1.0f - r;

    memset(mix, 0, sizeof(mix));
    mix[0] = vol * (l * 1.4142f > 1.0f ? 1.0f : l * 1.4142f);
    mix[1] = vol * (r * 1.4142f > 1.0f ? 1.0f : r * 1.4142f);

    memset(&c->wb, 0, sizeof(c->wb));
    c->wb.data_vaddr = c->buf;
    c->wb.nsamples = bytes / 2;
    c->wb.looping = loop ? true : false;
    c->wb.status = NDSP_WBUF_FREE;

    ndspChnSetRate(ch, (float)rate);
    ndspChnSetMix(ch, mix);
    ndspChnWaveBufAdd(ch, &c->wb);

    c->started = 1;
    c->used = bytes;
    c->serial = ++snd_serial;

    return ch;
}

void I_SoundKill(int handle)
{
    if(!snd_ok || handle < 0 || handle >= SND_CHANNELS)
        return;

    ndspChnReset(handle);
    chans[handle].started = 0;
}
