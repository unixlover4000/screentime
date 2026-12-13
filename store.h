// Saved data: activities' logged time, window rules and options, all in ~/.taskheatmap
#pragma once
#include <glib.h>

typedef struct {
    char *app;      // Hyprland window class
    char *title;    // text the window title must contain, or "" for any
    char *activity;
} Rule;

typedef struct {
    gboolean auto_log;
    gboolean keep_running;  // stay open in the background when the window closes
    gboolean sunday_first;
    int colour;
} Options;

extern GPtrArray *rules;    // of Rule *
extern Options options;

void store_load(void);

// Time is held in seconds and written to log.tsv as hours
int store_seconds(const char *date, const char *activity);
void store_set_seconds(const char *date, const char *activity, int seconds);
void store_add_seconds(const char *date, const char *activity, int seconds);
void store_save_log(void);

void store_add_rule(const char *app, const char *title, const char *activity);
void store_save_rules(void);
void store_save_options(void);

char **store_read_activities(void); // free with g_strfreev
void store_write_activities(const char *text);
