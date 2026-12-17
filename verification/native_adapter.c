#include "../src/mutavex.c"
#if defined(_WIN32)
#define VERIFY_EXPORT __declspec(dllexport)
#else
#define VERIFY_EXPORT __attribute__((visibility("default")))
#endif
static uint32_t inverse_cell(uint32_t y,uint32_t b,uint32_t c){const uint32_t u=(uint32_t)((uint64_t)(b^c)*(uint64_t)MUL),v=u^(u>>16),r=v&31u,q=(v>>6)&31u,m=0u-((v>>5)&1u),d=rol32((uint32_t)(v+c),q)^b,z=rol32(y,0u-r)^(d&m);return z-(d&~m);}
VERIFY_EXPORT uint32_t mutavex_test_cell(uint32_t a,uint32_t b,uint32_t c){return cell(a,b,c);}
VERIFY_EXPORT uint32_t mutavex_test_derive_inverse(uint32_t y,uint32_t b,uint32_t c){return inverse_cell(y,b,c);}
VERIFY_EXPORT bool mutavex_test_derive(const uint8_t*k,size_t kl,const uint8_t*c,size_t cl,uint8_t*o,size_t ol){return mutavex_derive(k,kl,c,cl,o,ol);}
VERIFY_EXPORT void mutavex_test_output_block(const uint32_t*s,size_t n,uint64_t i,uint8_t o[32]){uint32_t z[MAX_WORDS];memcpy(z,s,n*sizeof(uint32_t));output_block_prefix(z,n,i,o,32u,0);}
