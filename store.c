#include <stdlib.h>
#include <string.h>
#include "store.h"

typedef struct {
    char *date;     // YYYY-MM-DD
    char *activity;
    int seconds;
} Entry;

static GPtrArray *entries;   // in the order first logged
static GHashTable *lookup;   // "date\tactivity" -> Entry *
GPtrArray *rules;
Options options = {TRUE, TRUE, FALSE, 0};

static char *data_path(const char *name) {
    char *dir = g_build_filename(g_get_home_dir(), ".taskheatmap", NULL);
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

static Entry *find_entry(const char *date, const char *activity) {
    char *key = g_strconcat(date, "\t", activity, NULL);
    Entry *e = g_hash_table_lookup(lookup, key);
    g_free(key);
    return e;
}

int store_seconds(const char *date, const char *activity) {
    Entry *e = find_entry(date, activity);
    return e ? e->seconds : 0;
}

void store_set_seconds(const char *date, const char *activity, int seconds) {
    Entry *e = find_entry(date, activity);
    if (e == NULL) {
        e = g_new0(Entry, 1);
        e->date = g_strdup(date);
        e->activity = g_strdup(activity);
        g_ptr_array_add(entries, e);
        g_hash_table_insert(lookup, g_strconcat(date, "\t", activity, NULL), e);
    }
    e->seconds = CLAMP(seconds, 0, 24 * 3600);
}

void store_add_seconds(const char *date, const char *activity, int seconds) {
    store_set_seconds(date, activity, store_seconds(date, activity) + seconds);
}

void store_save_log(void) {
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < entries->len; i++) {
        Entry *e = g_ptr_array_index(entries, i);
        if (e->seconds > 0) {
            char hours[G_ASCII_DTOSTR_BUF_SIZE]; // always a '.', whatever the locale
            g_ascii_formatd(hours, sizeof(hours), "%.4f", e->seconds / 3600.0);
            g_string_append_printf(text, "%s\t%s\t%s\n", e->date, e->activity, hours);
        }
    }
    write_data_file("log.tsv", text->str);
    g_string_free(text, TRUE);
}

void store_add_rule(const char *app, const char *title, const char *activity) {
    Rule *r = g_new0(Rule, 1);
    r->app = g_strdup(app);
    r->title = g_strdup(title);
    r->activity = g_strdup(activity);
    g_ptr_array_add(rules, r);
}

static void rule_free(gpointer data) {
    Rule *r = data;
    g_free(r->app);
    g_free(r->title);
    g_free(r->activity);
    g_free(r);
}

void store_save_rules(void) {
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < rules->len; i++) {
        Rule *r = g_ptr_array_index(rules, i);
        g_string_append_printf(text, "%s\t%s\t%s\n", r->app, r->title, r->activity);
    }
    write_data_file("rules.tsv", text->str);
    g_string_free(text, TRUE);
}

static void load_option(GKeyFile *file, const char *key, gboolean *value) {
    if (g_key_file_has_key(file, "options", key, NULL)) {
        *value = g_key_file_get_boolean(file, "options", key, NULL);
    }
}

void store_save_options(void) {
    GKeyFile *file = g_key_file_new();
    g_key_file_set_boolean(file, "options", "auto_log", options.auto_log);
    g_key_file_set_boolean(file, "options", "keep_running", options.keep_running);
    g_key_file_set_boolean(file, "options", "sunday_first", options.sunday_first);
    g_key_file_set_integer(file, "options", "colour", options.colour);
    char *text = g_key_file_to_data(file, NULL, NULL);
    write_data_file("settings.ini", text);
    g_free(text);
    g_key_file_free(file);
}

void store_load(void) {
    entries = g_ptr_array_new();
    lookup = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    rules = g_ptr_array_new_with_free_func(rule_free);

    char **lines = read_data_lines("log.tsv");
    for (int i = 0; lines[i] != NULL; i++) {
        char **field = g_strsplit(lines[i], "\t", 3);
        if (g_strv_length(field) == 3) {
            double hours = g_ascii_strtod(field[2], NULL);
            store_set_seconds(field[0], field[1], (int)(CLAMP(hours, 0, 24) * 3600 + 0.5));
        }
        g_strfreev(field);
    }
    g_strfreev(lines);

    lines = read_data_lines("rules.tsv");
    for (int i = 0; lines[i] != NULL; i++) {
        char **field = g_strsplit(lines[i], "\t", 3);
        if (g_strv_length(field) == 3) {
            store_add_rule(field[0], field[1], field[2]);
        }
        g_strfreev(field);
    }
    g_strfreev(lines);

    char *path = data_path("settings.ini");
    GKeyFile *file = g_key_file_new();
    if (g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL)) {
        load_option(file, "auto_log", &options.auto_log);
        load_option(file, "keep_running", &options.keep_running);
        load_option(file, "sunday_first", &options.sunday_first);
        options.colour = g_key_file_get_integer(file, "options", "colour", NULL);
    }
    g_key_file_free(file);
    g_free(path);
}

char **store_read_activities(void) {
    return read_data_lines("activities.dat");
}

void store_write_activities(const char *text) {
    write_data_file("activities.dat", text);
}
