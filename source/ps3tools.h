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

/* Save data (ps3save.c): back up, restore, sign for this console and user. */
void ps3save_menu(void);

void ps3info_show(void);
void ps3info_temps(void);
#endif
