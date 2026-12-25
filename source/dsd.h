#ifndef DSD_H
#define DSD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* DSD music: DSF and DSDIFF (.dff) files, plain or DST-packed, as 16-bit PCM at 1/64 of the DSD rate (44.1 kHz for the
 * usual 2.8224 MHz). No system calls. */

typedef struct {
    int channels;
    uint32_t dsd_rate; /* bits a second for each channel */
    int rate;          /* of the PCM */
    uint64_t frames;   /* of PCM */
    bool dst;
    const char *format; /* "DSF" or "DFF" */
} dsd_info;

/* As much as there is at off, up to len; 0 or less at the end or on an error. */
typedef long (*dsd_read_fn)(void *ctx, uint64_t off, void *buf, uint32_t len);

typedef struct dsd dsd_t;
bool dsd_is_file(const uint8_t *head, uint32_t n);
dsd_t *dsd_open(dsd_read_fn read, void *ctx, uint64_t size);
const dsd_info *dsd_get_info(const dsd_t *d);
uint32_t dsd_read(dsd_t *d, int16_t *out, uint32_t frames); /* interleaved; 0 at the end */
bool dsd_seek(dsd_t *d, uint64_t frame);
void dsd_close(dsd_t *d);
#endif
