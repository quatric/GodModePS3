#ifndef PS3TOOLS_H
#define PS3TOOLS_H
#include <stdbool.h>

/* What only a PS3 has. Paths are the app's own ("hdd0:/x"). */

/* Packages (ps3pkg.c): copied where the XMB's Package Manager lists them, or queued as an install on the XMB. */
void ps3pkg_install(char **paths, int n);
void ps3pkg_menu(void); /* every .pkg at the top of the drives and in their usual folders */

/* Disc images (ps3iso.c), mounted by Cobra. */
bool ps3iso_is_name(const char *name);
bool ps3iso_mount(const char *path);
bool ps3iso_unmount(void);

/* The disc in the drive (ps3disc.c): its files, or a sector image. */
void ps3disc_menu(void);
/* Dumps set up once (what, where to, what to do about bad sectors) and then run with no questions. */
void ps3disc_quick(void);

/* Redump's lists of known-good dumps (redump.c). */
void redump_offer(bool ps3, u64 size, const char *sha1); /* after a clean dump: asks first */
void redump_check_file(const char *path);                /* an image that is there already */

/* Box art from GameTDB (covers.c). */
bool covers_id(const char *name, char id[10]); /* the game ID in a file or folder name */
void covers_show(const char *id);

/* Save data (ps3save.c): back up, restore, sign for this console and user. */
void ps3save_menu(void);

void ps3info_show(void);
void ps3info_temps(void);
#endif
