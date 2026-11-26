/* Shared by the library's own files: the D3D device lock (x360hw.cpp). */
#pragma once
#include <xtl.h>
#include <stdint.h>

/* Exclusive use of the device from the calling thread. */
D3DDevice *gfx_begin(void);
void gfx_end(void);
