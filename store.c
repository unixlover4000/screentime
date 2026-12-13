#include <stdlib.h>
#include <string.h>
#include "store.h"

Options options = {TRUE, TRUE, FALSE};
GPtrArray *uses;
static GHashTable *lookup;      // "date\thour\tapp" -> Use *
static GHashTable *overrides;   // app -> category
static GHashTable *ignored;     // set of apps

static char *data_path(const char *name) {
    char *dir = g_build_filename(g_get_home_dir(), ".screentime", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *path = g_build_filename(dir, name, NULL);
    g_free(dir);
    return path;
}

// Replaces the file in one step, so a failed write leaves the old one intact
static void write_data_file(const char *name, const char *text) {
    char *path = data_path(name);
    GError *error = NULL;
    if (!g_file_set_contents(path, text, -1, &error)) {
        g_warning("Could not save %s: %s", path, error->message);
        g_error_free(error);
    }
    g_free(path);
}

static char **read_data_lines(const char *name) {
    char *path = data_path(name);
    char *text = NULL;
    g_file_get_contents(path, &text, NULL, NULL); // No file means no data yet
    char **lines = g_strsplit(text ? text : "", "\n", -1);
    g_free(text);
    g_free(path);
    return lines;
}

void store_add(const char *date, int hour, const char *app, int seconds) {
    char *key = g_strdup_printf("%s\t%d\t%s", date, hour, app);
    Use *use = g_hash_table_lookup(lookup, key);
    if (use == NULL) {
        use = g_new0(Use, 1);
        g_strlcpy(use->date, date, sizeof(use->date));
        use->hour = CLAMP(hour, 0, 23);
        use->app = g_strdup(app);
        g_ptr_array_add(uses, use);
        g_hash_table_insert(lookup, key, use);
    } else {
        g_free(key);
    }
    use->seconds += seconds;
}

void store_save_usage(void) {
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < uses->len; i++) {
        Use *u = g_ptr_array_index(uses, i);
        if (u->seconds > 0) {
            g_string_append_printf(text, "%s\t%d\t%s\t%d\n", u->date, u->hour, u->app, u->seconds);
        }
    }
    write_data_file("usage.tsv", text->str);
    g_string_free(text, TRUE);
}

void store_remove(const char *app) {
    for (guint i = uses->len; i > 0; i--) {
        Use *u = g_ptr_array_index(uses, i - 1);
        if (strcmp(u->app, app) == 0) {
            char *key = g_strdup_printf("%s\t%d\t%s", u->date, u->hour, u->app);
            g_hash_table_remove(lookup, key);
            g_free(key);
            g_ptr_array_remove_index(uses, i - 1);
            g_free(u->app);
            g_free(u);
        }
    }
    store_save_usage();
}

gboolean store_ignored(const char *app) {
    if (g_hash_table_contains(ignored, app)) {
        return TRUE;
    }
    char *class = g_strndup(app, strcspn(app, "/"));
    gboolean found = g_hash_table_contains(ignored, class);
    g_free(class);
    return found;
}

GList *store_ignored_list(void) {
    return g_list_sort(g_hash_table_get_keys(ignored), (GCompareFunc)strcmp);
}

void store_set_ignored(const char *app, gboolean ignore) {
    if (ignore) {
        g_hash_table_add(ignored, g_strdup(app));
    } else {
        g_hash_table_remove(ignored, app);
    }

    GString *text = g_string_new(NULL);
    GList *apps = store_ignored_list();
    for (GList *l = apps; l != NULL; l = l->next) {
        g_string_append_printf(text, "%s\n", (char *)l->data);
    }
    g_list_free(apps);
    write_data_file("ignored.txt", text->str);
    g_string_free(text, TRUE);
}

const char *store_override(const char *app) {
    return g_hash_table_lookup(overrides, app);
}

void store_set_override(const char *app, const char *category) {
    g_hash_table_insert(overrides, g_strdup(app), g_strdup(category));

    GString *text = g_string_new(NULL);
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, overrides);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        g_string_append_printf(text, "%s\t%s\n", (char *)key, (char *)value);
    }
    write_data_file("categories.tsv", text->str);
    g_string_free(text, TRUE);
}

static void load_option(GKeyFile *file, const char *key, gboolean *value) {
    if (g_key_file_has_key(file, "options", key, NULL)) {
        *value = g_key_file_get_boolean(file, "options", key, NULL);
    }
}

void store_save_options(void) {
    GKeyFile *file = g_key_file_new();
    g_key_file_set_boolean(file, "options", "tracking", options.tracking);
    g_key_file_set_boolean(file, "options", "keep_running", options.keep_running);
    g_key_file_set_boolean(file, "options", "sunday_first", options.sunday_first);
    char *text = g_key_file_to_data(file, NULL, NULL);
    write_data_file("settings.ini", text);
    g_free(text);
    g_key_file_free(file);
}

// Before the rename, data lived in ~/.taskheatmap. Copies it over once.
static void import_old_data(void) {
    static const char *NAMES[] = {"usage.tsv", "categories.tsv", "settings.ini"};
    char *dir = g_build_filename(g_get_home_dir(), ".screentime", NULL);
    gboolean first_run = !g_file_test(dir, G_FILE_TEST_EXISTS);
    g_free(dir);

    for (guint i = 0; first_run && i < G_N_ELEMENTS(NAMES); i++) {
        char *old = g_build_filename(g_get_home_dir(), ".taskheatmap", NAMES[i], NULL);
        char *text = NULL;
        if (g_file_get_contents(old, &text, NULL, NULL)) {
            write_data_file(NAMES[i], text);
        }
        g_free(text);
        g_free(old);
    }
}

void store_load(void) {
    import_old_data();
    uses = g_ptr_array_new();
    lookup = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    overrides = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

    char **lines = read_data_lines("usage.tsv");
    for (int i = 0; lines[i] != NULL; i++) {
        char **field = g_strsplit(lines[i], "\t", 4);
        if (g_strv_length(field) == 4) {
            store_add(field[0], atoi(field[1]), field[2], atoi(field[3]));
        }
        g_strfreev(field);
    }
    g_strfreev(lines);

    lines = read_data_lines("categories.tsv");
    for (int i = 0; lines[i] != NULL; i++) {
        char **field = g_strsplit(lines[i], "\t", 2);
        if (g_strv_length(field) == 2) {
            g_hash_table_insert(overrides, g_strdup(field[0]), g_strdup(field[1]));
        }
        g_strfreev(field);
    }
    g_strfreev(lines);

    ignored = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    lines = read_data_lines("ignored.txt");
    for (int i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] != '\0') {
            g_hash_table_add(ignored, g_strdup(lines[i]));
        }
    }
    g_strfreev(lines);

    char *path = data_path("settings.ini");
    GKeyFile *file = g_key_file_new();
    if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL)) {
        load_option(file, "tracking", &options.tracking);
        load_option(file, "keep_running", &options.keep_running);
        load_option(file, "sunday_first", &options.sunday_first);
    }
    g_key_file_free(file);
    g_free(path);
}
