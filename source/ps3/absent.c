/* What the shared code can ask for and a PS3 doesn't have. */
#include <string.h>
#include <gccore.h>
#include "archive.h"
#include "otp.h"
#include "virt.h"

/* the Wii's fuses */
bool otp_read_all(u8 out[OTP_SIZE])
{
    memset(out, 0, OTP_SIZE);
    return false;
}

/* GodModeWii's own disc driver, which counts the errors it read past; here the system reads discs */
void virt_disc_tolerate(bool on, bool (*cancel)(void))
{
    (void)on;
    (void)cancel;
}
u32 virt_disc_error_count(void)
{
    return 0;
}
u64 virt_disc_error_bytes(void)
{
    return 0;
}
bool virt_disc_error_overflow(void)
{
    return false;
}
bool virt_disc_error_get(u32 i, u64 *file_off, u64 *disc_off, u64 *len)
{
    (void)i;
    (void)file_off;
    (void)disc_off;
    (void)len;
    return false;
}

/* audio CDs in a USB drive (libwiiucd) */
int cdda_disc(archive_t *a, const struct cdm_names **names, const char **label)
{
    (void)a;
    (void)names;
    (void)label;
    return 0;
}
