//**************************************************************
//**************************************************************
//	Kpf.c
//
//	Reads one file from a KPF archive of the 2020 remaster (a ZIP
//	file with another extension): finds it in the central directory
//	and unpacks it (stored or deflate). Only what WadGen needs: no
//	ZIP64, no encryption, no data descriptors.
//**************************************************************
//**************************************************************

#include <stdlib.h>
#include <string.h>

#include "WadGen.h"
#include "Files.h"
#include "Mem.h"
#include "Kpf.h"

//
// Inflate (RFC 1951): the raw deflate data of a ZIP entry
//

typedef struct
{
    const byte* in;
    int         inlen;
    int         inpos;
    unsigned    bitbuf;
    int         bitcount;
    byte*       out;
    int         outlen;
    int         outpos;
    int         error;
} inflate_t;

// A Huffman code: the number of codes per length and the symbols sorted by code
typedef struct
{
    short counts[16];
    short symbols[288];
} huffman_t;

static int Inf_Bits(inflate_t* s, int need)
{
    int value;

    while(s->bitcount < need)
    {
        if(s->inpos >= s->inlen)
        {
            s->error = 1;
            return 0;
        }

        s->bitbuf |= (unsigned)s->in[s->inpos++] << s->bitcount;
        s->bitcount += 8;
    }

    value = (int)(s->bitbuf & ((1u << need) - 1));
    s->bitbuf >>= need;
    s->bitcount -= need;

    return value;
}

static void Inf_Build(huffman_t* h, const byte* lengths, int n)
{
    short offsets[16];
    int i;

    memset(h->counts, 0, sizeof(h->counts));

    for(i = 0; i < n; i++)
        h->counts[lengths[i]]++;

    h->counts[0] = 0;
    offsets[1] = 0;

    for(i = 1; i < 15; i++)
        offsets[i + 1] = offsets[i] + h->counts[i];

    for(i = 0; i < n; i++)
    {
        if(lengths[i])
            h->symbols[offsets[lengths[i]]++] = (short)i;
    }
}

// Reads one symbol bit by bit (deflate sends Huffman codes with the first bit first)
static int Inf_Decode(inflate_t* s, const huffman_t* h)
{
    int code = 0;
    int first = 0;
    int index = 0;
    int len;

    for(len = 1; len < 16; len++)
    {
        code |= Inf_Bits(s, 1);

        if(s->error)
            return -1;

        if(code - first < h->counts[len])
            return h->symbols[index + (code - first)];

        index += h->counts[len];
        first += h->counts[len];
        first <<= 1;
        code <<= 1;
    }

    s->error = 1;
    return -1;
}

static const short len_base[29] =
{
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const short len_extra[29] =
{
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const short dist_base[30] =
{
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};

static const short dist_extra[30] =
{
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

// The data of one compressed block with the given codes
static void Inf_Codes(inflate_t* s, const huffman_t* lencode, const huffman_t* distcode)
{
    int symbol;

    while(!s->error)
    {
        symbol = Inf_Decode(s, lencode);

        if(symbol < 0 || symbol == 256)
            return;

        if(symbol < 256)
        {
            if(s->outpos >= s->outlen)
            {
                s->error = 1;
                return;
            }

            s->out[s->outpos++] = (byte)symbol;
        }
        else
        {
            int length;
            int dist;

            symbol -= 257;

            if(symbol >= 29)
            {
                s->error = 1;
                return;
            }

            length = len_base[symbol] + Inf_Bits(s, len_extra[symbol]);
            symbol = Inf_Decode(s, distcode);

            if(symbol < 0 || symbol >= 30)
            {
                s->error = 1;
                return;
            }

            dist = dist_base[symbol] + Inf_Bits(s, dist_extra[symbol]);

            if(dist > s->outpos || s->outpos + length > s->outlen)
            {
                s->error = 1;
                return;
            }

            while(length--)
            {
                s->out[s->outpos] = s->out[s->outpos - dist];
                s->outpos++;
            }
        }
    }
}

static void Inf_Fixed(inflate_t* s)
{
    huffman_t lencode;
    huffman_t distcode;
    byte lengths[288];
    int i;

    for(i = 0; i < 144; i++) lengths[i] = 8;
    for(; i < 256; i++) lengths[i] = 9;
    for(; i < 280; i++) lengths[i] = 7;
    for(; i < 288; i++) lengths[i] = 8;

    Inf_Build(&lencode, lengths, 288);

    for(i = 0; i < 30; i++)
        lengths[i] = 5;

    Inf_Build(&distcode, lengths, 30);
    Inf_Codes(s, &lencode, &distcode);
}

static void Inf_Dynamic(inflate_t* s)
{
    static const byte order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    huffman_t lencode;
    huffman_t distcode;
    byte lengths[320];
    int nlen;
    int ndist;
    int ncode;
    int i;

    nlen = Inf_Bits(s, 5) + 257;
    ndist = Inf_Bits(s, 5) + 1;
    ncode = Inf_Bits(s, 4) + 4;

    if(s->error || nlen > 286 || ndist > 30)
    {
        s->error = 1;
        return;
    }

    memset(lengths, 0, sizeof(lengths));

    for(i = 0; i < ncode; i++)
        lengths[order[i]] = (byte)Inf_Bits(s, 3);

    Inf_Build(&lencode, lengths, 19);

    // the lengths of both codes, run length coded with the code above
    i = 0;

    while(i < nlen + ndist && !s->error)
    {
        int symbol = Inf_Decode(s, &lencode);
        int repeat;
        byte value = 0;

        if(symbol < 0)
            return;

        if(symbol < 16)
        {
            lengths[i++] = (byte)symbol;
            continue;
        }

        if(symbol == 16)
        {
            if(i == 0)
            {
                s->error = 1;
                return;
            }

            value = lengths[i - 1];
            repeat = 3 + Inf_Bits(s, 2);
        }
        else if(symbol == 17)
            repeat = 3 + Inf_Bits(s, 3);
        else
            repeat = 11 + Inf_Bits(s, 7);

        if(i + repeat > nlen + ndist)
        {
            s->error = 1;
            return;
        }

        while(repeat--)
            lengths[i++] = value;
    }

    if(s->error)
        return;

    Inf_Build(&lencode, lengths, nlen);
    Inf_Build(&distcode, lengths + nlen, ndist);
    Inf_Codes(s, &lencode, &distcode);
}

// Unpacks raw deflate data into out (outlen bytes); returns 1 if all of it came out right
int Kpf_Inflate(const byte* in, int inlen, byte* out, int outlen)
{
    inflate_t s;
    int last;

    memset(&s, 0, sizeof(s));
    s.in = in;
    s.inlen = inlen;
    s.out = out;
    s.outlen = outlen;

    do
    {
        int type;

        last = Inf_Bits(&s, 1);
        type = Inf_Bits(&s, 2);

        if(s.error)
            break;

        if(type == 0)
        {
            int len;

            // stored block: starts at the next byte
            s.bitbuf = 0;
            s.bitcount = 0;

            if(s.inpos + 4 > s.inlen)
                return 0;

            len = s.in[s.inpos] | (s.in[s.inpos + 1] << 8);
            s.inpos += 4;

            if(s.inpos + len > s.inlen || s.outpos + len > s.outlen)
                return 0;

            memcpy(s.out + s.outpos, s.in + s.inpos, len);
            s.inpos += len;
            s.outpos += len;
        }
        else if(type == 1)
            Inf_Fixed(&s);
        else if(type == 2)
            Inf_Dynamic(&s);
        else
            return 0;
    }
    while(!last && !s.error);

    return !s.error && s.outpos == outlen;
}

//
// ZIP
//

static int Get16(const byte* p)
{
    return p[0] | (p[1] << 8);
}

static int Get32(const byte* p)
{
    return (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

//**************************************************************
//**************************************************************
//	Kpf_ReadFile
//
//	The file name (e.g. "localization/loc_english.txt") from the
//	archive kpfpath, unpacked and with a 0 at the end. NULL if the
//	archive or the file cannot be read. Free with Mem_Free.
//**************************************************************
//**************************************************************

byte* Kpf_ReadFile(const char* kpfpath, const char* name, int* size)
{
    cache zip = NULL;
    byte* result = NULL;
    int ziplen;
    int eocd;
    int count;
    int pos;
    int i;

    ziplen = File_Read(kpfpath, &zip);

    if(ziplen < 22)
    {
        Mem_Free((void**)&zip);
        return NULL;
    }

    // end of central directory: at the end, before an archive comment of up to 64 KB
    for(eocd = ziplen - 22; eocd >= 0 && eocd >= ziplen - 22 - 65535; eocd--)
    {
        if(Get32(zip + eocd) == 0x06054b50)
            break;
    }

    if(eocd < 0 || eocd < ziplen - 22 - 65535)
    {
        Mem_Free((void**)&zip);
        return NULL;
    }

    count = Get16(zip + eocd + 10);
    pos = Get32(zip + eocd + 16);

    for(i = 0; i < count && pos >= 0 && pos + 46 <= ziplen; i++)
    {
        const byte* entry = zip + pos;
        int method = Get16(entry + 10);
        int packed = Get32(entry + 20);
        int unpacked = Get32(entry + 24);
        int namelen = Get16(entry + 28);
        int extralen = Get16(entry + 30);
        int commentlen = Get16(entry + 32);
        int local = Get32(entry + 42);

        if(Get32(entry) != 0x02014b50)
            break;

        if(pos + 46 + namelen <= ziplen && namelen == (int)strlen(name) &&
            !memcmp(entry + 46, name, namelen))
        {
            int data;

            if(local < 0 || local + 30 > ziplen || Get32(zip + local) != 0x04034b50)
                break;

            data = local + 30 + Get16(zip + local + 26) + Get16(zip + local + 28);

            if(data + packed > ziplen || unpacked < 0)
                break;

            result = (byte*)Mem_Alloc(unpacked + 1);

            if(method == 0 && packed == unpacked)
                memcpy(result, zip + data, unpacked);
            else if(method != 8 || !Kpf_Inflate(zip + data, packed, result, unpacked))
            {
                Mem_Free((void**)&result);
                break;
            }

            result[unpacked] = 0;
            *size = unpacked;
            break;
        }

        pos += 46 + namelen + extralen + commentlen;
    }

    Mem_Free((void**)&zip);
    return result;
}
