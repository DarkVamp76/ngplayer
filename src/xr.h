/* VR mode (Steam Frame): see xr.c. Without NG_XR these are empty. */
#ifndef NG_XR_H
#define NG_XR_H
#ifdef NG_XR
int  xr_init(int w, int h);          /* after gfx_init: OpenXR session on the player's EGL context; 0 = ok, else the player stays 2D */
int  xr_active(void);
void xr_present(int fbw, int fbh);   /* before the swap: the window's picture goes to the headset */
#else
static inline int  xr_init(int w, int h) { return -1; }
static inline int  xr_active(void) { return 0; }
static inline void xr_present(int fbw, int fbh) { }
#endif
#endif
