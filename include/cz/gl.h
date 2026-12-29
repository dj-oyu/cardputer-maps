/* CardputerOS MIT. Compile-only subset. Use the OS cz/gl.h when linking Maps. */
#pragma once
#include <cz/types.h>

typedef struct cz_gl_ctx cz_gl_ctx_t;
#define GL_ARRAY_BUFFER                         0x8892
#define GL_COLOR_BUFFER_BIT               0x00004000
#define GL_CULL_FACE                      0x0B44
#define GL_DEPTH_TEST                     0x0B71
#define GL_FLOAT                            0x1406
#define GL_FRAGMENT_SHADER                  0x8B30
#define GL_COMPILE_STATUS                   0x8B81
#define GL_LINK_STATUS                      0x8B82
#define GL_MAP_WRITE_BIT                        0x0002
#define GL_STREAM_DRAW                          0x88E0
#define GL_TRIANGLES                      0x0004
#define GL_VERTEX_SHADER                    0x8B31
int cz_gl_begin_frame_wait(cz_gl_ctx_t *ctx, int timeout_ms);
void cz_gl_bind(cz_gl_ctx_t *ctx);
cz_gl_ctx_t *cz_gl_create(int w, int h);
cz_gl_ctx_t *cz_gl_create_cached(int w, int h);
typedef u64 cz_gl_fence_t;
cz_gl_fence_t cz_gl_submit(cz_gl_ctx_t *ctx);
int cz_gl_fence_wait(cz_gl_fence_t fence, int timeout_ms);
u32 cz_gl_triangles_last(cz_gl_ctx_t *ctx);
void         cz_gl_destroy(cz_gl_ctx_t *ctx);
int          cz_gl_end_frame(cz_gl_ctx_t *ctx, u16 *dst_rgb565);
const u16 *cz_gl_output(cz_gl_ctx_t *ctx);
void glAttachShader(unsigned program, unsigned shader);
void glBindAttribLocation(unsigned program, unsigned index, const char *name);
void glBindBuffer(int target, u32 buffer);
void glBufferData(int target, ptrdiff_t size, const void *data, int usage);
void glClear(u32 mask);
void glClearColor(float r, float g, float b, float a);
void glCompileShader(unsigned shader);
unsigned glCreateProgram(void);
unsigned glCreateShader(int type);
void glDeleteShader(unsigned shader);
void glDisable(int cap);
void glDrawArrays(int mode, int first, int count);
void glEnableVertexAttribArray(u32 index);
void glGenBuffers(int n, u32 *buffers);
int glGetError(void);
void glGetShaderiv(unsigned shader, int pname, int *out);
void glUniformMatrix4fv(int location, int count, int transpose, const float *value);
void glVertexAttrib4Nub(unsigned index, u8 x, u8 y, u8 z, u8 w);
void glGetProgramiv(unsigned program, int pname, int *out);
int glGetUniformLocation(unsigned program, const char *name);
void glLinkProgram(unsigned program);
void *glMapBufferRange(int target, ptrdiff_t offset, ptrdiff_t length, unsigned access);
void glShaderSource(unsigned shader, int count, const char *const *src, const int *length);
void glUniform2f(int location, float x, float y);
void glUniform3f(int location, float x, float y, float z);
void glUniform4f(int location, float x, float y, float z, float w);
bool glUnmapBuffer(int target);
void glUseProgram(unsigned program);
void glVertexAttribPointer(u32 index, int size, int type, bool normalized,
                           int stride, const void *pointer);
#define GL_MODELVIEW  0x1700
#define GL_PROJECTION 0x1701
cz_gl_ctx_t *cz_gl_create_layer(int w, int h);
bool cz_gl_present_layer(cz_gl_ctx_t *ctx, int x, int y);
void cz_gl_begin_frame(cz_gl_ctx_t *ctx);
void glMatrixMode(int mode);
void glLoadIdentity(void);
void glOrtho(float l, float r, float b, float t, float znear, float zfar);
void glBegin(int mode);
void glColor3ub(u8 r, u8 g, u8 b);
void glVertex2f(float x, float y);
void glEnd(void);
#define GL_SHORT 0x1402
#define GL_INT 0x1404
#define GL_UNSIGNED_SHORT 0x1403
void glFlush(void);
#include <cz/gl_arrays.h>
