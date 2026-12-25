#ifndef GMU_SCREEN_H
#define GMU_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

/* The picture GodModePS3 draws is an 852 x 480 YUY2 framebuffer, 16:9, GodModeU's size, which the text console and
 * the viewers take from SCREEN_W and SCREEN_H. A thread shows it about 60 times a second, scaled to the TV's
 * resolution (1.5 times at 720p). Only the rows that changed are converted again. */

#define SCREEN_W 852
#define SCREEN_H 480

/* RSX, the video mode and the thread that shows the picture. False if any of them could not be had. */
bool screen_init(void);
void screen_shutdown(void);

/* The framebuffer everything draws into. */
uint8_t *screen_xfb(void);
/* Shows another YUY2 buffer of the same size instead (video frames); NULL goes back to the xfb. */
void screen_show(const uint8_t *yuy2);
/* The colour around the picture (the theme's background, as a YUY2 pixel pair). */
void screen_set_border(uint32_t yuy2_pair);
/* Around a redraw of the whole frame (clear, then draw), or a picture copied in: the TV keeps the last picture until
 * it is done. */
void screen_hold(bool on);
/* Fills the whole framebuffer with one YUY2 pixel pair. */
void screen_clear(uint32_t yuy2_pair);
/* Waits for the next frame to be shown (VIDEO_WaitVSync). */
void screen_vsync(void);
/* Waits until the framebuffer as it is now is on the TV (before a long blocking call). */
void screen_flush(void);
/* The TV's picture size, for the About page. */
void screen_mode(int *w, int *h);

#endif
