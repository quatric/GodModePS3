#ifndef GMP_PS3SIGN_H
#define GMP_PS3SIGN_H
#include <stdbool.h>
#include <stdint.h>
#include "sfo.h"

typedef struct {
    uint8_t idps[16], psid[16]; /* never shown or written anywhere but into the save's own signature */
} sign_ids;

enum { SIGN_OK, SIGN_MAYBE, SIGN_NO_SFO, SIGN_NO_PFD, SIGN_BAD_PFD, SIGN_WRITE };

bool sign_console(sign_ids *out); /* false on official firmware, which doesn't tell */
bool sign_owner(const sfo_file *s, uint32_t *user, char account[17]);
/* dir is a real path. unlock clears the copy protection flag. SIGN_MAYBE: signed, but this game has a key of its own
 * for one of the hashes, so it may refuse the save. */
int sign_save(const char *dir, const sign_ids *ids, uint32_t user, const char *account, bool unlock);
#endif
