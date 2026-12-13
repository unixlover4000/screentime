#include <gtk/gtk.h>
#include <glib-unix.h>
#include <signal.h>
#include <string.h>
#include "store.h"
#include "tracker.h"

#define WEEKS 53
#define CELL 12
#define STEP 15          // cell plus gap
#define LABEL_WIDTH 32   // room for weekday names
#define LABEL_HEIGHT 18  // room for month names
#define TICK_SECONDS 5   // how often the focused window is checked
#define SAVE_EVERY 12    // ticks between saves while tracking

static GtkWidget *window;
static GtkWidget *stats_label;
static GtkWidget *status_label;
static GtkWidget *drawing_area;
static GtkWidget *task_combo_box;
static GtkWidget *hours_spin;
static GtkWidget *log_button;
static GtkWidget *clear_button;
static GtkWidget *remove_button;
static GtkWidget *rule_app_combo;
static GtkWidget *rule_title_entry;
static GtkWidget *rule_activity_combo;
static GtkWidget *rule_add_button;
static GtkWidget *rule_list;

static gboolean paused;
static gboolean unsaved;
static gint64 last_tick;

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
    store_write_activities(text->str);
    g_string_free(text, TRUE);
}

static void load_activities(void) {
    char **lines = store_read_activities();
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

static int seconds_days_ago(const char *activity, int days_ago) {
    if (activity == NULL) {
        return 0;
    }
    char date[11];
    format_date(date, sizeof(date), days_ago);
    return store_seconds(date, activity);
}

// "2 h 5 min", "45 min"
static char *duration(int seconds) {
    int minutes = seconds / 60;
    if (minutes < 60) {
        return g_strdup_printf("%d min", minutes);
    }
    if (minutes % 60 == 0) {
        return g_strdup_printf("%d h", minutes / 60);
    }
    return g_strdup_printf("%d h %d min", minutes / 60, minutes % 60);
}

// The grid is made of whole weeks, ending with the current one
static int days_shown(void) {
    GDateTime *now = g_date_time_new_now_local();
    int weekday = g_date_time_get_day_of_week(now); // 1 is Monday, 7 Sunday
    g_date_time_unref(now);
    if (options.sunday_first) {
        weekday = weekday % 7 + 1;
    }
    return (WEEKS - 1) * 7 + weekday;
}

static void update_stats_label(const char *activity) {
    int total = 0, days = 0;

    for (int i = 0; i < days_shown(); i++) {
        int seconds = seconds_days_ago(activity, i);
        if (seconds > 0) {
            total += seconds;
            days++;
        }
    }

    char *text;
    if (activity == NULL) {
        text = g_strdup("Add an activity to start logging.");
    } else if (days == 0) {
        text = g_strdup("Nothing logged yet.");
    } else {
        char *all = duration(total);
        char *each = duration(total / days);
        char *today = duration(seconds_days_ago(activity, 0));
        text = g_strdup_printf("Today: %s · %s over %d %s (%s a day)",
                               today, all, days, days == 1 ? "day" : "days", each);
        g_free(all);
        g_free(each);
        g_free(today);
    }
    gtk_label_set_text(GTK_LABEL(stats_label), text);
    g_free(text);
}

// Shades from the least time to the most, per colour, for light and dark themes
static const char *COLOUR_NAMES[] = {"Green", "Blue", "Purple", "Orange"};
static const char *LIGHT_SHADES[][4] = {
    {"#abdea6", "#66bd6b", "#309145", "#125e29"},
    {"#b3d4f5", "#6aaae6", "#2f78c4", "#154c87"},
    {"#d9c5ef", "#b08bdb", "#8255bd", "#542e86"},
    {"#fdd0a2", "#fd9f4b", "#e06a10", "#9a4305"}};
static const char *DARK_SHADES[][4] = {
    {"#144d29", "#1a7538", "#33a64d", "#61d96b"},
    {"#12395f", "#1a5a96", "#2f81d0", "#6cb6ff"},
    {"#3b2460", "#5a3791", "#8457c9", "#bd93f9"},
    {"#5c2c05", "#8f4708", "#d26a0f", "#ffa04d"}};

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
    const char **shades = dark ? DARK_SHADES[options.colour] : LIGHT_SHADES[options.colour];

    char *activity = selected_activity();
    int count = days_shown();
    GDateTime *now = g_date_time_new_now_local();
    int last_month = 0, last_label_column = -3;

    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.7);
    int monday = options.sunday_first ? 1 : 0; // row Monday is on
    draw_text(widget, cr, 0, LABEL_HEIGHT + monday * STEP - 2, "Mon");
    draw_text(widget, cr, 0, LABEL_HEIGHT + (monday + 2) * STEP - 2, "Wed");
    draw_text(widget, cr, 0, LABEL_HEIGHT + (monday + 4) * STEP - 2, "Fri");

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

        int seconds = seconds_days_ago(activity, days_ago);
        if (seconds <= 0) {
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.09);
        } else {
            int hour = (seconds - 1) / 3600; // shade changes every two hours
            GdkRGBA shade;
            gdk_rgba_parse(&shade, shades[MIN(hour / 2, 3)]);
            gdk_cairo_set_source_rgba(cr, &shade);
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
    int seconds = seconds_days_ago(activity, count - 1 - i);
    char *time = duration(seconds);
    char *text = g_strdup_printf("%s: %s", date, seconds > 0 ? time : "nothing logged");
    g_free(time);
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

// Brings the figures and grid up to date without touching what's being typed
static void refresh_figures(void) {
    char *activity = selected_activity();
    update_stats_label(activity);
    gtk_widget_set_sensitive(clear_button, seconds_days_ago(activity, 0) > 0);
    gtk_widget_queue_draw(drawing_area);
    g_free(activity);
}

// Brings everything on screen in line with the selected activity
static void refresh(void) {
    char *activity = selected_activity();
    gtk_widget_set_sensitive(hours_spin, activity != NULL);
    gtk_widget_set_sensitive(log_button, activity != NULL);
    gtk_widget_set_sensitive(remove_button, activity != NULL);
    refresh_figures();
    g_free(activity);
}

// Sets today's time for the selected activity; 0 clears it
static void set_today(int seconds) {
    char *activity = selected_activity();
    if (activity != NULL) {
        char date[11];
        format_date(date, sizeof(date), 0);
        store_set_seconds(date, activity, seconds);
        store_save_log();
        g_free(activity);
        refresh();
    }
}

static void on_log_hours(GtkWidget *widget, gpointer data) {
    gtk_spin_button_update(GTK_SPIN_BUTTON(hours_spin)); // take any typed value
    char *activity = selected_activity();
    int added = (int)(gtk_spin_button_get_value(GTK_SPIN_BUTTON(hours_spin)) * 3600 + 0.5);
    set_today(seconds_days_ago(activity, 0) + added);
    g_free(activity);
}

static void on_clear_today(GtkWidget *widget, gpointer data) {
    set_today(0);
}

static void on_task_changed(GtkComboBox *combo_box, gpointer data) {
    refresh();
}

// ---- Tracking ----

static void set_status(const char *format, ...) G_GNUC_PRINTF(1, 2);
static void set_status(const char *format, ...) {
    va_list args;
    va_start(args, format);
    char *text = g_strdup_vprintf(format, args);
    va_end(args);
    gtk_label_set_text(GTK_LABEL(status_label), text);
    g_free(text);
}

static void flush_log(void) {
    if (unsaved) {
        store_save_log();
        unsaved = FALSE;
    }
}

static gboolean on_tick(gpointer data) {
    static int ticks;
    gint64 now = g_get_monotonic_time();
    int elapsed = (int)((now - last_tick + G_USEC_PER_SEC / 2) / G_USEC_PER_SEC);
    last_tick = now;
    // A long gap means the machine slept or stalled, so don't count it
    if (elapsed > 3 * TICK_SECONDS) {
        elapsed = 0;
    }

    char *app = NULL, *title = NULL;
    if (!options.auto_log) {
        set_status("Auto logging is off.");
    } else if (paused) {
        set_status("Auto logging is paused.");
    } else if (!tracker_focused(&app, &title)) {
        set_status("Can't reach Hyprland, so nothing is being tracked.");
    } else {
        const Rule *rule = tracker_match(app, title);
        if (rule != NULL && activity_index(rule->activity) >= 0) {
            char date[11];
            format_date(date, sizeof(date), 0);
            store_add_seconds(date, rule->activity, elapsed);
            unsaved = TRUE;
            set_status("Tracking %s (%s)", rule->activity, app);
        } else if (*app != '\0') {
            set_status("Not tracking: no rule for %s", app);
        } else {
            set_status("Not tracking.");
        }
    }
    g_free(app);
    g_free(title);

    if (++ticks % SAVE_EVERY == 0) {
        flush_log();
    }
    if (gtk_widget_get_visible(window)) {
        refresh_figures();
    }
    return G_SOURCE_CONTINUE;
}

// ---- Rules tab ----

static void rebuild_rules(void);

static void on_remove_rule(GtkWidget *button, gpointer rule) {
    g_ptr_array_remove(rules, rule);
    store_save_rules();
    rebuild_rules();
}

static void rebuild_rules(void) {
    GList *rows = gtk_container_get_children(GTK_CONTAINER(rule_list));
    g_list_free_full(rows, (GDestroyNotify)gtk_widget_destroy);

    for (guint i = 0; i < rules->len; i++) {
        Rule *r = g_ptr_array_index(rules, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        char *text = r->title[0] != '\0'
            ? g_strdup_printf("%s with \"%s\" in the title → %s", r->app, r->title, r->activity)
            : g_strdup_printf("%s → %s", r->app, r->activity);
        GtkWidget *label = gtk_label_new(text);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        GtkWidget *button = gtk_button_new_with_label("Remove");
        g_signal_connect(button, "clicked", G_CALLBACK(on_remove_rule), r);
        gtk_box_pack_start(GTK_BOX(row), label, TRUE, TRUE, 4);
        gtk_box_pack_end(GTK_BOX(row), button, FALSE, FALSE, 4);
        gtk_list_box_insert(GTK_LIST_BOX(rule_list), row, -1);
        g_free(text);
    }
    gtk_widget_show_all(rule_list);
}

// Offers the apps that are open now and the current activities
static void refill_rule_form(void) {
    GtkComboBoxText *apps = GTK_COMBO_BOX_TEXT(rule_app_combo);
    gtk_combo_box_text_remove_all(apps);
    GPtrArray *open = tracker_open_apps();
    for (guint i = 0; i < open->len; i++) {
        gtk_combo_box_text_append_text(apps, g_ptr_array_index(open, i));
    }
    g_ptr_array_unref(open);

    GtkComboBoxText *activities = GTK_COMBO_BOX_TEXT(rule_activity_combo);
    gtk_combo_box_text_remove_all(activities);
    char **lines = store_read_activities();
    for (int i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] != '\0') {
            gtk_combo_box_text_append_text(activities, lines[i]);
        }
    }
    g_strfreev(lines);
    gtk_combo_box_set_active(GTK_COMBO_BOX(rule_activity_combo), 0);
    gtk_widget_set_sensitive(rule_add_button,
        gtk_combo_box_get_active(GTK_COMBO_BOX(rule_activity_combo)) >= 0);
}

static void on_add_rule(GtkWidget *widget, gpointer data) {
    GtkEntry *app_entry = GTK_ENTRY(gtk_bin_get_child(GTK_BIN(rule_app_combo)));
    const char *app = gtk_entry_get_text(app_entry);
    const char *title = gtk_entry_get_text(GTK_ENTRY(rule_title_entry));
    char *activity = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(rule_activity_combo));

    if (*app != '\0' && activity != NULL && !strchr(app, '\t') && !strchr(title, '\t')) {
        // A new rule for the same app and title replaces the old one
        for (guint i = rules->len; i > 0; i--) {
            Rule *r = g_ptr_array_index(rules, i - 1);
            if (g_ascii_strcasecmp(r->app, app) == 0 && strcmp(r->title, title) == 0) {
                g_ptr_array_remove_index(rules, i - 1);
            }
        }
        store_add_rule(app, title, activity);
        store_save_rules();
        rebuild_rules();
        gtk_entry_set_text(app_entry, "");
        gtk_entry_set_text(GTK_ENTRY(rule_title_entry), "");
    }
    g_free(activity);
}

// ---- Activities ----

static void on_add_activity(GtkWidget *widget, gpointer entry) {
    const char *activity = gtk_entry_get_text(GTK_ENTRY(entry));

    // Tabs would break the log format
    if (activity[0] == '\0' || strchr(activity, '\t') != NULL) {
        return;
    }
    if (activity_index(activity) < 0) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(task_combo_box), activity);
        save_activities();
        refill_rule_form();
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), activity_index(activity));
    gtk_entry_set_text(GTK_ENTRY(entry), ""); // Clear the entry field
}

// Removes the activity and its rules. Its logged time stays in the log.
static void on_remove_activity(GtkWidget *widget, gpointer data) {
    int active = gtk_combo_box_get_active(GTK_COMBO_BOX(task_combo_box));

    if (active >= 0) {
        char *activity = selected_activity();
        for (guint i = rules->len; i > 0; i--) {
            Rule *r = g_ptr_array_index(rules, i - 1);
            if (strcmp(r->activity, activity) == 0) {
                g_ptr_array_remove_index(rules, i - 1);
            }
        }
        g_free(activity);
        store_save_rules();
        gtk_combo_box_text_remove(GTK_COMBO_BOX_TEXT(task_combo_box), active);
        save_activities();
        gtk_combo_box_set_active(GTK_COMBO_BOX(task_combo_box), 0);
        rebuild_rules();
        refill_rule_form();
        refresh();
    }
}

// ---- Options ----

static void on_option_toggled(GtkToggleButton *button, gpointer option) {
    *(gboolean *)option = gtk_toggle_button_get_active(button);
    store_save_options();
    refresh_figures();
}

static void on_colour_changed(GtkComboBox *combo, gpointer data) {
    options.colour = gtk_combo_box_get_active(combo);
    store_save_options();
    gtk_widget_queue_draw(drawing_area);
}

static void on_quit_clicked(GtkWidget *widget, gpointer app) {
    g_application_quit(G_APPLICATION(app));
}

// ---- Layout ----

static GtkWidget *page_box(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    return box;
}

static GtkWidget *hint(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 80);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), "dim-label");
    return label;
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

static GtkWidget *build_heatmap_page(void) {
    GtkWidget *page = page_box();

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    task_combo_box = gtk_combo_box_text_new();
    gtk_widget_set_size_request(task_combo_box, 220, -1);
    gtk_box_pack_start(GTK_BOX(top), task_combo_box, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(top), build_activity_menu(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), top, FALSE, FALSE, 0);

    drawing_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(drawing_area, LABEL_WIDTH + WEEKS * STEP, LABEL_HEIGHT + 7 * STEP);
    gtk_widget_set_halign(drawing_area, GTK_ALIGN_CENTER);
    gtk_widget_set_has_tooltip(drawing_area, TRUE);
    g_signal_connect(drawing_area, "draw", G_CALLBACK(on_draw), NULL);
    g_signal_connect(drawing_area, "query-tooltip", G_CALLBACK(on_tooltip), NULL);
    gtk_box_pack_start(GTK_BOX(page), drawing_area, FALSE, FALSE, 0);

    stats_label = gtk_label_new("");
    gtk_widget_set_halign(stats_label, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(page), stats_label, FALSE, FALSE, 0);

    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    hours_spin = gtk_spin_button_new_with_range(0.25, 24, 0.25);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(hours_spin), 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(hours_spin), 2);
    log_button = gtk_button_new_with_label("Add to today");
    clear_button = gtk_button_new_with_label("Clear today");
    g_signal_connect(hours_spin, "activate", G_CALLBACK(on_log_hours), NULL);
    g_signal_connect(log_button, "clicked", G_CALLBACK(on_log_hours), NULL);
    g_signal_connect(clear_button, "clicked", G_CALLBACK(on_clear_today), NULL);
    gtk_box_pack_start(GTK_BOX(bottom), gtk_label_new("Hours"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), hours_spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), log_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bottom), clear_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), bottom, FALSE, FALSE, 0);
    return page;
}

static GtkWidget *build_rules_page(void) {
    GtkWidget *page = page_box();
    gtk_box_pack_start(GTK_BOX(page), hint("While a matching window is focused, "
        "its time is logged to the activity."), FALSE, FALSE, 0);

    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    rule_app_combo = gtk_combo_box_text_new_with_entry();
    GtkWidget *app_entry = gtk_bin_get_child(GTK_BIN(rule_app_combo));
    gtk_entry_set_placeholder_text(GTK_ENTRY(app_entry), "App (window class)");
    rule_title_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(rule_title_entry), "Title contains (optional)");
    rule_activity_combo = gtk_combo_box_text_new();
    rule_add_button = gtk_button_new_with_label("Add rule");
    g_signal_connect(rule_add_button, "clicked", G_CALLBACK(on_add_rule), NULL);
    g_signal_connect(rule_title_entry, "activate", G_CALLBACK(on_add_rule), NULL);
    gtk_box_pack_start(GTK_BOX(form), rule_app_combo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(form), rule_title_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(form), rule_activity_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(form), rule_add_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), form, FALSE, FALSE, 0);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    rule_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rule_list), GTK_SELECTION_NONE);
    GtkWidget *empty = gtk_label_new("No rules yet.");
    gtk_widget_show(empty);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(rule_list), empty);
    gtk_container_add(GTK_CONTAINER(scroll), rule_list);
    gtk_box_pack_start(GTK_BOX(page), scroll, TRUE, TRUE, 0);
    return page;
}

static GtkWidget *check(const char *text, gboolean *option) {
    GtkWidget *button = gtk_check_button_new_with_label(text);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), *option);
    g_signal_connect(button, "toggled", G_CALLBACK(on_option_toggled), option);
    return button;
}

static GtkWidget *build_options_page(GtkApplication *app) {
    GtkWidget *page = page_box();
    gtk_box_pack_start(GTK_BOX(page), check("Log time automatically", &options.auto_log), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), check("Keep tracking after the window is closed", &options.keep_running), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), check("Weeks start on Sunday", &options.sunday_first), FALSE, FALSE, 0);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *colour = gtk_combo_box_text_new();
    for (guint i = 0; i < G_N_ELEMENTS(COLOUR_NAMES); i++) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(colour), COLOUR_NAMES[i]);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(colour), options.colour);
    g_signal_connect(colour, "changed", G_CALLBACK(on_colour_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Heatmap colour"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), colour, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);

    GtkWidget *quit = gtk_button_new_with_label("Quit Task Heatmap");
    gtk_widget_set_halign(quit, GTK_ALIGN_START);
    g_signal_connect(quit, "clicked", G_CALLBACK(on_quit_clicked), app);
    gtk_box_pack_end(GTK_BOX(page), quit, FALSE, FALSE, 0);
    return page;
}

static gboolean on_close(GtkWidget *widget, GdkEvent *event, gpointer data) {
    if (options.keep_running && options.auto_log) {
        gtk_widget_hide(widget);
        return TRUE;
    }
    return FALSE; // destroys the window, which ends the app
}

static void build_window(GtkApplication *app) {
    store_load();
    if (options.colour < 0 || options.colour >= (int)G_N_ELEMENTS(COLOUR_NAMES)) {
        options.colour = 0;
    }

    window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(window), "Task Heatmap");
    g_signal_connect(window, "delete-event", G_CALLBACK(on_close), NULL);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), vbox);
    GtkWidget *tabs = gtk_notebook_new();
    gtk_notebook_set_show_border(GTK_NOTEBOOK(tabs), FALSE);
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_heatmap_page(), gtk_label_new("Heatmap"));
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_rules_page(), gtk_label_new("Rules"));
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_options_page(app), gtk_label_new("Options"));
    gtk_box_pack_start(GTK_BOX(vbox), tabs, TRUE, TRUE, 0);

    status_label = hint("");
    gtk_label_set_line_wrap(GTK_LABEL(status_label), FALSE);
    gtk_label_set_ellipsize(GTK_LABEL(status_label), PANGO_ELLIPSIZE_END);
    g_object_set(status_label, "margin", 8, NULL);
    gtk_box_pack_start(GTK_BOX(vbox), status_label, FALSE, FALSE, 0);

    // Fill the dropdowns only once every widget they update exists
    g_signal_connect(task_combo_box, "changed", G_CALLBACK(on_task_changed), NULL);
    load_activities();
    rebuild_rules();
    refill_rule_form();
    refresh();

    // Refresh the list of open apps each time the Rules tab is opened
    g_signal_connect_swapped(rule_app_combo, "map", G_CALLBACK(refill_rule_form), NULL);

    gtk_widget_show_all(vbox);
    last_tick = g_get_monotonic_time();
    on_tick(NULL);
    g_timeout_add_seconds(TICK_SECONDS, on_tick, NULL);
}

static gboolean on_signal(gpointer app) {
    g_application_quit(G_APPLICATION(app));
    return G_SOURCE_CONTINUE;
}

// Runs in the one real instance; later launches forward their arguments to it
static int on_command_line(GApplication *app, GApplicationCommandLine *command, gpointer data) {
    char **argv = g_application_command_line_get_arguments(command, NULL);
    const char *option = argv[1] ? argv[1] : "";
    int status = 0;

    if (strcmp(option, "--pause") == 0 || strcmp(option, "--resume") == 0) {
        if (window != NULL) {
            paused = strcmp(option, "--pause") == 0;
            last_tick = g_get_monotonic_time(); // don't count the time away
            flush_log();
        }
    } else if (strcmp(option, "--quit") == 0) {
        g_application_quit(app);
    } else if (*option == '\0' || strcmp(option, "--hidden") == 0) {
        if (window == NULL) {
            build_window(GTK_APPLICATION(app));
        }
        if (*option == '\0') {
            gtk_window_present(GTK_WINDOW(window));
        }
    } else {
        g_application_command_line_printerr(command,
            "Usage: task-heatmap [--hidden | --pause | --resume | --quit]\n");
        status = 1;
    }
    g_strfreev(argv);
    return status;
}

int main(int argc, char *argv[]) {
    GtkApplication *app = gtk_application_new("io.github.unixlover4000.TaskHeatmap",
                                              G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
    g_unix_signal_add(SIGINT, on_signal, app);
    g_unix_signal_add(SIGTERM, on_signal, app);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    if (window != NULL) {
        flush_log();
    }
    g_object_unref(app);
    return status;
}
