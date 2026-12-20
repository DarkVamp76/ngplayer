/* VR mode (Steam Frame): see xr.c. Without NG_XR these are empty. */
#ifndef NG_XR_H
#define NG_XR_H
#ifdef NG_XR
int  xr_init(int w, int h);          /* after gfx_init: OpenXR session on the player's EGL context; 0 = ok, else the player stays 2D */
int  xr_active(void);
void xr_present(int fbw, int fbh);   /* before the swap: the window's picture goes to the headset */
int  xr_pointer(int ww, int wh, int *x, int *y, int *down);   /* controller ray on the panel, in window coordinates; 0 = none */
void xr_dice(float k, float u, float v, float home_r, float t, float hop, const float M[3][3], const float acc[3]);   /* the flying dice: k = 0..1 (0 = at home, off), home on the panel (u, v = 0..1), radius at home as a fraction of the panel width, time, hop 0..1, rotation (die -> panel), accent colour */
void xr_scene_begin(float view_w, float view_h);   /* start of a frame: the list of 3D objects is empty again; the size of the player view in view units */
void xr_bar(float x, float y, float w, float h, float lvl, const float rgb[3], float pk);   /* a channel bar (track x, y, w, h in view units; level and peak 0..1): grows out of the panel */
void xr_voxel(float x, float y, float w, float h, const float lv[64], const float cols[15]);   /* the voxel field: view area in view units, the 64 band levels, the colours c0 c1 c2 fog bg0 (15 floats): cubes standing in the room in front of the panel */
void xr_dice_mesh(const float v[12][3], const int tri[20][3]);   /* once: the corners and faces of the die */
#else
static inline int  xr_init(int w, int h) { return -1; }
static inline int  xr_active(void) { return 0; }
static inline void xr_present(int fbw, int fbh) { }
static inline int  xr_pointer(int ww, int wh, int *x, int *y, int *down) { return 0; }
static inline void xr_dice(float k, float u, float v, float home_r, float t, float hop, const float M[3][3], const float acc[3]) { }
static inline void xr_scene_begin(float view_w, float view_h) { }
static inline void xr_bar(float x, float y, float w, float h, float lvl, const float rgb[3], float pk) { }
static inline void xr_voxel(float x, float y, float w, float h, const float lv[64], const float cols[15]) { }
static inline void xr_dice_mesh(const float v[12][3], const int tri[20][3]) { }
#endif
#endif
