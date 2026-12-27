#pragma once
#include <cz/types.h>

enum { CZ_MAP_DIM = 64 };
typedef struct {
    const float *rows;
    const u8 *dict;
    unsigned count, words;
} cz_map_vectors_t;

int cz_map_vectors(cz_map_vectors_t *v, const u8 *data, size_t size,
                   const u8 *places, size_t bytes);
int cz_map_query(const cz_map_vectors_t *v, const char *text, float *query);
void cz_map_scalar(const float *rows, unsigned count, const float *query, float *scores);
void cz_map_neon(const float *rows, unsigned count, const float *query, float *scores);
int cz_map_qpu_distance(const float *xy, unsigned count, float *distance2);
void cz_map_neon_distance(const float *xy, unsigned count, float *distance2);
int cz_map_qpu_xy(const float *xy, unsigned count, const float *matrix, float *out,
                  const float *bounds, u8 *codes, unsigned limit, unsigned *peak, u64 *launch);
int cz_map_qpu_workers(const float *rows, unsigned count, const float *query, float *scores,
                       u64 *launch_us, unsigned limit, unsigned *peak);
int cz_map_qpu(const float *rows, unsigned count, const float *query, float *scores,
               u64 *launch_us);
