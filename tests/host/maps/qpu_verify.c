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
static unsigned calls, remaining;
static int geometry, distance;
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

static unsigned reserved=64, cores=12;
unsigned cz_vc_worker_limit(unsigned rows)
{
    return CZ_MIN(cores,reserved/rows);
}

int cz_vc_launch_group(const u32 *control, unsigned workers, unsigned stripe)
{
    ++calls;
    ticks += 17;
    if (failure) return failure;
    assert(control == job.control && control[0] == CZ_DMA_BUS(job.uniforms));
    assert(control[1] == CZ_DMA_BUS(job.code));
    unsigned pc = 0, u = 0;
    unsigned packs = (remaining+15)/16;
    unsigned max = geometry || distance ? 16 : 8;
    if (packs>max) packs=max;
    remaining = remaining>packs*16 ? remaining-packs*16 : 0;
    unsigned width = geometry || distance ? 2 : 8;
    assert(width==stripe && workers && workers<=cores && workers*width<=reserved);
    unsigned tokens=0, interrupts=0;
    for (unsigned w=0; w<workers; ++w) {
        unsigned y=w*width;
        pc=(pc+7)&~7u;
        u=(u+3)&~3u;
        assert(pc<WORDS && u<CZ_ARRAY_SIZE(job.uniforms));
        assert(control[2*w]==CZ_DMA_BUS(job.uniforms+u));
        assert(control[2*w+1]==CZ_DMA_BUS(job.code+pc));
        unsigned begin=w*packs/workers, end=(w+1)*packs/workers;
        assert(end>begin);
        for (unsigned g=begin*(geometry ? 2 : 1); g<end*(geometry ? 2 : 1); ++g) {
            unsigned base=geometry ? (g/2)*2 : g*(distance ? 2 : 64);
            float sums[16] = {0};
            immediate(job.code[pc++],32,0,0);
            for (int block = 0; block < (geometry || distance ? 1 : 8); ++block) {
                if (workers>1) transfer(job.code[pc++],39,0,6,51);
                immediate(job.code[pc++],49,0,0x83001000|(width<<16)|(y<<4));
                transfer(job.code[pc++],50,0,6,32);
                assert(job.uniforms[u++] == CZ_DMA_BUS(job.input[base+width*block]));
                transfer(job.code[pc++],39,0,6,50);
                if (workers>1) transfer(job.code[pc++],51,0,0,0);
                immediate(job.code[pc++],49,0,0x1a00|(width<<20)|y);
                for (int i = 0; i < 3; ++i) assert(job.code[pc++] == v3d_qpu_nop(1));
                for (unsigned row = 0; row < width; ++row) {
                    transfer(job.code[pc++],34,0,6,48);
                    u64 mul = job.code[pc++], add = job.code[pc++];
                    assert((mul>>60) == 1 && ((mul>>46)&7) == 1 && ((mul>>29)&7) == 1);
                    if (distance) assert(((mul>>32)&63)==33 && (mul&63)==2*8+2);
                    else assert(((mul>>32)&63) == 33 && ((mul>>18)&63) == 32 && (mul&63) == 2*8+6);
                    assert((add>>60) == 1 && ((add>>49)&7) == 1 && ((add>>24)&31) == 1);
                    assert(((add>>38)&63) == 32 && ((add>>6)&63) == 1);
                    float q;
                    q=0;
                    if (!distance) memcpy(&q,&job.uniforms[u++],sizeof(q));
                    for (int i=0; i<16; ++i) {
                        float x=job.input[base+block*width+row][i];
                        sums[i]+=(distance ? x : q)*x;
                    }
                }
            }
            if (geometry) {
                immediate(job.code[pc++],35,0,0);
                float bounds[2];
                for (int k=0; k<2; ++k) {
                    transfer(job.code[pc++],33,0,6,32);
                    memcpy(&bounds[k],job.uniforms+u++,4);
                    u64 cmp=job.code[pc++], set=job.code[pc++];
                    assert(((cmp>>24)&31)==2 && ((cmp>>45)&1) && ((cmp>>6)&63)==(k ? 8u : 1u));
                    assert((set>>60)==14 && ((set>>49)&7)==4 && ((set>>38)&63)==35);
                    assert((u32)set==(u32)k+1);
                }
                for (int i=0; i<16; ++i)
                    job.output[g].code[i]=sums[i]<bounds[0] ? 1 : sums[i]>bounds[1] ? 2 : 0;
            }
            if (workers>1) transfer(job.code[pc++],39,0,6,51);
            immediate(job.code[pc++],49,1,0x1a00|y);
            transfer(job.code[pc++],48,1,0,0);
            if (geometry) transfer(job.code[pc++],48,1,3,0);
            immediate(job.code[pc++],49,1,(geometry ? 0x81104000u : 0x80904000u)|(y<<7));
            transfer(job.code[pc++],50,1,6,32);
            assert(job.uniforms[u++] == CZ_DMA_BUS(job.output[g].value));
            transfer(job.code[pc++],39,0,7,50);
            if (workers>1) transfer(job.code[pc++],51,0,0,0);
            memcpy(job.output[g].value,sums,sizeof(sums));
        }
        if (w+1<workers) {
            u64 sem=job.code[pc++];
            assert((sem>>57)==0x74 && (u32)sem==15);
            ++tokens;
        } else {
            for (unsigned k=1; k<workers; ++k) {
                u64 sem=job.code[pc++];
                assert(tokens && (sem>>57)==0x74 && (u32)sem==31);
                --tokens;
            }
            immediate(job.code[pc++],38,0,1);
            ++interrupts;
        }
        assert(job.code[pc++] == v3d_qpu_nop(3));
        assert(job.code[pc++] == v3d_qpu_nop(1));
        assert(job.code[pc++] == v3d_qpu_nop(1));
    }
    assert(interrupts==1 && !tokens && pc<=WORDS && u<=CZ_ARRAY_SIZE(job.uniforms));
    return 0;
}

#include "../../../apps/maps/project.h"

static void check_projection(const char *file)
{
    u8 record[512];
    FILE *fp = file ? fopen(file,"rb") : NULL;
    assert(!file || fp);
    unsigned corners=0;
    do {
        unsigned count=0;
        float xy[512];
        if (fp) {
            while (count<512) {
                u8 header[4];
                size_t len=fread(header,1,4,fp);
                if (!len) break;
                assert(len==4 && !header[3] && header[2]>=2 && header[2]<=128);
                unsigned size=4*header[2];
                if (count+2*header[2]>512) {
                    assert(!fseek(fp,-4,SEEK_CUR));
                    break;
                }
                assert(fread(record,1,size,fp)==size);
                if (header[0]!=10 && header[0]!=5 && header[0]!=6) continue;
                for (unsigned k=0; k<size; k+=2)
                    xy[count++]=(i16)(record[k]|(record[k+1]<<8));
            }
            if (!count) break;
        } else {
            for (count=0; count<498; ++count) xy[count]=(int)(count*199%1001)-500;
        }
        count/=2;
        corners+=count;
        for (int mpp=1; mpp<=8; mpp*=2) {
            for (int angle=0; angle<360; angle+=37) {
                cz_map_camera((cz_map_point_t){0,0},mpp,angle);
                cz_map_pixel_t pixels[256];
                remaining=count;
                u8 codes[256], expected[256];
                assert(project_points(xy,count,PROJ_QPU,pixels,codes,0) && !remaining);
                cz_map_pixel_t simd[256];
                assert(project_points(xy,count,PROJ_NEON,simd,expected,0));
                assert(!memcmp(codes,expected,count));
                for (unsigned i=0; i<count; ++i) {
                    cz_map_pixel_t ref=cz_map_pixel((int)xy[2*i],(int)xy[2*i+1]);
                    int dx=ref.x-pixels[i].x, dy=ref.y-pixels[i].y;
                    assert(dx>=-1 && dx<=1 && dy>=-1 && dy<=1);
                }
            }
        }
    } while (fp);
    if (fp) fclose(fp);
    assert(corners);
    printf("Maps projection: %u corners, 40 views within one pixel\n",corners);
}

int main(int argc, char **argv)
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
        remaining = count;
        calls = 0;
        assert(cz_map_qpu(rows,count,query,scores,&us) == 0);
        assert(!remaining && calls == (count+127)/128 && us == 17*calls && !allocation);
        assert(scores[count] == 99);
        for (unsigned i = 0; i < count; ++i) {
            float ref = 0;
            for (unsigned j = 0; j < 64; ++j) ref += rows[64*i+j]*query[j];
            assert(scores[i] == ref);
        }
    }
    for (unsigned limit=1; limit<=8; ++limit) {
        unsigned peak=0;
        remaining=1238;
        assert(!cz_map_qpu_workers(rows,1238,query,scores,&us,limit,&peak));
        assert(peak==limit && !remaining);
    }
    reserved=0;
    assert(cz_map_qpu(rows,16,query,scores,&us)==-CZ_ENODEV && !allocation);
    reserved=64;
    geometry=1;
    u8 codes[2048];
    const float bounds[]={-.1f,.1f,-.08f,.08f};
    assert(map_visible((u8[]){1,2},2));
    assert(!map_visible((u8[]){5,9},2));
    assert(map_visible((u8[]){4,8,1,2},4));
    const float matrix[]={2,3,3,-2};
    static float out[4097];
    for (unsigned n=1; n<=2048; n+=17) {
        remaining=n;
        calls=0;
        out[2*n]=42;
        cores=n%12+1;
        unsigned peak=0;
        assert(!cz_map_qpu_xy(rows,n,matrix,out,bounds,codes,12,&peak,&us));
        assert(peak==CZ_MIN(cores,(n+15)/16) && us==17*calls);
        assert(!remaining && calls==(n+255)/256 && out[2*n]==42);
        for (unsigned i=0; i<n; ++i) {
            u8 expected=0;
            project_planes(out+2*i,1,bounds,&expected);
            assert(expected==codes[i]);
            assert(out[2*i]==2*rows[2*i]+3*rows[2*i+1]);
            assert(out[2*i+1]==3*rows[2*i]-2*rows[2*i+1]);
        }
    }
    cores=12;
    if (argc==1) check_projection(NULL);
    for (int i=1; i<argc; ++i) check_projection(argv[i]);
    float boundary[]={-168,0, 168,0, 0,-87, 0,87, 0,100};
    cz_map_camera((cz_map_point_t){0,0},1,0);
    cz_map_pixel_t pixels[5];
    remaining=5;
    assert(project_points(boundary,5,PROJ_QPU,pixels,codes,0));
    assert(!codes[0] && !codes[1] && !codes[2] && !codes[3] && codes[4]==4);
    remaining=5;
    assert(project_points(boundary,5,PROJ_QPU,pixels,codes,45) && codes[4]==4);
    boundary[9]=-100;
    remaining=5;
    assert(project_points(boundary,5,PROJ_QPU,pixels,codes,45) && !codes[4]);
    geometry=0;
    distance=1;
    for (unsigned n=1; n<=2048; n+=23) {
        remaining=n;
        scores[n]=99;
        assert(!cz_map_qpu_distance(rows,n,scores) && !remaining && scores[n]==99);
        for (unsigned j=0; j<n; ++j)
            assert(scores[j]==rows[2*j]*rows[2*j]+rows[2*j+1]*rows[2*j+1]);
    }
    distance=0;
    failure = -CZ_EBUSY;
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_EBUSY && !allocation);
    failure = -CZ_ETIMEDOUT;
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_ETIMEDOUT && allocation);
    assert(cz_map_qpu(rows,1,query,scores,&us) == -CZ_EIO && !us);
    puts("Maps QPU: instruction schedule, uniforms, tails and quarantine passed");
}
