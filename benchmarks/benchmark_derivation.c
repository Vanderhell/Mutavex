#include "mutavex.h"
#include <openssl/evp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
static uint64_t now_ns(void){LARGE_INTEGER a,f;(void)QueryPerformanceFrequency(&f);(void)QueryPerformanceCounter(&a);return (uint64_t)((1.0e9*(double)a.QuadPart)/(double)f.QuadPart);}
#else
#include <time.h>
static uint64_t now_ns(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t)!=0)return 0;return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;}
#endif
#ifndef MUTAVEX_BACKEND_NAME
#define MUTAVEX_BACKEND_NAME "scalar"
#endif
#ifndef MUTAVEX_COMPILER
#define MUTAVEX_COMPILER "unknown"
#endif
#ifndef MUTAVEX_COMPILER_VERSION
#define MUTAVEX_COMPILER_VERSION "unknown"
#endif
enum { REPS=7, MAX_KEY=256, MAX_CONTEXT=64, MAX_OUT=4096, MAX_FRAME=16+4+MAX_KEY+4+MAX_CONTEXT };
static volatile uint8_t sink;
static void store_le32(uint8_t*p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);p[2]=(uint8_t)(x>>16);p[3]=(uint8_t)(x>>24);}
static int shake(EVP_MD_CTX *ctx,const uint8_t*k,size_t kn,const uint8_t*c,size_t cn,uint8_t*out,size_t on){
    static const uint8_t tag[]="MUTAVEX-BENCH-V1";uint8_t frame[MAX_FRAME];size_t n=sizeof tag-1u;memcpy(frame,tag,n);store_le32(frame+n,(uint32_t)kn);n+=4u;memcpy(frame+n,k,kn);n+=kn;store_le32(frame+n,(uint32_t)cn);n+=4u;if(cn)memcpy(frame+n,c,cn);n+=cn;
    return EVP_MD_CTX_reset(ctx)==1&&EVP_DigestInit_ex(ctx,EVP_shake256(),NULL)==1&&EVP_DigestUpdate(ctx,frame,n)==1&&EVP_DigestFinalXOF(ctx,out,on)==1;
}
static int run_one(EVP_MD_CTX*ctx,const char*impl,const uint8_t*k,size_t kn,const uint8_t*c,size_t cn,uint8_t*out,size_t on){if(strcmp(impl,"SHAKE256 EVP")==0)return shake(ctx,k,kn,c,cn,out,on);return mutavex_derive(k,kn,c,cn,out,on);}
static int cmp_u64(const void*a,const void*b){uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;return (x>y)-(x<y);}
static uint64_t measure(EVP_MD_CTX*ctx,const char*impl,const uint8_t*k,size_t kn,const uint8_t*c,size_t cn,size_t on,size_t iterations){uint8_t out[MAX_OUT];uint64_t start=now_ns();for(size_t i=0;i<iterations;i++){if(!run_one(ctx,impl,k,kn,c,cn,out,on))return 0;if(on)sink^=out[i%on];}return now_ns()-start;}
int main(int argc,char**argv){
    if(argc!=2){fprintf(stderr,"usage: benchmark_derivation OUTPUT.csv\n");return 2;}FILE*f=fopen(argv[1],"w");if(!f){perror("fopen");return 2;}
    fputs("implementation,key_bytes,context_bytes,output_bytes,sample,iterations,elapsed_ns,ns_per_operation,bytes_per_second,median_ns,p90_ns,compiler,compiler_version,optimization\n",f);
    static const size_t keys[]={16,32,64,128,256},contexts[]={8,64},outputs[]={1,16,32,64,136,256,1024,4096};
    const char*impls[]={MUTAVEX_BACKEND_NAME,"SHAKE256 EVP"};uint8_t key[MAX_KEY],context[MAX_CONTEXT];EVP_MD_CTX*ctx=EVP_MD_CTX_new();if(!ctx){fclose(f);return 1;}
    for(size_t ki=0;ki<5;ki++)for(size_t ci=0;ci<2;ci++)for(size_t oi=0;oi<8;oi++){
        const size_t kn=keys[ki],cn=contexts[ci],on=outputs[oi];for(size_t i=0;i<kn;i++)key[i]=(uint8_t)(i*29u+ki*17u+1u);for(size_t i=0;i<cn;i++)context[i]=(uint8_t)(i*13u+ci*71u+3u);
        uint8_t expected[MAX_OUT],got[MAX_OUT];if(!run_one(ctx,impls[0],key,kn,context,cn,expected,on)||!run_one(ctx,"SHAKE256 EVP",key,kn,context,cn,got,on)){fclose(f);EVP_MD_CTX_free(ctx);return 1;}
        for(size_t ii=0;ii<2;ii++){
            const char*impl=impls[ii];uint8_t check[MAX_OUT];for(unsigned w=0;w<8;w++)if(!run_one(ctx,impl,key,kn,context,cn,check,on)||(on&&memcmp(check,ii?got:expected,on)!=0)){fprintf(stderr,"determinism failure %s %zu/%zu/%zu\n",impl,kn,cn,on);fclose(f);EVP_MD_CTX_free(ctx);return 1;}
            size_t iterations=1u;uint64_t elapsed=0;do{elapsed=measure(ctx,impl,key,kn,context,cn,on,iterations);if(!elapsed){fclose(f);EVP_MD_CTX_free(ctx);return 1;}if(elapsed<UINT64_C(2000000)&&iterations<(1u<<24))iterations*=2u;else break;}while(1);
            iterations=(size_t)((double)iterations*0.004/(double)elapsed*1e9);if(iterations<1u)iterations=1u;
            uint64_t samples[REPS];for(unsigned r=0;r<REPS;r++){samples[r]=measure(ctx,impl,key,kn,context,cn,on,iterations);if(!samples[r]){fclose(f);EVP_MD_CTX_free(ctx);return 1;}}
            uint64_t sorted[REPS];memcpy(sorted,samples,sizeof samples);qsort(sorted,REPS,sizeof sorted[0],cmp_u64);const uint64_t median=sorted[REPS/2],p90=sorted[6];
            for(unsigned r=0;r<REPS;r++)fprintf(f,"%s,%zu,%zu,%zu,%u,%zu,%llu,%.3f,%.3f,%llu,%llu,%s,%s,Release\n",impl,kn,cn,on,r,iterations,(unsigned long long)samples[r],(double)samples[r]/(double)iterations,(double)on*(double)iterations*1e9/(double)samples[r],(unsigned long long)median,(unsigned long long)p90,MUTAVEX_COMPILER,MUTAVEX_COMPILER_VERSION);
        }
    }
    fclose(f);EVP_MD_CTX_free(ctx);fprintf(stderr,"benchmark complete; sink=%u\n",(unsigned)sink);return 0;
}
