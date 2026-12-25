#ifndef GMP_COMPAT_IVORBISFILE_H
#define GMP_COMPAT_IVORBISFILE_H
/* Tremor's interface on libvorbisfile: 16-bit signed samples in this machine's order. */
#include <vorbis/vorbisfile.h>
static inline long gmp_ov_read(OggVorbis_File *vf, char *buf, int len, int *section)
{
    return ov_read(vf, buf, len, 1, 2, 1, section);
}
#define ov_read(vf, buf, len, section) gmp_ov_read(vf, buf, len, section)
#endif
