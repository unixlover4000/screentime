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

static int compare_names(gconstpointer a, gconstpointer b) {
    return g_ascii_strcasecmp(*(const char **)a, *(const char **)b);
}

GPtrArray *tracker_open_apps(void) {
    GPtrArray *apps = g_ptr_array_new_with_free_func(g_free);
    char *out = hyprctl("clients");
    if (out == NULL) {
        return apps;
    }
    char **lines = g_strsplit(out, "\n", -1);
    for (int i = 0; lines[i] != NULL; i++) {
        const char *value = field(lines[i], "class");
        if (value != NULL && *value != '\0' &&
            !g_ptr_array_find_with_equal_func(apps, value, g_str_equal, NULL)) {
            g_ptr_array_add(apps, g_strdup(value));
        }
    }
    g_ptr_array_sort(apps, compare_names);
    g_strfreev(lines);
    g_free(out);
    return apps;
}

const Rule *tracker_match(const char *app, const char *title) {
    const Rule *any_title = NULL;
    char *lower = g_utf8_strdown(title, -1);
    const Rule *match = NULL;

    for (guint i = 0; i < rules->len && match == NULL; i++) {
        const Rule *r = g_ptr_array_index(rules, i);
        if (g_ascii_strcasecmp(r->app, app) != 0) {
            continue;
        }
        if (r->title[0] == '\0') {
            if (any_title == NULL) any_title = r;
        } else {
            char *wanted = g_utf8_strdown(r->title, -1);
            if (strstr(lower, wanted) != NULL) match = r;
            g_free(wanted);
        }
    }
    g_free(lower);
    return match ? match : any_title;
}
