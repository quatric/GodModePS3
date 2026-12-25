/* Reads a Redump list (Logiqx XML). No system calls: tests/unit.c runs it on the computer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "redumpdat.h"

/* An attribute of the tag at t (up to its '>'), with the five XML entities undone. */
static bool attr(const char *t, const char *name, char *out, size_t cap)
{
    const char *end = strchr(t, '>');
    size_t nl = strlen(name), o = 0;
    for (const char *p = t; end && (p = strstr(p, name)) && p < end; p++) {
        if (p[-1] != ' ' || p[nl] != '=' || p[nl + 1] != '"') continue;
        static const char *const ENT[] = {"&amp;", "&quot;", "&apos;", "&lt;", "&gt;"};
        for (p += nl + 2; *p && *p != '"' && o + 1 < cap;) {
            int k = 0;
            while (k < 5 && strncmp(p, ENT[k], strlen(ENT[k])))
                k++;
            out[o++] = k < 5 ? "&\"'<>"[k] : *p;
            p += k < 5 ? strlen(ENT[k]) : 1;
        }
        out[o] = '\0';
        return true;
    }
    return false;
}

/* 1 match (name filled in), 0 none, -1 not a datfile. */
int redump_lookup(const char *xml, uint64_t size, const char *sha1, char *name, size_t cap, int *games)
{
    const char *g = strstr(xml, "<datafile") ? strstr(xml, "<game ") : NULL;
    if (!g) return -1;
    *games = 0;
    int found = 0;
    while (g) {
        const char *next = strstr(g + 6, "<game ");
        (*games)++;
        for (const char *r = g; !found && (r = strstr(r, "<rom ")) && (!next || r < next); r += 5) {
            char s[24], h[48];
            if (attr(r, "size", s, sizeof(s)) && attr(r, "sha1", h, sizeof(h)) && strtoull(s, NULL, 10) == size &&
                !strcasecmp(h, sha1)) {
                if (!attr(g, "name", name, cap)) snprintf(name, cap, "(unnamed)");
                found = 1;
            }
        }
        g = next;
    }
    return found;
}
