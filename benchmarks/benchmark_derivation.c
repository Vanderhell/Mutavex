#include "mutavex.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double seconds(void){struct timespec t;if(timespec_get(&t,TIME_UTC)!=TIME_UTC)return 0.0;return (double)t.tv_sec+(double)t.tv_nsec*1.0e-9;}
int main(int argc,char **argv){
    const size_t rounds=argc>1?(size_t)strtoull(argv[1],NULL,10):10000u;
    if(rounds==0u)return 2;
    uint8_t key[32]={0},context[32]={0},out[136]={0};volatile uint8_t sink=0;
    const double start=seconds();
    for(size_t i=0;i<rounds;++i){key[i%32u]^=(uint8_t)i;if(!mutavex_derive(key,sizeof key,context,sizeof context,out,sizeof out))return 1;sink^=out[i%sizeof out];}
    const double elapsed=seconds()-start;
    printf("key_bytes=32 context_bytes=32 output_bytes=136 rounds=%zu seconds=%.9f ns_per_call=%.3f timer=timespec_get sink=%u\n",rounds,elapsed,elapsed*1e9/(double)rounds,(unsigned)sink);
    return 0;
}
