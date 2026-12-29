/* CardputerOS MIT. Compile-only subset of the client array API. */
#pragma once
#define GL_VERTEX_ARRAY 0x8074
void glEnableClientState(int array);
void glVertexPointer(int size, int type, int stride, const void *pointer);
void glDrawElements(int mode, int count, int type, const void *indices);
