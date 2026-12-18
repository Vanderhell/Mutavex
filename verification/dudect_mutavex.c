#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define DUDECT_IMPLEMENTATION
#include "dudect.h"
#include "mutavex.h"

static size_t test_key_len, test_context_len, test_output_len, test_batches;
static int positive_control;
static uint8_t test_context[64], test_output[4096];
static volatile uint32_t leak_sink;

void prepare_inputs(dudect_config_t *c, uint8_t *input_data, uint8_t *classes)
{
    randombytes(input_data, c->number_measurements * c->chunk_size);
    for (size_t i = 0u; i < c->number_measurements; ++i) {
        uint8_t *sample = input_data + i * c->chunk_size;
        classes[i] = randombit();
        if (classes[i] == 0u) memset(sample, 0, c->chunk_size);
        else for (size_t j = 0u; j < c->chunk_size; ++j)
            sample[j] = (uint8_t)(sample[j] | UINT8_C(1));
    }
}

uint8_t do_one_computation(uint8_t *data)
{
    if (positive_control) {
        if ((data[0] & 1u) != 0u)
            for (volatile unsigned i = 0u; i < 1000u; ++i) leak_sink += i;
        return (uint8_t)leak_sink;
    }
    if (!mutavex_derive(data, test_key_len, test_context, test_context_len,
                        test_output, test_output_len)) return 0u;
    return test_output[test_output_len == 0u ? 0u : test_output_len - 1u];
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "positive-control") == 0) positive_control = 1;
    else {
        if (argc != 5) { fprintf(stderr, "usage: dudect_mutavex KEY_BYTES CONTEXT_BYTES OUTPUT_BYTES BATCHES\n"); return 2; }
        test_key_len = (size_t)strtoul(argv[1], NULL, 10);
        test_context_len = (size_t)strtoul(argv[2], NULL, 10);
        test_output_len = (size_t)strtoul(argv[3], NULL, 10);
        test_batches = (size_t)strtoul(argv[4], NULL, 10);
        if (!(test_key_len==16u||test_key_len==32u||test_key_len==64u||test_key_len==128u||test_key_len==256u)||test_context_len>sizeof test_context||test_output_len==0u||test_output_len>sizeof test_output||test_batches==0u) return 2;
        for(size_t i=0u;i<test_context_len;i++)test_context[i]=(uint8_t)(i*17u+9u);
    }
    dudect_config_t config={.chunk_size=256u,.number_measurements=500u};dudect_ctx_t ctx;
    if(dudect_init(&ctx,&config)!=0)return 2;
    dudect_state_t state=DUDECT_NO_LEAKAGE_EVIDENCE_YET;
    const size_t batches=positive_control?40u:test_batches;
    size_t done=0u;
    while(done<batches&&state==DUDECT_NO_LEAKAGE_EVIDENCE_YET){state=dudect_main(&ctx);done++;}
    printf("batches=%zu measurements=%zu status=%s key_bytes=%zu context_bytes=%zu output_bytes=%zu control=%s\n",done,done*config.number_measurements,state==DUDECT_LEAKAGE_FOUND?"LEAKAGE_FOUND":"NO_LEAKAGE_EVIDENCE_YET",test_key_len,test_context_len,test_output_len,positive_control?"positive":"mutavex");
    dudect_free(&ctx);return 0;
}
