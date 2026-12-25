#ifndef DST_H
#define DST_H
#include <stdbool.h>
#include <stdint.h>

/* DST (Direct Stream Transfer), the lossless packing of DSD on Super Audio CDs: ISO/IEC 14496-3 part 10. No system
 * calls. */

#define DSD_FRAME  4704 /* bytes a channel in 1/75 s at 2.8224 MHz */
#define DST_MAX_CH 6

typedef struct dst dst_t;
dst_t *dst_new(void);
void dst_free(dst_t *d);
/* One frame into DSD_FRAME * ch bytes, a byte of each channel in turn, the first sample in the top bit. False: damaged.
 */
bool dst_decode(dst_t *d, const uint8_t *in, uint32_t len, int ch, uint8_t *out);
#endif
