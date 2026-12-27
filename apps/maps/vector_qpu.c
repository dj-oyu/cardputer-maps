/* Batched VC4 dot products and 2D map transforms. See apps/qpu_lab/program.c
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
int cz_map_qpu_xy(const float *xy, unsigned count, const float *matrix, float *out,
                  const float *bounds, u8 *codes, unsigned limit, unsigned *peak, u64 *launch)
{
    (void)limit; (void)peak; (void)launch;
    (void)xy; (void)count; (void)matrix; (void)out; (void)bounds; (void)codes;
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
    LANES = 16, BLOCK = 8, BATCH = 8, XY_BATCH = 16,
    HOST_IRQ = 38, VPM = 48, SETUP = 49, DMA_ADDR_WAIT = 50,
    WORDS = 2432, MUTEX = 51, GUARD = 0x3ac65a91
};

typedef struct {
    u64 code[WORDS];
    float input[BATCH*CZ_MAP_DIM][LANES];
    struct {
        u32 before[LANES];
        float value[LANES];
        u32 code[LANES];
        u32 after[LANES];
    } output[2*XY_BATCH];
    u32 uniforms[80*BATCH];
    u32 control[32];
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

/* AG100-R fig. 6. Worker completion is signalled only after VDW_WAIT.
 * The last worker consumes all tokens before the single host interrupt. */
static void barrier_token(qpu_asm_t *a, bool acquire)
{
    u64 sem = v3d_qpu_ldi(QPU_W_NOP,false,QPU_COND_ALWAYS,15u | (acquire ? 16u : 0));
    qa_raw(a,sem | (4ull<<57),-1,-1,false);
}

static unsigned build(job_t *job, unsigned pc, unsigned groups, unsigned dim,
                      unsigned worker, unsigned workers, bool distance)
{
    qpu_asm_t a = {job->code, pc, WORDS, -1, -1, 0};
    unsigned block = dim == 2 ? 2 : BLOCK;
    unsigned y = worker*block;
    for (unsigned g = 0; g < groups; ++g) {
        qa_ldi_f32(&a, QPU_COND_ALWAYS, QR_R0, 0);
        for (unsigned b = 0; b < dim/block; ++b) {
            /* DMA contiguous 64-byte rows into the same VPM window.
             * Each row is one dimension of 16 independent vectors. */
            if (workers>1) move(&a,QPU_W_NOP,false,QPU_MUX_A,MUTEX);
            setup(&a, false, 0x83001000u | (block << 16) | (y<<4));
            move(&a, DMA_ADDR_WAIT, false, QPU_MUX_A, QPU_R_UNIF);
            move(&a, QPU_W_NOP, false, QPU_MUX_A, DMA_ADDR_WAIT);
            if (workers>1) move(&a,MUTEX,false,QPU_MUX_R0,0);
            setup(&a, false, (block << 20) | 0x1a00u | y);
            for (int i = 0; i < 3; ++i) qa_nop(&a, QPU_SIG_NONE);
            for (unsigned k = 0; k < block; ++k) {
                move(&a, QPU_W_ACC2, false, QPU_MUX_A, VPM);
                v3d_qpu_msf_t i = v3d_qpu_idle_pair(QPU_SIG_NONE);
                i.cond_mul = QPU_COND_ALWAYS;
                i.op_mul = QPU_OP_MUL_FMUL;
                i.waddr_mul = QPU_W_ACC1;
                if (!distance) i.raddr_a = QPU_R_UNIF;
                i.mux_mul_a = QPU_MUX_R2;
                i.mux_mul_b = distance ? QPU_MUX_R2 : QPU_MUX_A;
                qa_raw(&a, v3d_qpu_msf(&i), -1, -1, false);
                qa_fadd(&a, QR_R0, QR_R0, QR_R1);
            }
        }
        /* Finish the store before reusing the VPM window. */
        if (dim==2 && !distance) {
            /* Each lane classifies a projected coordinate against two
             * conservative clipping planes. Retain both bits as integers. */
            qa_ldi_u32(&a,QPU_COND_ALWAYS,QR_R3,0);
            move(&a,QPU_W_ACC1,false,QPU_MUX_A,QPU_R_UNIF);
            qa_add_c(&a,QPU_OP_ADD_FSUB,QPU_COND_ALWAYS,true,QR_NOP,QR_R0,QR_R1);
            qa_ldi_u32(&a,QPU_COND_NS,QR_R3,1);
            move(&a,QPU_W_ACC1,false,QPU_MUX_A,QPU_R_UNIF);
            qa_add_c(&a,QPU_OP_ADD_FSUB,QPU_COND_ALWAYS,true,QR_NOP,QR_R1,QR_R0);
            qa_ldi_u32(&a,QPU_COND_NS,QR_R3,2);
        }
        if (workers>1) move(&a,QPU_W_NOP,false,QPU_MUX_A,MUTEX);
        setup(&a, true, 0x1a00u | y);
        move(&a, VPM, true, QPU_MUX_R0, 0);
        if (dim==2 && !distance) move(&a,VPM,true,QPU_MUX_R3,0);
        setup(&a, true, (dim==2 && !distance ? 0x81104000u : 0x80904000u) | (y<<7));
        move(&a, DMA_ADDR_WAIT, true, QPU_MUX_A, QPU_R_UNIF);
        move(&a, QPU_W_NOP, false, QPU_MUX_B, DMA_ADDR_WAIT);
        if (workers>1) move(&a,MUTEX,false,QPU_MUX_R0,0);
    }
    if (worker+1<workers) barrier_token(&a,false);
    else {
        for (unsigned i=1; i<workers; ++i) barrier_token(&a,true);
        qa_raw(&a, v3d_qpu_ldi(HOST_IRQ, false, QPU_COND_ALWAYS, 1), -1, -1, false);
    }
    qa_nop(&a, QPU_SIG_PROG_END);
    qa_nop(&a, QPU_SIG_NONE);
    qa_nop(&a, QPU_SIG_NONE);
    return a.n <= a.cap ? a.n : 0;
}

/* XY uses two output groups per input, one for each row of the matrix.
 * Every worker has its own code, uniform stream and VPM stripe. */
static int scan(job_t *job, const float *rows, unsigned count, const float *query,
                float *scores, u64 *launch_us, bool *quarantined, const float *bounds,
                u8 *codes, unsigned limit, unsigned *peak)
{
    bool xy = bounds != NULL, distance = !query;
    unsigned dim = xy || distance ? 2 : CZ_MAP_DIM, block = dim==2 ? 2 : BLOCK;
    unsigned outputs = xy ? 2 : 1, batch = dim==2 ? XY_BATCH : BATCH;
    unsigned previous = 0;
#ifdef CZ_VC_WORK_GROUP
    unsigned available = cz_vc_worker_limit(block);
    limit = CZ_MIN(limit,available);
    if (!limit) return -CZ_ENODEV;
#else
    limit = 1;
#endif
    for (unsigned first = 0; first < count; first += batch*LANES) {
        unsigned valid = CZ_MIN(count-first,batch*LANES);
        unsigned packs = (valid+LANES-1)/LANES, groups = packs*outputs;
        unsigned workers=CZ_MIN(limit,packs);
        if (peak && workers>*peak) *peak=workers;
        unsigned pc=0, u=0, worker=0, end=0;
        for (unsigned p = 0; p < packs; ++p) {
            if (p==end) {
                end=(worker+1)*packs/workers;
                u=(u+3u)&~3u;
                if (groups!=previous) {
                    pc=(pc+7u)&~7u;
                    job->control[2*worker]=CZ_DMA_BUS(job->uniforms+u);
                    job->control[2*worker+1]=CZ_DMA_BUS(job->code+pc);
                    pc=build(job,pc,(end-p)*outputs,dim,worker,workers,distance);
                    if (!pc) return -CZ_ENOSPC;
                }
                ++worker;
            }
            float (*input)[LANES] = job->input + p*dim;
            for (unsigned d = 0; d < dim; ++d)
                for (unsigned lane = 0; lane < LANES; ++lane) {
                    unsigned i = p*LANES+lane;
                    input[d][lane] = i < valid ? rows[(first+i)*dim+d] : 0;
                }
            for (unsigned axis = 0; axis < outputs; ++axis) {
                unsigned g = p*outputs+axis;
                for (unsigned b = 0; b < dim; b += block) {
                    job->uniforms[u++] = CZ_DMA_BUS(input[b]);
                    for (unsigned k = 0; !distance && k < block; ++k)
                        job->uniforms[u++] = v3d_f32_bits(query[axis*dim+b+k]);
                }
                if (xy) {
                    job->uniforms[u++] = v3d_f32_bits(bounds[2*axis]);
                    job->uniforms[u++] = v3d_f32_bits(bounds[2*axis+1]);
                }
                job->uniforms[u++] = CZ_DMA_BUS(job->output[g].value);
                memset(job->output[g].code,0xff,sizeof(job->output[g].code));
                for (unsigned lane = 0; lane < LANES; ++lane)
                    job->output[g].before[lane] = job->output[g].after[lane] = GUARD;
                memset(job->output[g].value,0xff,sizeof(job->output[g].value));
            }
        }
        previous=groups;
        u64 start = cz_time_us();
#ifdef CZ_VC_WORK_GROUP
        int rc = cz_vc_launch_group(job->control,workers,block);
#else
        int rc = cz_vc_launch_one(job->control);
#endif
        *launch_us += cz_time_us()-start;
        if (rc < 0) {
            *quarantined = rc != -CZ_EBUSY && rc != -CZ_ENODEV && rc != -CZ_ENOSYS;
            return rc;
        }
        for (unsigned g = 0; g < groups; ++g) {
            for (unsigned lane = 0; lane < LANES; ++lane) {
                if (job->output[g].before[lane] != GUARD || job->output[g].after[lane] != GUARD) {
                    *quarantined = true;
                    return -CZ_EIO;
                }
                unsigned i = (g/outputs)*LANES+lane;
                float value = job->output[g].value[lane];
                u32 bits = v3d_f32_bits(value) & 0x7fffffffu;
                if (bits >= 0x7f800000u || (i >= valid && bits)) return -CZ_EIO;
                u32 code=job->output[g].code[lane];
                if (xy && code>2) return -CZ_EIO;
                if (!xy && code!=0xffffffffu) { *quarantined=true; return -CZ_EIO; }
                if (xy && i<valid) {
                    if (g%2==0) codes[first+i]=(u8)code;
                    else codes[first+i]|=(u8)(code<<2);
                }
                if (i < valid) scores[(first+i)*outputs+g%outputs] = value;
            }
        }
        if (first+valid < count) cz_yield();
    }
    return 0;
}

static int execute(const float *rows, unsigned count, const float *query, float *scores,
               u64 *launch_us, const float *bounds, u8 *codes, unsigned limit, unsigned *peak)
{
    static bool busy, quarantined;
    u64 elapsed = 0;
    if (launch_us) *launch_us = 0;
    if (peak) *peak=0;
    if (!limit || (bounds && !codes) || !rows || !count || count > 2048 || !scores) return -CZ_EINVAL;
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
            rc = scan(job, rows, count, query, scores, &elapsed, &quarantined,bounds,codes,limit,peak);
            if (!quarantined) cz_dma_free(job);
        }
    }
    busy = false;
    if (launch_us) *launch_us = elapsed;
    return rc;
}

int cz_map_qpu(const float *rows, unsigned count, const float *query, float *scores,
               u64 *launch_us)
{
    if (!query) return -CZ_EINVAL;
    return execute(rows,count,query,scores,launch_us,NULL,NULL,12,NULL);
}

int cz_map_qpu_xy(const float *xy, unsigned count, const float *matrix, float *out,
                  const float *bounds, u8 *codes, unsigned limit, unsigned *peak, u64 *launch)
{
    if (!matrix || !bounds || !codes) return -CZ_EINVAL;
    return execute(xy,count,matrix,out,launch,bounds,codes,limit,peak);
}
#endif

int cz_map_qpu_distance(const float *xy, unsigned count, float *distance2)
{
#if __has_include("compute.h")
    return execute(xy,count,NULL,distance2,NULL,NULL,NULL,12,NULL);
#else
    (void)xy; (void)count; (void)distance2;
    return -CZ_ENODEV;
#endif
}

int cz_map_qpu_workers(const float *rows, unsigned count, const float *query, float *scores,
                       u64 *launch_us, unsigned limit, unsigned *peak)
{
#if __has_include("compute.h")
    if (!query) return -CZ_EINVAL;
    return execute(rows,count,query,scores,launch_us,NULL,NULL,limit,peak);
#else
    *peak=0;
    (void)limit;
    return cz_map_qpu(rows,count,query,scores,launch_us);
#endif
}
