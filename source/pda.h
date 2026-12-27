#ifndef PDA_H
#define PDA_H

#include <stdbool.h>
#include <stddef.h>

/* The folder the sketchpad and the voice memos save in: "GodModePS3/<sub>" on the hard disk (or the
 * first writable USB drive). Made if missing; false when no drive can be written. */
bool pda_dir(const char *sub, char *out, size_t n, bool create); /* create: make it (only when saving) */
/* out is a path for fopen and opendir; this is the same folder as the file browser names it ("hdd0:/GodModePS3/voice").
 */
bool pda_dir_shown(const char *sub, char *out, size_t n);

/* The drawing board: pointer, mouse, pen tablet or uDraw. Saves baseline .jpg files. */
void draw_run(void);

/* Voice memos: record with a Wii Speak or a USB microphone, play them back. */
void memo_run(void);

#endif
