#include <gtk/gtk.h>
#include <string.h>
#include <stdlib.h>
#include <glib.h> // For g_get_home_dir

#define WEEKS 53
#define CELL 12
#define STEP 15          // cell plus gap
#define LABEL_WIDTH 32   // room for weekday names
#define LABEL_HEIGHT 18  // room for month names
#define DATA_DIR ".taskheatmap"
#define LOG_FILE "log.tsv"              // one "date<TAB>activity<TAB>hours" line per entry
#define ACTIVITIES_FILE "activities.dat" // one activity name per line

typedef struct {
    char *date;     // YYYY-MM-DD
    char *activity;
    int hours;
} Entry;

static GPtrArray *entries;
static GtkWidget *stats_label;
static GtkWidget *drawing_area;
static GtkWidget *task_combo_box;
static GtkWidget *hours_spin;
static GtkWidget *log_button;
static GtkWidget *clear_button;
static GtkWidget *remove_button;

// Helper Functions
static void format_date(char *buffer, size_t size, int days_ago) {
    GDateTime *now = g_date_time_new_now_local();
    GDateTime *day = g_date_time_add_days(now, -days_ago);
    char *text = g_date_time_format(day, "%Y-%m-%d");
    g_strlcpy(buffer, text, size);
    g_free(text);
    g_date_time_unref(day);
    g_date_time_unref(now);
}

static char *data_path(const char *name) {
    char *dir = g_build_filename(g_get_home_dir(), DATA_DIR, NULL);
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

static void entry_free(gpointer data) {
    Entry *e = data;
    g_free(e->date);
    g_free(e->activity);
    g_free(e);
}

static Entry *find_entry(const char *date, const char *activity) {
    for (guint i = 0; i < entries->len; i++) {
        Entry *e = g_ptr_array_index(entries, i);
        if (strcmp(e->date, date) == 0 && strcmp(e->activity, activity) == 0) {
            return e;
        }
    }
    return NULL;
}

static void set_hours(const char *date, const char *activity, int hours) {
    Entry *e = find_entry(date, activity);
    if (e == NULL) {
        e = g_new0(Entry, 1);
        e->date = g_strdup(date);
        e->activity = g_strdup(activity);
        g_ptr_array_add(entries, e);
    }
    e->hours = hours;
}

static void save_log(void) {
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < entries->len; i++) {
        Entry *e = g_ptr_array_index(entries, i);
        if (e->hours > 0) {
            g_string_append_printf(text, "%s\t%s\t%d\n", e->date, e->activity, e->hours);
        }
    }
    write_data_file(LOG_FILE, text->str);
    g_string_free(text, TRUE);
}

static void load_log(void) {
    entries = g_ptr_array_new_with_free_func(entry_free);

    char **lines = read_data_lines(LOG_FILE);
    for (int i = 0; lines[i] != NULL; i++) {
        char **field = g_strsplit(lines[i], "\t", 3);
        if (g_strv_length(field) == 3) {
            set_hours(field[0], field[1], atoi(field[2]));
        }
        g_strfreev(field);
    }
    g_strfreev(lines);
}

// Position of an activity in the dropdown, or -1
static int activity_index(const char *name) {
    GtkTreeModel *model = gtk_combo_box_get_model(GTK_COMBO_BOX(task_combo_box));
    GtkTreeIter iter;
    int index = 0;
    for (gboolean ok = gtk_tree_model_get_iter_first(model, &iter); ok;
         ok = gtk_tree_model_iter_next(model, &iter), index++) {
        char *text = NULL;
        gtk_tree_model_get(model, &iter, 0, &text, -1);
        int same = g_strcmp0(text, name) == 0;
        g_free(text);
        if (same) {
            return index;
        }
    }
    return -1;
}

static void save_activities(void) {
    GtkTreeModel *model = gtk_combo_box_get_model(GTK_COMBO_BOX(task_combo_box));
    GtkTreeIter iter;
    GString *text = g_string_new(NULL);
    for (gboolean ok = gtk_tree_model_get_iter_first(model, &iter); ok;
         ok = gtk_tree_model_iter_next(model, &iter)) {
        char *name = NULL;
        gtk_tree_model_get(model, &iter, 0, &name, -1);
        g_string_append_printf(text, "%s\n", name);
        g_free(name);
    }
    write_data_file(ACTIVITIES_FILE, text->str);
    g_string_free(text, TRUE);
}

static void load_activities(void) {
    char **lines = read_data_lines(ACTIVITIES_FILE);
    for (int i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] != '\0' && activity_index(lines[i]) < 0) {
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(task_combo_box), lines[i]);
        }
    }
    g_strfreev(lines);
    gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), 0);
}

// Name of the selected activity (caller frees), or NULL if none
static char *selected_activity(void) {
    return gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(task_combo_box));
}

static int hours_days_ago(const char *activity, int days_ago) {
    if (activity == NULL) {
        return 0;
    }
    char date[11];
    format_date(date, sizeof(date), days_ago);
    Entry *e = find_entry(date, activity);
    return e ? e->hours : 0;
}

// The grid runs Monday to Sunday, so it starts on a Monday 52 weeks back
static int days_shown(void) {
    GDateTime *now = g_date_time_new_now_local();
    int weekday = g_date_time_get_day_of_week(now); // 1 is Monday
    g_date_time_unref(now);
    return (WEEKS - 1) * 7 + weekday;
}

static void update_stats_label(const char *activity) {
    int total = 0, days = 0;

    for (int i = 0; i < days_shown(); i++) {
        int hours = hours_days_ago(activity, i);
        if (hours > 0) {
            total += hours;
            days++;
        }
    }

    char text[160];
    if (activity == NULL) {
        g_strlcpy(text, "Add an activity to start logging.", sizeof(text));
    } else if (days == 0) {
        g_strlcpy(text, "Nothing logged yet.", sizeof(text));
    } else {
        snprintf(text, sizeof(text), "%d %s on %d %s, %.1f per day logged",
                 total, total == 1 ? "hour" : "hours",
                 days, days == 1 ? "day" : "days", (double)total / days);
    }
    gtk_label_set_text(GTK_LABEL(stats_label), text);
}

// Shades of green from the fewest hours to the most, for light and dark themes
static const double LIGHT_SHADES[4][3] = {
    {0.67, 0.87, 0.65}, {0.40, 0.74, 0.42}, {0.19, 0.57, 0.27}, {0.07, 0.37, 0.16}};
static const double DARK_SHADES[4][3] = {
    {0.08, 0.30, 0.16}, {0.10, 0.46, 0.22}, {0.20, 0.65, 0.30}, {0.38, 0.85, 0.42}};

static void draw_text(GtkWidget *widget, cairo_t *cr, double x, double y, const char *text) {
    PangoLayout *layout = gtk_widget_create_pango_layout(widget, NULL);
    char *markup = g_markup_printf_escaped("<span size='small'>%s</span>", text);
    pango_layout_set_markup(layout, markup, -1);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_free(markup);
    g_object_unref(layout);
}

gboolean on_draw(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
    GdkRGBA fg;
    GtkStyleContext *style = gtk_widget_get_style_context(widget);
    gtk_style_context_get_color(style, gtk_style_context_get_state(style), &fg);
    int dark = fg.red + fg.green + fg.blue > 1.5; // light text means a dark theme
    const double (*shades)[3] = dark ? DARK_SHADES : LIGHT_SHADES;

    char *activity = selected_activity();
    int count = days_shown();
    GDateTime *now = g_date_time_new_now_local();
    int last_month = 0, last_label_column = -3;

    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.7);
    draw_text(widget, cr, 0, LABEL_HEIGHT + 0 * STEP - 2, "Mon");
    draw_text(widget, cr, 0, LABEL_HEIGHT + 2 * STEP - 2, "Wed");
    draw_text(widget, cr, 0, LABEL_HEIGHT + 4 * STEP - 2, "Fri");

    for (int i = 0; i < count; i++) {
        int x = LABEL_WIDTH + (i / 7) * STEP;
        int y = LABEL_HEIGHT + (i % 7) * STEP;
        int days_ago = count - 1 - i;

        // Name each month above the first column that starts in it
        if (i % 7 == 0) {
            GDateTime *day = g_date_time_add_days(now, -days_ago);
            int month = g_date_time_get_month(day);
            if (month != last_month && i / 7 - last_label_column >= 3 && i / 7 < WEEKS - 1) {
                char *name = g_date_time_format(day, "%b");
                cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.7);
                draw_text(widget, cr, x, 0, name);
                g_free(name);
                last_label_column = i / 7;
            }
            last_month = month;
            g_date_time_unref(day);
        }

        int hours = hours_days_ago(activity, days_ago);
        if (hours <= 0) {
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.09);
        } else {
            const double *c = shades[hours <= 2 ? 0 : hours <= 4 ? 1 : hours <= 6 ? 2 : 3];
            cairo_set_source_rgb(cr, c[0], c[1], c[2]);
        }
        cairo_rectangle(cr, x, y, CELL, CELL);
        cairo_fill(cr);

        if (days_ago == 0) { // outline today
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.9);
            cairo_set_line_width(cr, 1);
            cairo_rectangle(cr, x - 0.5, y - 0.5, CELL + 1, CELL + 1);
            cairo_stroke(cr);
        }
    }
    g_date_time_unref(now);
    g_free(activity);

    return FALSE;
}

static gboolean on_tooltip(GtkWidget *widget, int x, int y, gboolean keyboard,
                           GtkTooltip *tooltip, gpointer data) {
    if (keyboard || x < LABEL_WIDTH || y < LABEL_HEIGHT) {
        return FALSE;
    }
    int column = (x - LABEL_WIDTH) / STEP;
    int row = (y - LABEL_HEIGHT) / STEP;
    int i = column * 7 + row;
    int count = days_shown();
    if (row > 6 || i >= count) {
        return FALSE;
    }

    GDateTime *now = g_date_time_new_now_local();
    GDateTime *day = g_date_time_add_days(now, -(count - 1 - i));
    char *date = g_date_time_format(day, "%a %-d %b %Y");
    char *activity = selected_activity();
    int hours = hours_days_ago(activity, count - 1 - i);
    char *text = hours > 0
        ? g_strdup_printf("%s: %d %s", date, hours, hours == 1 ? "hour" : "hours")
        : g_strdup_printf("%s: nothing logged", date);
    gtk_tooltip_set_text(tooltip, text);

    // Move the tooltip with the pointer from one square to the next
    GdkRectangle cell = {LABEL_WIDTH + column * STEP, LABEL_HEIGHT + row * STEP, STEP, STEP};
    gtk_tooltip_set_tip_area(tooltip, &cell);

    g_free(text);
    g_free(activity);
    g_free(date);
    g_date_time_unref(day);
    g_date_time_unref(now);
    return TRUE;
}

// Brings everything on screen in line with the selected activity
static void refresh(void) {
    char *activity = selected_activity();
    int today = hours_days_ago(activity, 0);

    update_stats_label(activity);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(hours_spin), today > 0 ? today : 1);
    gtk_widget_set_sensitive(hours_spin, activity != NULL);
    gtk_widget_set_sensitive(log_button, activity != NULL);
    gtk_widget_set_sensitive(clear_button, today > 0);
    gtk_widget_set_sensitive(remove_button, activity != NULL);
    gtk_widget_queue_draw(drawing_area); // Redraw the heatmap
    g_free(activity);
}

// Sets today's hours for the selected activity; 0 clears them
static void set_today(int hours) {
    char *activity = selected_activity();
    if (activity != NULL) {
        char date[11];
        format_date(date, sizeof(date), 0);
        set_hours(date, activity, hours);
        save_log();
        g_free(activity);
        refresh();
    }
}

static void on_log_hours(GtkWidget *widget, gpointer data) {
    gtk_spin_button_update(GTK_SPIN_BUTTON(hours_spin)); // take any typed value
    set_today(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(hours_spin)));
}

static void on_clear_today(GtkWidget *widget, gpointer data) {
    set_today(0);
}

static void on_task_changed(GtkComboBox *combo_box, gpointer data) {
    refresh();
}

static void on_add_activity(GtkWidget *widget, gpointer entry) {
    const char *activity = gtk_entry_get_text(GTK_ENTRY(entry));

    // Tabs would break the log format
    if (activity[0] == '\0' || strchr(activity, '\t') != NULL) {
        return;
    }
    if (activity_index(activity) < 0) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(task_combo_box), activity);
        save_activities();
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), activity_index(activity));
    gtk_entry_set_text(GTK_ENTRY(entry), ""); // Clear the entry field
}

// Removes the activity from the list. Its logged hours stay in the log.
static void on_remove_activity(GtkWidget *widget, gpointer data) {
    int active = gtk_combo_box_get_active(GTK_COMBO_BOX(task_combo_box));

    if (active >= 0) {
        gtk_combo_box_text_remove(GTK_COMBO_BOX_TEXT(task_combo_box), active);
        save_activities();
        gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), 0);
        refresh();
    }
}

static GtkWidget *build_activity_menu(void) {
    GtkWidget *menu_button = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(menu_button), "Edit activities");

    GtkWidget *popover = gtk_popover_new(menu_button);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu_button), popover);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_container_add(GTK_CONTAINER(popover), box);

    GtkWidget *add_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "New activity");
    GtkWidget *add = gtk_button_new_with_label("Add");
    g_signal_connect(entry, "activate", G_CALLBACK(on_add_activity), entry);
    g_signal_connect(add, "clicked", G_CALLBACK(on_add_activity), entry);
    gtk_box_pack_start(GTK_BOX(add_row), entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(add_row), add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), add_row, FALSE, FALSE, 0);

    remove_button = gtk_button_new_with_label("Remove selected (history is kept)");
    g_signal_connect(remove_button, "clicked", G_CALLBACK(on_remove_activity), NULL);
    gtk_box_pack_start(GTK_BOX(box), remove_button, FALSE, FALSE, 0);

    gtk_widget_show_all(box);
    return menu_button;
}

int main(int argc, char *argv[]) {
    gtk_init(&argc, &argv);
    load_log();

    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Task Heatmap");
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 16);
    gtk_container_add(GTK_CONTAINER(window), vbox);

    // Top row: which activity
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    task_combo_box = gtk_combo_box_text_new();
    gtk_widget_set_size_request(task_combo_box, 220, -1);
    gtk_box_pack_start(GTK_BOX(top), task_combo_box, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(top), build_activity_menu(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), top, FALSE, FALSE, 0);

    // Middle: the past year
    drawing_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(drawing_area, LABEL_WIDTH + WEEKS * STEP, LABEL_HEIGHT + 7 * STEP);
    gtk_widget_set_halign(drawing_area, GTK_ALIGN_CENTER);
    gtk_widget_set_has_tooltip(drawing_area, TRUE);
    g_signal_connect(drawing_area, "draw", G_CALLBACK(on_draw), NULL);
    g_signal_connect(drawing_area, "query-tooltip", G_CALLBACK(on_tooltip), NULL);
    gtk_box_pack_start(GTK_BOX(vbox), drawing_area, FALSE, FALSE, 0);

    stats_label = gtk_label_new("");
    gtk_widget_set_halign(stats_label, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(vbox), stats_label, FALSE, FALSE, 0);

    // Bottom row: today's hours
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    hours_spin = gtk_spin_button_new_with_range(1, 24, 1);
    log_button = gtk_button_new_with_label("Log today");
    clear_button = gtk_button_new_with_label("Clear today");
    g_signal_connect(hours_spin, "activate", G_CALLBACK(on_log_hours), NULL);
    g_signal_connect(log_button, "clicked", G_CALLBACK(on_log_hours), NULL);
    g_signal_connect(clear_button, "clicked", G_CALLBACK(on_clear_today), NULL);
    gtk_box_pack_start(GTK_BOX(bottom), gtk_label_new("Hours"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), hours_spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), log_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), clear_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), bottom, FALSE, FALSE, 0);

    // Fill the dropdown only once every widget it updates exists
    g_signal_connect(task_combo_box, "changed", G_CALLBACK(on_task_changed), NULL);
    load_activities();
    refresh();

    gtk_widget_show_all(window);
    gtk_main();

    return 0;
}
