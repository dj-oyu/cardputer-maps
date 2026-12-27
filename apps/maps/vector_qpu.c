/* One trusted VC4 compute job per 16 places. See apps/qpu_lab/program.c
 * and VideoCore IV AG100-R sections 3 and 7 for the VPM protocol. */
#include "vector.h"
#if !__has_include("compute.h")
/* Older CardputerOS trees can use the NEON backend independently. */
int cz_map_qpu(const float *rows, unsigned count, const float *query, float *scores,
               u64 *launch_us)
{
    (void)rows;
    (void)count;
    (void)query;
    (void)scores;
    if (launch_us) *launch_us = 0;
    return -CZ_ENODEV;
}
#else
#include "v3d_raytrace_shader.h"
#include "compute.h"
#ifndef CZ_MAP_QPU_HOST
#include <cz/board.h>
#include <cz/kernel.h>
#include <cz/mem.h>
#endif

enum {
    LANES = 16, BLOCK = 8, BLOCKS = CZ_MAP_DIM / BLOCK,
    HOST_IRQ = 38, VPM = 48, SETUP = 49, DMA_ADDR_WAIT = 50,
    WORDS = 272, GUARD = 0x3ac65a91
};

typedef struct {
    u64 code[WORDS];
    float input[CZ_MAP_DIM][LANES];
    u32 before[LANES];
    float output[LANES];
    u32 after[LANES];
    u32 uniforms[80]; /* 8 groups of [input address + 8 coefficients], output address */
    u32 control[16];
} job_t;

_Static_assert(CZ_MAP_DIM == 64, "QPU kernel requires 64 dimensions");
_Static_assert(offsetof(job_t, control) % 64 == 0, "control alignment");

static void move(qpu_asm_t *a, u32 dst, bool store, u32 mux, u32 src)
{
    v3d_qpu_msf_t i = v3d_qpu_idle_pair(QPU_SIG_NONE);
    i.op_add = QPU_OP_ADD_OR;
    i.cond_add = QPU_COND_ALWAYS;
    i.waddr_add = dst;
    i.ws = store;
    i.mux_add_a = i.mux_add_b = mux;
    if (mux == QPU_MUX_A) i.raddr_a = src;
    if (mux == QPU_MUX_B) i.raddr_b = src;
    qa_raw(a, v3d_qpu_msf(&i), -1, -1, false);
}

static void setup(qpu_asm_t *a, bool store, u32 value)
{
    qa_raw(a, v3d_qpu_ldi(SETUP, store, QPU_COND_ALWAYS, value), -1, -1, false);
}

static unsigned build(job_t *job)
{
    qpu_asm_t a = {job->code, 0, WORDS, -1, -1, 0};
    qa_ldi_f32(&a, QPU_COND_ALWAYS, QR_R0, 0);
    for (unsigned b = 0; b < BLOCKS; ++b) {
        /* DMA 8 contiguous 64-byte rows into the same VPM window.
         * Each row is one dimension of 16 independent place vectors. */
        setup(&a, false, 0x83001000u | (BLOCK << 16));
        move(&a, DMA_ADDR_WAIT, false, QPU_MUX_A, QPU_R_UNIF);
        move(&a, QPU_W_NOP, false, QPU_MUX_A, DMA_ADDR_WAIT);
        setup(&a, false, (BLOCK << 20) | 0x1a00u);
        for (int i = 0; i < 3; ++i) qa_nop(&a, QPU_SIG_NONE);
        for (int k = 0; k < BLOCK; ++k) {
            move(&a, QPU_W_ACC2, false, QPU_MUX_A, VPM);
            v3d_qpu_msf_t i = v3d_qpu_idle_pair(QPU_SIG_NONE);
            i.cond_mul = QPU_COND_ALWAYS;
            i.op_mul = QPU_OP_MUL_FMUL;
            i.waddr_mul = QPU_W_ACC1;
            i.raddr_a = QPU_R_UNIF;
            i.mux_mul_a = QPU_MUX_R2;
            i.mux_mul_b = QPU_MUX_A;
            qa_raw(&a, v3d_qpu_msf(&i), -1, -1, false);
            qa_fadd(&a, QR_R0, QR_R0, QR_R1);
        }
    }
    /* Drain one row of scores before interrupting the host. */
    setup(&a, true, 0x1a00u);
    move(&a, VPM, true, QPU_MUX_R0, 0);
    setup(&a, true, 0x80904000u);
    move(&a, DMA_ADDR_WAIT, true, QPU_MUX_A, QPU_R_UNIF);
    move(&a, QPU_W_NOP, false, QPU_MUX_B, DMA_ADDR_WAIT);
    qa_raw(&a, v3d_qpu_ldi(HOST_IRQ, false, QPU_COND_ALWAYS, 1), -1, -1, false);
    qa_nop(&a, QPU_SIG_PROG_END);
    qa_nop(&a, QPU_SIG_NONE);
    qa_nop(&a, QPU_SIG_NONE);
    return a.n <= a.cap ? a.n : 0;
}

static int scan(job_t *job, const float *rows, unsigned count, const float *query,
                float *scores, u64 *launch_us, bool *quarantined)
{
    memset(job, 0, sizeof(*job));
    if (!build(job)) return -CZ_ENOSPC;
    unsigned u = 0;
    for (unsigned b = 0; b < BLOCKS; ++b) {
        job->uniforms[u++] = CZ_DMA_BUS(job->input[b*BLOCK]);
        for (unsigned k = 0; k < BLOCK; ++k)
            job->uniforms[u++] = v3d_f32_bits(query[b*BLOCK+k]);
    }
    job->uniforms[u] = CZ_DMA_BUS(job->output);
    job->control[0] = CZ_DMA_BUS(job->uniforms);
    job->control[1] = CZ_DMA_BUS(job->code);
    for (unsigned lane = 0; lane < LANES; ++lane)
        job->before[lane] = job->after[lane] = GUARD;
    for (unsigned first = 0; first < count; first += LANES) {
        unsigned valid = CZ_MIN(count-first, LANES);
        for (unsigned d = 0; d < CZ_MAP_DIM; ++d)
            for (unsigned lane = 0; lane < LANES; ++lane)
                job->input[d][lane] = lane < valid ? rows[(first+lane)*CZ_MAP_DIM+d] : 0;
        memset(job->output, 0xff, sizeof(job->output));
        u64 start = cz_time_us();
        int rc = cz_vc_launch_one(job->control);
        *launch_us += cz_time_us()-start;
        if (rc < 0) {
            *quarantined = rc != -CZ_EBUSY && rc != -CZ_ENODEV && rc != -CZ_ENOSYS;
            return rc;
        }
        for (unsigned lane = 0; lane < LANES; ++lane) {
            if (job->before[lane] != GUARD || job->after[lane] != GUARD) {
                *quarantined = true;
                return -CZ_EIO;
            }
            /* Poison is a NaN. Reject unwritten/non-finite results and
             * nonzero scores for the all-zero padding lanes. */
            u32 bits = v3d_f32_bits(job->output[lane]) & 0x7fffffffu;
            if (bits >= 0x7f800000u || (lane >= valid && bits)) return -CZ_EIO;
        }
        memcpy(scores+first, job->output, valid*sizeof(float));
        if (first+valid < count) cz_yield();
    }
    return 0;
}

int cz_map_qpu(const float *rows, unsigned count, const float *query, float *scores,
               u64 *launch_us)
{
    static bool busy, quarantined;
    u64 elapsed = 0;
    if (launch_us) *launch_us = 0;
    if (!rows || !count || count > 2048 || !query || !scores) return -CZ_EINVAL;
    if (cz_platform() != CZ_PLATFORM_HW) return -CZ_ENODEV;
    if (quarantined) return -CZ_EIO;
    if (busy) return -CZ_EBUSY;
    busy = true;
    int rc = cz_v3d_init();
    if (!rc && cz_v3d_get_info()->qpu_enable_err < 0) rc = -CZ_ENODEV;
    if (!rc) {
        job_t *job = cz_dma_alloc(sizeof(*job), 64);
        if (!job) rc = -CZ_ENOMEM;
        else {
            rc = scan(job, rows, count, query, scores, &elapsed, &quarantined);
            if (!quarantined) cz_dma_free(job);
        }
    }
    busy = false;
    if (launch_us) *launch_us = elapsed;
    return rc;
}
#endif
