#include <string.h>
#include "tracker.h"

static char *hyprctl(const char *command) {
    const char *argv[] = {"hyprctl", command, NULL};
    char *out = NULL;
    int status = 0;
    if (!g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL, NULL, &out, NULL, &status, NULL) || status != 0) {
        g_free(out);
        return NULL;
    }
    return out;
}

// Value of a "\tname: value" line, or NULL if this isn't that line
static const char *field(const char *line, const char *name) {
    if (line[0] != '\t' || !g_str_has_prefix(line + 1, name)) {
        return NULL;
    }
    const char *rest = line + 1 + strlen(name);
    return g_str_has_prefix(rest, ": ") ? rest + 2 : NULL;
}

gboolean tracker_focused(char **app, char **title) {
    char *out = hyprctl("activewindow");
    if (out == NULL) {
        return FALSE;
    }
    *app = NULL;
    *title = NULL;
    char **lines = g_strsplit(out, "\n", -1);
    for (int i = 0; lines[i] != NULL; i++) {
        const char *value;
        if (*app == NULL && (value = field(lines[i], "class")) != NULL) {
            *app = g_strdup(value);
        } else if (*title == NULL && (value = field(lines[i], "title")) != NULL) {
            *title = g_strdup(value);
        }
    }
    g_strfreev(lines);
    g_free(out);
    // Nothing focused, e.g. an empty workspace
    if (*app == NULL) *app = g_strdup("");
    if (*title == NULL) *title = g_strdup("");
    return TRUE;
}

// hyprlock leaves the last window focused, so look for the process itself
gboolean tracker_locked(void) {
    const char *argv[] = {"pidof", "hyprlock", NULL};
    int status = 1;
    return g_spawn_sync(NULL, (char **)argv, NULL,
                        G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                        NULL, NULL, NULL, NULL, &status, NULL) && status == 0;
}
