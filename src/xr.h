/* VR mode (Steam Frame): see xr.c. Without NG_XR these are empty. */
#ifndef NG_XR_H
#define NG_XR_H
#ifdef NG_XR
int  xr_init(int w, int h);          /* after gfx_init: OpenXR session on the player's EGL context; 0 = ok, else the player stays 2D */
int  xr_active(void);
void xr_present(int fbw, int fbh);   /* before the swap: the window's picture goes to the headset */
int  xr_pointer(int ww, int wh, int *x, int *y, int *down);   /* controller ray on the panel, in window coordinates; 0 = none */
void xr_dice(float k, float u, float v, float home_r, float t, float hop, const float M[3][3], const float acc[3]);   /* the flying dice: k = 0..1 (0 = at home, off), home on the panel (u, v = 0..1), radius at home as a fraction of the panel width, time, hop 0..1, rotation (die -> panel), accent colour */
void xr_dice_mesh(const float v[12][3], const int tri[20][3]);   /* once: the corners and faces of the die */
#else
static inline int  xr_init(int w, int h) { return -1; }
static inline int  xr_active(void) { return 0; }
static inline void xr_present(int fbw, int fbh) { }
static inline int  xr_pointer(int ww, int wh, int *x, int *y, int *down) { return 0; }
static inline void xr_dice(float k, float u, float v, float home_r, float t, float hop, const float M[3][3], const float acc[3]) { }
static inline void xr_dice_mesh(const float v[12][3], const int tri[20][3]) { }
#endif
#endif
