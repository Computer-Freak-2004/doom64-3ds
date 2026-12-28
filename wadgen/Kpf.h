#ifndef _WADGEN_KPF_H_
#define _WADGEN_KPF_H_

byte* Kpf_ReadFile(const char* kpfpath, const char* name, int* size);
int   Kpf_Inflate(const byte* in, int inlen, byte* out, int outlen);   // raw deflate data, 1 = all of outlen came out right

#endif
