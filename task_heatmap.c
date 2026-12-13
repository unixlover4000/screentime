#include <gtk/gtk.h>
#include <string.h>
#include <stdlib.h>
#include <glib.h> // For g_get_home_dir

#define DAYS_IN_YEAR 365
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
static GtkWidget *entry;
static GtkWidget *settings_vbox;
static GtkWidget *entry_add_activity;
static GtkWidget *button_add_activity;
static GtkWidget *button_remove_activity;
static GtkWidget *advanced_checkbox;

// Function Declarations
void update_stats_label();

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

void calculate_stats(int *total_hours, double *avg_hours_per_day, double *avg_hours_per_week, double *avg_hours_per_month, double *percent_studied) {
    char *activity = selected_activity();

    *total_hours = 0;
    int days_with_hours = 0;

    for (int i = 0; i < DAYS_IN_YEAR; i++) {
        int hours = hours_days_ago(activity, i);
        if (hours > 0) {
            *total_hours += hours;
            days_with_hours++;
        }
    }
    g_free(activity);

    *avg_hours_per_day = (double)(*total_hours) / DAYS_IN_YEAR;
    *avg_hours_per_week = *avg_hours_per_day * 7;
    *avg_hours_per_month = *avg_hours_per_day * 30;
    *percent_studied = (double)days_with_hours / DAYS_IN_YEAR * 100;
}

void update_stats_label() {
    int total_hours;
    double avg_hours_per_day, avg_hours_per_week, avg_hours_per_month, percent_studied;

    calculate_stats(&total_hours, &avg_hours_per_day, &avg_hours_per_week, &avg_hours_per_month, &percent_studied);

    char stats_text[256];
    snprintf(stats_text, sizeof(stats_text),
             "You spent %.2f%% of the year on this task.\n"
             "Total hours this year: %d hrs\n"
             "Avg hours per day: %.2f hrs\n"
             "Avg hours per week: %.2f hrs\n"
             "Avg hours per month: %.2f hrs",
             percent_studied, total_hours, avg_hours_per_day, avg_hours_per_week, avg_hours_per_month);

    gtk_label_set_text(GTK_LABEL(stats_label), stats_text);
}

gboolean on_draw(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
    int square_size = 20;
    int padding = 2;
    char *activity = selected_activity();

    for (int i = 0; i < DAYS_IN_YEAR; i++) {
        int hours = hours_days_ago(activity, DAYS_IN_YEAR - 1 - i); // Today is the last square
        int x = (i % 30) * (square_size + padding); // 30 days per row
        int y = (i / 30) * (square_size + padding);

        if (hours <= 0) {
            cairo_set_source_rgb(cr, 1.0, 1.0, 1.0); // White for no hours
        } else {
            double intensity = (hours > 8) ? 1.0 : (double)hours / 8.0;
            cairo_set_source_rgb(cr, 0.0, intensity, 0.0); // Green based on hours
        }

        cairo_rectangle(cr, x, y, square_size, square_size);
        cairo_fill(cr);
    }
    g_free(activity);

    return FALSE;
}

static void refresh(void) {
    update_stats_label();
    gtk_widget_queue_draw(drawing_area); // Redraw the heatmap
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

void on_log_hours(GtkButton *button, gpointer entry) {
    int hours = atoi(gtk_entry_get_text(GTK_ENTRY(entry)));

    if (hours > 0 && hours <= 24) {
        set_today(hours);
    }
}

void on_reset_hours(GtkButton *button, gpointer data) {
    set_today(0);
}

void on_task_changed(GtkComboBox *combo_box, gpointer data) {
    refresh();
}

void on_add_activity(GtkButton *button, gpointer entry) {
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
void on_remove_activity(GtkButton *button, gpointer entry) {
    int active = gtk_combo_box_get_active(GTK_COMBO_BOX(task_combo_box));

    if (active >= 0) {
        gtk_combo_box_text_remove(GTK_COMBO_BOX_TEXT(task_combo_box), active);
        save_activities();
        gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), 0);
        refresh();
    }
}

void on_advanced_checkbox_toggled(GtkToggleButton *toggle_button, gpointer data) {
    gboolean active = gtk_toggle_button_get_active(toggle_button);
    gtk_widget_set_visible(settings_vbox, active);
    gtk_widget_set_visible(button_add_activity, active);
    gtk_widget_set_visible(entry_add_activity, active);
    gtk_widget_set_visible(button_remove_activity, active);
}

int main(int argc, char *argv[]) {
    GtkWidget *window;
    GtkWidget *vbox;
    GtkWidget *hbox;
    GtkWidget *scrolled_window;
    GtkWidget *button_log_hours;
    GtkWidget *button_reset_hours;
    GtkWidget *label_task;
    GtkWidget *box;

    gtk_init(&argc, &argv);

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Task Heatmap");
    gtk_window_set_default_size(GTK_WINDOW(window), 800, 600);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_container_add(GTK_CONTAINER(window), vbox);

    stats_label = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(vbox), stats_label, FALSE, FALSE, 0);

    drawing_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(drawing_area, 800, 400);
    gtk_box_pack_start(GTK_BOX(vbox), drawing_area, TRUE, TRUE, 0);
    g_signal_connect(drawing_area, "draw", G_CALLBACK(on_draw), NULL);

    hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    label_task = gtk_label_new("Task:");
    gtk_box_pack_start(GTK_BOX(hbox), label_task, FALSE, FALSE, 0);

    task_combo_box = gtk_combo_box_text_new();
    gtk_box_pack_start(GTK_BOX(hbox), task_combo_box, TRUE, TRUE, 0);
    g_signal_connect(task_combo_box, "changed", G_CALLBACK(on_task_changed), NULL);

    button_log_hours = gtk_button_new_with_label("Log Hours");
    gtk_box_pack_start(GTK_BOX(hbox), button_log_hours, FALSE, FALSE, 0);

    entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(hbox), entry, TRUE, TRUE, 0);

    g_signal_connect(button_log_hours, "clicked", G_CALLBACK(on_log_hours), entry);

    button_reset_hours = gtk_button_new_with_label("Reset Hours");
    gtk_box_pack_start(GTK_BOX(hbox), button_reset_hours, FALSE, FALSE, 0);
    g_signal_connect(button_reset_hours, "clicked", G_CALLBACK(on_reset_hours), NULL);

    box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(vbox), box, FALSE, FALSE, 0);

    advanced_checkbox = gtk_check_button_new_with_label("Show Advanced Settings");
    gtk_box_pack_start(GTK_BOX(box), advanced_checkbox, FALSE, FALSE, 0);
    g_signal_connect(advanced_checkbox, "toggled", G_CALLBACK(on_advanced_checkbox_toggled), NULL);

    settings_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(vbox), settings_vbox, FALSE, FALSE, 0);

    entry_add_activity = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(settings_vbox), entry_add_activity, FALSE, FALSE, 0);

    button_add_activity = gtk_button_new_with_label("Add Activity");
    gtk_box_pack_start(GTK_BOX(settings_vbox), button_add_activity, FALSE, FALSE, 0);
    g_signal_connect(button_add_activity, "clicked", G_CALLBACK(on_add_activity), entry_add_activity);

    button_remove_activity = gtk_button_new_with_label("Remove Activity");
    gtk_box_pack_start(GTK_BOX(settings_vbox), button_remove_activity, FALSE, FALSE, 0);
    g_signal_connect(button_remove_activity, "clicked", G_CALLBACK(on_remove_activity), NULL);

    gtk_widget_set_visible(settings_vbox, FALSE);
    gtk_widget_set_visible(button_add_activity, FALSE);
    gtk_widget_set_visible(entry_add_activity, FALSE);
    gtk_widget_set_visible(button_remove_activity, FALSE);

    load_log();
    load_activities();
    update_stats_label();

    gtk_widget_show_all(window);
    gtk_main();

    return 0;
}

