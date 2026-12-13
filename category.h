// Works out what an app is and which category it belongs to
#pragma once
#include <gio/gio.h>

#define CATEGORY_COUNT 10

typedef struct {
    const char *name;
    const char *colour;
} Category;

extern const Category CATEGORIES[CATEGORY_COUNT];

// What to log for a window: its class, or "class/Site" in a browser. Caller frees.
char *category_key(const char *class, const char *title);
// Index into CATEGORIES, honouring the user's own choice
int category_of(const char *key);
// Readable name (caller frees) and icon (may be NULL; owned by this module)
char *category_app_name(const char *key);
GIcon *category_app_icon(const char *key);
