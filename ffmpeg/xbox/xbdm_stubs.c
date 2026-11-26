/*
 * XBMC-360's pthreads uses the debug monitor (xbdm) for asynchronous thread
 * cancellation, which FFmpeg never asks for. Linking xbdm.lib would stop the
 * .xex from loading on consoles without xbdm, so these just fail.
 */
#include <xtl.h>

HRESULT DmGetThreadContext(DWORD thread_id, void *context)
{
    (void)thread_id;
    (void)context;
    return E_FAIL;
}

HRESULT DmSetThreadContext(DWORD thread_id, void *context)
{
    (void)thread_id;
    (void)context;
    return E_FAIL;
}
