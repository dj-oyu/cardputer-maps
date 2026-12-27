/* Inspect each instruction and replay the known schedule with CPU arithmetic.
 * This host test provides no evidence about VPM timing or mailbox support. */
#include <assert.h>
#include <stdio.h>
#include <cz/v3d.h>

#define CZ_MAP_QPU_HOST
#define CZ_PLATFORM_HW 1
#define CZ_DMA_BUS(p) ((u32)(uintptr_t)(p))
static void *allocation;
static int platform, failure;
static u64 ticks;
static unsigned calls;
static int cz_platform(void) { return platform; }
static void cz_yield(void) {}
static u64 cz_time_us(void) { return ticks; }
static void *cz_dma_alloc(size_t bytes, size_t alignment);
static void cz_dma_free(void *p);
#include "../../../apps/maps/vector_qpu.c"

static job_t job;
int cz_v3d_init(void) { return 0; }
const cz_v3d_info_t *cz_v3d_get_info(void)
{
    static const cz_v3d_info_t info;
    return &info;
}

static void *cz_dma_alloc(size_t bytes, size_t alignment)
{
    assert(!allocation && bytes == sizeof(job) && alignment == 64);
    return allocation = &job;
}

static void cz_dma_free(void *p)
{
    assert(p == allocation);
    allocation = NULL;
}

/* Decode raw VC4 words independently of the assembler. */
static void immediate(u64 w, int dst, int swap, u32 value)
{
    assert((w>>60) == 14 && ((w>>38)&63) == (unsigned)dst);
    assert(((w>>44)&1) == (unsigned)swap && (u32)w == value);
    assert(((w>>49)&7) == 1);
}

static void transfer(u64 w, unsigned dst, unsigned swap, unsigned mux, unsigned source)
{
    assert((w>>60) == 1 && ((w>>24)&31) == 21 && ((w>>49)&7) == 1);
    assert(((w>>38)&63) == dst && ((w>>44)&1) == swap);
    assert(((w>>9)&7) == mux && ((w>>6)&7) == mux);
    if (mux >= 6) assert(((w>>(mux == 6 ? 18 : 12))&63) == source);
}

int cz_vc_launch_one(const u32 *control)
{
    ++calls;
    ticks += 17;
    if (failure) return failure;
    assert(control == job.control && control[0] == CZ_DMA_BUS(job.uniforms));
    assert(control[1] == CZ_DMA_BUS(job.code));
    unsigned pc = 0, u = 0;
    float sums[16] = {0};
    immediate(job.code[pc++],32,0,0);
    for (int block = 0; block < 8; ++block) {
        immediate(job.code[pc++],49,0,0x83081000);
        transfer(job.code[pc++],50,0,6,32);
        assert(job.uniforms[u++] == CZ_DMA_BUS(job.input[8*block]));
        transfer(job.code[pc++],39,0,6,50);
        immediate(job.code[pc++],49,0,0x801a00);
        for (int i = 0; i < 3; ++i) assert(job.code[pc++] == v3d_qpu_nop(1));
        for (int row = 0; row < 8; ++row) {
            transfer(job.code[pc++],34,0,6,48);
            u64 mul = job.code[pc++], add = job.code[pc++];
            assert((mul>>60) == 1 && ((mul>>46)&7) == 1 && ((mul>>29)&7) == 1);
            assert(((mul>>32)&63) == 33 && ((mul>>18)&63) == 32 && (mul&63) == 2*8+6);
            assert((add>>60) == 1 && ((add>>49)&7) == 1 && ((add>>24)&31) == 1);
            assert(((add>>38)&63) == 32 && ((add>>6)&63) == 1);
            float q;
            memcpy(&q,&job.uniforms[u++],sizeof(q));
            for (int i = 0; i < 16; ++i) sums[i] += q*job.input[block*8+row][i];
        }
    }
    immediate(job.code[pc++],49,1,0x1a00);
    transfer(job.code[pc++],48,1,0,0);
    immediate(job.code[pc++],49,1,0x80904000);
    transfer(job.code[pc++],50,1,6,32);
    assert(u == 72 && job.uniforms[u] == CZ_DMA_BUS(job.output));
    transfer(job.code[pc++],39,0,7,50);
    immediate(job.code[pc++],38,0,1);
    assert(job.code[pc++] == v3d_qpu_nop(3));
    assert(job.code[pc++] == v3d_qpu_nop(1));
    assert(job.code[pc++] == v3d_qpu_nop(1));
    assert(pc == 258);
    memcpy(job.output,sums,sizeof(sums));
    return 0;
}

int main(void)
{
    static float rows[2048*64], scores[2049], query[64];
    u64 us = 42;
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_ENODEV && !us);
    platform = CZ_PLATFORM_HW;
    assert(cz_map_qpu(rows,2049,query,scores,&us) == -CZ_EINVAL);
    for (unsigned i = 0; i < 2048*64; ++i) rows[i] = ((int)(i%23)-11)/128.f;
    for (unsigned i = 0; i < 64; ++i) query[i] = ((int)i-33)/256.f;
    unsigned sizes[] = {1,15,16,17,1238,2048};
    for (unsigned n = 0; n < CZ_ARRAY_SIZE(sizes); ++n) {
        unsigned count = sizes[n];
        scores[count] = 99;
        calls = 0;
        assert(cz_map_qpu(rows,count,query,scores,&us) == 0);
        assert(calls == (count+15)/16 && us == 17*calls && !allocation);
        assert(scores[count] == 99);
        for (unsigned i = 0; i < count; ++i) {
            float ref = 0;
            for (unsigned j = 0; j < 64; ++j) ref += rows[64*i+j]*query[j];
            assert(scores[i] == ref);
        }
    }
    failure = -CZ_EBUSY;
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_EBUSY && !allocation);
    failure = -CZ_ETIMEDOUT;
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_ETIMEDOUT && allocation);
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_EIO && !us);
    puts("Maps QPU: instruction schedule, uniforms, tails and quarantine passed");
}
