/* Standalone geometry benchmark only. Maps delegates rendering to GL. */
#pragma once
#include "view.h"
#include "vector.h"

enum { PROJ_CPU, PROJ_NEON, PROJ_QPU, PROJ_POINTS = 256 };

static inline void project_neon(const float *xy, unsigned n, const float *m, float *out)
{
#if defined(__aarch64__) && defined(__ARM_NEON)
    typedef float f4 __attribute__((vector_size(16)));
    f4 a={m[0],m[3],m[0],m[3]}, b={m[1],m[2],m[1],m[2]};
    for (; n>=2; n-=2, xy+=4, out+=4) {
        f4 v;
        __builtin_memcpy(&v,xy,sizeof v);
        f4 swapped={v[1],v[0],v[3],v[2]};
        f4 result=v*a+swapped*b;
        __builtin_memcpy(out,&result,sizeof result);
    }
#endif
    if (n) {
        for (unsigned i=0; i<n; ++i) {
            out[2*i]=xy[2*i]*m[0]+xy[2*i+1]*m[1];
            out[2*i+1]=xy[2*i]*m[2]+xy[2*i+1]*m[3];
        }
    }
}

/* An AND over the entire feature rejects only a common outside plane.
 * A line crossing the view may have both endpoints outside. */
static inline bool map_visible(const u8 *codes, unsigned n)
{
    u8 common=15;
    for (unsigned i=0; i<n; ++i) common&=codes[i];
    return common==0;
}

static inline void project_planes(const float *values, unsigned n, const float *bounds, u8 *codes)
{
    unsigned i=0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    typedef float f4 __attribute__((vector_size(16)));
    typedef int i4 __attribute__((vector_size(16)));
    f4 lo={bounds[0],bounds[2],bounds[0],bounds[2]};
    f4 hi={bounds[1],bounds[3],bounds[1],bounds[3]};
    for (; i+1<n; i+=2) {
        f4 v;
        __builtin_memcpy(&v,values+2*i,sizeof v);
        i4 c=((v<lo)&(i4){1,4,1,4})|((v>hi)&(i4){2,8,2,8});
        codes[i]=(u8)(c[0]|c[1]);
        codes[i+1]=(u8)(c[2]|c[3]);
    }
#endif
    for (; i<n; ++i) {
        float x=values[2*i], y=values[2*i+1];
        codes[i]=(x<bounds[0]) | ((x>bounds[1])<<1) |
                 ((y<bounds[2])<<2) | ((y>bounds[3])<<3);
    }
}

static inline bool project_points(const float *xy, unsigned n, int backend,
                                  cz_map_pixel_t *pixels, u8 *codes, int roof)
{
    static float result[2*PROJ_POINTS];
    if (!n || n>PROJ_POINTS) return false;
    float c=cz_map_view.cosine, s=cz_map_view.sine;
    float m[]={c,-s,-s,-c};
    float scale=4096*cz_map_mpp4(cz_map_view.mpp);
    /* Keep line caps, integer rounding and the tallest extrusion in the batch. */
    const int ylimit = CZ_MAP_HALF_H + 8;
    const float bounds[]={(-168-roof/3)*scale,168*scale,-ylimit*scale,(ylimit+roof)*scale};
    if (backend==PROJ_QPU) {
        if (cz_map_qpu_xy(xy,n,m,result,bounds,codes,12,NULL,NULL)) return false;
    } else {
        project_neon(xy,n,m,result);
        project_planes(result,n,bounds,codes);
    }
    for (unsigned i=0; i<n; ++i) {
        float x=result[2*i]/scale, y=result[2*i+1]/scale;
        if (!(x>=-4096 && x<=4096 && y>=-4096 && y<=4096)) return false;
        pixels[i]=(cz_map_pixel_t){160+(int)x,CZ_MAP_CY+(int)y};
    }
    return true;
}
