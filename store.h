// Saved data, all in ~/.screentime
#pragma once
#include <glib.h>

typedef struct {
    char date[11];  // YYYY-MM-DD
    int hour;       // 0 to 23
    char *app;      // window class, or "class/Site" for a recognised website
    int seconds;
} Use;

typedef struct {
    gboolean tracking;
    gboolean keep_running;  // stay open in the background when the window closes
    gboolean sunday_first;
} Options;

extern Options options;
extern GPtrArray *uses;     // of Use *

void store_load(void);
void store_add(const char *date, int hour, const char *app, int seconds);
void store_save_usage(void);
// The category the user picked for an app, or NULL
const char *store_override(const char *app);
void store_set_override(const char *app, const char *category);
void store_save_options(void);

// Deletes everything logged for an app
void store_remove(const char *app);
// Apps the user doesn't want tracked. Ignoring a browser covers its sites.
gboolean store_ignored(const char *app);
void store_set_ignored(const char *app, gboolean ignore);
// Sorted names of the ignored apps; free the list, not the strings
GList *store_ignored_list(void);
