#include <gtk/gtk.h>
#include <glib-unix.h>
#include <signal.h>
#include <string.h>
#include "category.h"
#include "store.h"
#include "tracker.h"

#define WEEKS 53
#define TICK_SECONDS 5   // how often the focused window is checked
#define SAVE_EVERY 12    // ticks between saves
#define CHART_HEIGHT 150
#define AXIS_WIDTH 44    // room for the chart's time labels
#define LABEL_HEIGHT 20

// The Day and Week tabs are the same view over a different number of days
typedef struct {
    int days;       // 1 or 7
    int back;       // how many days or weeks before the current one
    GtkWidget *title, *total, *chart, *legend, *list, *next;
    char *shown;    // apps in the list, in order, to tell when to rebuild it
} View;

typedef struct {
    char *app;
    int seconds;
} AppTime;

static GtkWidget *window;
static GtkWidget *status_label;
static GtkWidget *year_area;
static GtkWidget *year_label;
static GtkWidget *year_filter;
static GtkWidget *ignored_box;
static View views[2] = {{.days = 1}, {.days = 7}};

static gboolean paused;
static gboolean unsaved;
static gint64 last_tick;

static void refresh_all(void);

// "2 h 5 min", "45 min"
static char *duration(int seconds) {
    int minutes = seconds / 60;
    if (seconds > 0 && minutes == 0) {
        return g_strdup("under 1 min");
    }
    if (minutes < 60) {
        return g_strdup_printf("%d min", minutes);
    }
    if (minutes % 60 == 0) {
        return g_strdup_printf("%d h", minutes / 60);
    }
    return g_strdup_printf("%d h %d min", minutes / 60, minutes % 60);
}

// Midnight today, moved by a number of days
static GDateTime *day_from_today(int offset) {
    GDateTime *now = g_date_time_new_now_local();
    GDateTime *noon = g_date_time_new_local(g_date_time_get_year(now), g_date_time_get_month(now),
                                            g_date_time_get_day_of_month(now), 12, 0, 0);
    GDateTime *day = g_date_time_add_days(noon, offset);
    g_date_time_unref(noon);
    g_date_time_unref(now);
    return day;
}

// Position of today in its week, 0 to 6
static int weekday_index(void) {
    GDateTime *today = day_from_today(0);
    int weekday = g_date_time_get_day_of_week(today); // 1 is Monday
    g_date_time_unref(today);
    return options.sunday_first ? weekday % 7 : weekday - 1;
}

// Days from today to the first day the view shows
static int view_start(const View *v) {
    return v->days == 1 ? -v->back : -weekday_index() - 7 * v->back;
}

// Date of each day in the view
static void view_dates(const View *v, char dates[7][11]) {
    for (int i = 0; i < v->days; i++) {
        GDateTime *day = day_from_today(view_start(v) + i);
        char *text = g_date_time_format(day, "%Y-%m-%d");
        g_strlcpy(dates[i], text, 11);
        g_free(text);
        g_date_time_unref(day);
    }
}

static int view_column(const View *v, char dates[7][11], const Use *u) {
    for (int i = 0; i < v->days; i++) {
        if (strcmp(dates[i], u->date) == 0) return i;
    }
    return -1;
}

// Seconds per bar (hours of a day, or days of a week) and category
static void view_bars(const View *v, int bars[24][CATEGORY_COUNT]) {
    char dates[7][11];
    view_dates(v, dates);
    memset(bars, 0, sizeof(int) * 24 * CATEGORY_COUNT);
    for (guint i = 0; i < uses->len; i++) {
        const Use *u = g_ptr_array_index(uses, i);
        int column = view_column(v, dates, u);
        if (column >= 0 && !store_ignored(u->app)) {
            bars[v->days == 1 ? u->hour : column][category_of(u->app)] += u->seconds;
        }
    }
}

static int compare_times(gconstpointer a, gconstpointer b) {
    const AppTime *x = *(AppTime *const *)a, *y = *(AppTime *const *)b;
    return x->seconds != y->seconds ? y->seconds - x->seconds : strcmp(x->app, y->app);
}

// Apps used in the view, most used first
static GPtrArray *view_apps(const View *v) {
    char dates[7][11];
    view_dates(v, dates);
    GPtrArray *apps = g_ptr_array_new_with_free_func(g_free);
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    for (guint i = 0; i < uses->len; i++) {
        const Use *u = g_ptr_array_index(uses, i);
        if (view_column(v, dates, u) < 0 || store_ignored(u->app)) continue;
        AppTime *t = g_hash_table_lookup(seen, u->app);
        if (t == NULL) {
            t = g_new0(AppTime, 1);
            t->app = u->app;
            g_ptr_array_add(apps, t);
            g_hash_table_insert(seen, u->app, t);
        }
        t->seconds += u->seconds;
    }
    g_hash_table_destroy(seen);
    g_ptr_array_sort(apps, compare_times);
    return apps;
}

static GdkRGBA text_colour(GtkWidget *widget) {
    GdkRGBA colour;
    GtkStyleContext *style = gtk_widget_get_style_context(widget);
    gtk_style_context_get_color(style, gtk_style_context_get_state(style), &colour);
    return colour;
}

static void draw_text(GtkWidget *widget, cairo_t *cr, double x, double y, const char *text) {
    PangoLayout *layout = gtk_widget_create_pango_layout(widget, NULL);
    char *markup = g_markup_printf_escaped("<span size='small'>%s</span>", text);
    pango_layout_set_markup(layout, markup, -1);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_free(markup);
    g_object_unref(layout);
}

// Top of the chart's scale: an hour for the hourly view, else a round number of hours
static int chart_scale(const View *v, int bars[24][CATEGORY_COUNT]) {
    if (v->days == 1) return 3600;
    int most = 0;
    for (int i = 0; i < 7; i++) {
        int sum = 0;
        for (int c = 0; c < CATEGORY_COUNT; c++) sum += bars[i][c];
        most = MAX(most, sum);
    }
    return MAX(1, (most + 2 * 3600 - 1) / (2 * 3600)) * 2 * 3600;
}

static gboolean on_chart_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    View *v = data;
    int bars[24][CATEGORY_COUNT];
    view_bars(v, bars);
    int count = v->days == 1 ? 24 : 7;
    int scale = chart_scale(v, bars);
    int width = gtk_widget_get_allocated_width(widget) - AXIS_WIDTH;
    double slot = (double)width / count;
    double bar = slot * 0.65;
    GdkRGBA fg = text_colour(widget);

    for (int i = 0; i <= 2; i++) { // gridlines at zero, half and full
        double y = 8 + CHART_HEIGHT - i * CHART_HEIGHT / 2.0;
        cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.12);
        cairo_rectangle(cr, 0, (int)y, width, 1);
        cairo_fill(cr);
        if (i > 0) {
            int seconds = scale * i / 2;
            char *label = v->days == 1 ? g_strdup_printf("%dm", seconds / 60)
                                       : g_strdup_printf("%dh", seconds / 3600);
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.6);
            draw_text(widget, cr, width + 8, y - 8, label);
            g_free(label);
        }
    }

    for (int i = 0; i < count; i++) {
        double x = i * slot + (slot - bar) / 2;
        double y = 8 + CHART_HEIGHT;
        for (int c = 0; c < CATEGORY_COUNT; c++) {
            if (bars[i][c] == 0) continue;
            double h = MIN((double)bars[i][c] / scale * CHART_HEIGHT, y - 8);
            GdkRGBA colour;
            gdk_rgba_parse(&colour, CATEGORIES[c].colour);
            gdk_cairo_set_source_rgba(cr, &colour);
            cairo_rectangle(cr, x, y - h, bar, h);
            cairo_fill(cr);
            y -= h;
        }

        if (v->days == 7 || i % 6 == 0) {
            char *label;
            if (v->days == 7) {
                GDateTime *day = day_from_today(view_start(v) + i);
                label = g_date_time_format(day, "%a");
                g_date_time_unref(day);
            } else {
                label = g_strdup_printf("%02d:00", i);
            }
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.6);
            draw_text(widget, cr, v->days == 7 ? x : i * slot, CHART_HEIGHT + 12, label);
            g_free(label);
        }
    }
    return FALSE;
}

static gboolean on_chart_tooltip(GtkWidget *widget, int x, int y, gboolean keyboard,
                                 GtkTooltip *tooltip, gpointer data) {
    View *v = data;
    int count = v->days == 1 ? 24 : 7;
    int width = gtk_widget_get_allocated_width(widget) - AXIS_WIDTH;
    if (keyboard || x >= width) return FALSE;
    int i = x * count / width;

    int bars[24][CATEGORY_COUNT];
    view_bars(v, bars);
    GString *text = g_string_new(NULL);
    for (int c = 0; c < CATEGORY_COUNT; c++) {
        if (bars[i][c] == 0) continue;
        char *time = duration(bars[i][c]);
        g_string_append_printf(text, "%s%s: %s", text->len ? "\n" : "", CATEGORIES[c].name, time);
        g_free(time);
    }
    gboolean any = text->len > 0;
    if (any) {
        gtk_tooltip_set_text(tooltip, text->str);
        GdkRectangle area = {i * width / count, 0, width / count, CHART_HEIGHT + 8};
        gtk_tooltip_set_tip_area(tooltip, &area);
    }
    g_string_free(text, TRUE);
    return any;
}

static void on_category_picked(GtkMenuItem *item, gpointer app) {
    store_set_override(app, gtk_menu_item_get_label(item));
    refresh_all();
}

// A button showing the app's category; its menu changes it
static GtkWidget *category_button(const char *app) {
    GtkWidget *button = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(button), CATEGORIES[category_of(app)].name);
    gtk_widget_set_size_request(button, 130, -1);

    GtkWidget *menu = gtk_menu_new();
    for (int c = 0; c < CATEGORY_COUNT; c++) {
        GtkWidget *item = gtk_menu_item_new_with_label(CATEGORIES[c].name);
        g_signal_connect_data(item, "activate", G_CALLBACK(on_category_picked), g_strdup(app),
                              (GClosureNotify)(void (*)(void))g_free, 0);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(button), menu);
    return button;
}

static void rebuild_ignored(void);

static void on_remove_app(GtkMenuItem *item, gpointer app) {
    char *name = category_app_name(app);
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Remove all time for %s?", name);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),
        "This deletes its whole history and can't be undone.");
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Cancel", GTK_RESPONSE_CANCEL,
                           "Remove", GTK_RESPONSE_ACCEPT, NULL);
    g_free(name);

    // Refreshing the list frees the menu's copy of the name, so keep one
    char *key = g_strdup(app);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        store_remove(key);
        refresh_all();
    }
    gtk_widget_destroy(dialog);
    g_free(key);
}

static void on_ignore_app(GtkMenuItem *item, gpointer app) {
    char *key = g_strdup(app);
    store_set_ignored(key, TRUE);
    rebuild_ignored();
    refresh_all();
    g_free(key);
}

static void add_app_action(GtkWidget *menu, const char *text, GCallback action, const char *app) {
    GtkWidget *item = gtk_menu_item_new_with_label(text);
    g_signal_connect_data(item, "activate", action, g_strdup(app),
                          (GClosureNotify)(void (*)(void))g_free, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

static GtkWidget *actions_button(const char *app) {
    GtkWidget *button = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(button), "⋮"); // text, so no icon theme is needed
    GtkWidget *menu = gtk_menu_new();
    add_app_action(menu, "Remove", G_CALLBACK(on_remove_app), app);
    add_app_action(menu, "Don't track", G_CALLBACK(on_ignore_app), app);
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(button), menu);
    return button;
}

static GtkWidget *app_row(const AppTime *t, int most) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(row), 6);

    GIcon *icon = category_app_icon(t->app);
    GtkWidget *image = icon ? gtk_image_new_from_gicon(icon, GTK_ICON_SIZE_DND)
                            : gtk_image_new_from_icon_name("application-x-executable", GTK_ICON_SIZE_DND);
    gtk_image_set_pixel_size(GTK_IMAGE(image), 32);
    gtk_box_pack_start(GTK_BOX(row), image, FALSE, FALSE, 0);

    GtkWidget *middle = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    char *name = category_app_name(t->app);
    GtkWidget *label = gtk_label_new(name);
    g_free(name);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    GtkWidget *share = gtk_progress_bar_new();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(share), most ? (double)t->seconds / most : 0);
    gtk_box_pack_start(GTK_BOX(middle), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(middle), share, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), middle, TRUE, TRUE, 0);

    char *time = duration(t->seconds);
    GtkWidget *spent = gtk_label_new(time);
    g_free(time);
    gtk_label_set_width_chars(GTK_LABEL(spent), 11);
    gtk_label_set_xalign(GTK_LABEL(spent), 1);
    gtk_box_pack_start(GTK_BOX(row), spent, FALSE, FALSE, 0);
    GtkWidget *button = category_button(t->app);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(row), button, FALSE, FALSE, 0);

    GtkWidget *actions = actions_button(t->app);
    gtk_widget_set_valign(actions, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(row), actions, FALSE, FALSE, 0);

    g_object_set_data(G_OBJECT(row), "share", share);
    g_object_set_data(G_OBJECT(row), "spent", spent);
    g_object_set_data(G_OBJECT(row), "button", button);
    return row;
}

// Rebuilds the list only if its apps or their order changed, so menus stay open
static void update_list(View *v) {
    GPtrArray *apps = view_apps(v);
    int most = apps->len ? ((AppTime *)g_ptr_array_index(apps, 0))->seconds : 0;

    GString *order = g_string_new(NULL);
    for (guint i = 0; i < apps->len; i++) {
        const AppTime *t = g_ptr_array_index(apps, i);
        g_string_append_printf(order, "%s=%d\n", t->app, category_of(t->app));
    }

    GList *rows = gtk_container_get_children(GTK_CONTAINER(v->list));
    if (g_strcmp0(order->str, v->shown) != 0) {
        g_list_free_full(g_list_copy(rows), (GDestroyNotify)gtk_widget_destroy);
        for (guint i = 0; i < apps->len; i++) {
            gtk_list_box_insert(GTK_LIST_BOX(v->list), app_row(g_ptr_array_index(apps, i), most), -1);
        }
        gtk_widget_show_all(v->list);
        g_free(v->shown);
        v->shown = g_strdup(order->str);
    } else {
        guint i = 0;
        for (GList *l = rows; l != NULL && i < apps->len; l = l->next, i++) {
            GObject *row = G_OBJECT(gtk_bin_get_child(GTK_BIN(l->data)));
            const AppTime *t = g_ptr_array_index(apps, i);
            char *time = duration(t->seconds);
            gtk_label_set_text(GTK_LABEL(g_object_get_data(row, "spent")), time);
            g_free(time);
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(g_object_get_data(row, "share")),
                                          most ? (double)t->seconds / most : 0);
        }
    }
    g_list_free(rows);
    g_string_free(order, TRUE);
    g_ptr_array_unref(apps);
}

static void update_view(View *v) {
    int bars[24][CATEGORY_COUNT];
    view_bars(v, bars);

    int total = 0, by_category[CATEGORY_COUNT] = {0};
    for (int i = 0; i < 24; i++) {
        for (int c = 0; c < CATEGORY_COUNT; c++) {
            by_category[c] += bars[i][c];
            total += bars[i][c];
        }
    }

    GDateTime *first = day_from_today(view_start(v));
    char *date = g_date_time_format(first, "%a %-d %b");
    char *title = v->days == 1
        ? (v->back == 0 ? g_strdup_printf("Today, %s", date) : g_strdup(date))
        : (v->back == 0 ? g_strdup("This week") : g_strdup_printf("Week of %s", date));
    gtk_label_set_text(GTK_LABEL(v->title), title);
    g_free(title);
    g_free(date);
    g_date_time_unref(first);

    char *time = duration(total);
    char *big = g_markup_printf_escaped("<span size='xx-large' weight='bold'>%s</span>", time);
    gtk_label_set_markup(GTK_LABEL(v->total), big);
    g_free(big);
    g_free(time);

    GString *legend = g_string_new(NULL);
    for (int c = 0; c < CATEGORY_COUNT; c++) {
        if (by_category[c] == 0) continue;
        char *each = duration(by_category[c]);
        g_strdelimit(each, " ", '\x1f');
        char **words = g_strsplit(each, "\x1f", -1);
        g_free(each);
        each = g_strjoinv("\u00a0", words);
        g_strfreev(words);
        g_string_append_printf(legend, "%s<span foreground='%s'>■</span>\u00a0%s\u00a0\u00a0<b>%s</b>",
                               legend->len ? "      " : "", CATEGORIES[c].colour,
                               CATEGORIES[c].name, each);
        g_free(each);
    }
    gtk_label_set_markup(GTK_LABEL(v->legend), legend->str);
    g_string_free(legend, TRUE);

    gtk_widget_set_sensitive(v->next, v->back > 0);
    gtk_widget_queue_draw(v->chart);
    update_list(v);
}

// ---- Year heatmap ----

static int year_days(void) {
    return (WEEKS - 1) * 7 + weekday_index() + 1;
}

// Seconds for each date, for the category picked above the heatmap
static GHashTable *year_totals(void) {
    int wanted = gtk_combo_box_get_active(GTK_COMBO_BOX(year_filter)) - 1; // -1 is everything
    GHashTable *totals = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < uses->len; i++) {
        const Use *u = g_ptr_array_index(uses, i);
        if (store_ignored(u->app) || (wanted >= 0 && category_of(u->app) != wanted)) continue;
        int sum = GPOINTER_TO_INT(g_hash_table_lookup(totals, u->date)) + u->seconds;
        g_hash_table_insert(totals, g_strdup(u->date), GINT_TO_POINTER(sum));
    }
    return totals;
}

// Squares grow with the window
static int year_step(GtkWidget *widget) {
    return CLAMP((gtk_widget_get_allocated_width(widget) - 36) / WEEKS, 10, 30);
}

static gboolean on_year_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    static const char *LIGHT[] = {"#abdea6", "#66bd6b", "#309145", "#125e29"};
    static const char *DARK[] = {"#144d29", "#1a7538", "#33a64d", "#61d96b"};
    GdkRGBA fg = text_colour(widget);
    const char **shades = fg.red + fg.green + fg.blue > 1.5 ? DARK : LIGHT;
    int step = year_step(widget), count = year_days(), last_month = 0, last_column = -4;
    int monday = options.sunday_first ? 1 : 0;
    GHashTable *totals = year_totals();

    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.7);
    for (int i = 0; i < 3; i++) {
        static const char *NAMES[] = {"Mon", "Wed", "Fri"};
        draw_text(widget, cr, 0, LABEL_HEIGHT + (monday + 2 * i) * step + step / 2 - 9, NAMES[i]);
    }
    for (int i = 0; i < count; i++) {
        int x = 36 + (i / 7) * step, y = LABEL_HEIGHT + (i % 7) * step;
        GDateTime *day = day_from_today(i - (count - 1));
        char *date = g_date_time_format(day, "%Y-%m-%d");
        int month = g_date_time_get_month(day);
        if (i % 7 == 0) {
            if (month != last_month && i / 7 - last_column >= 3 && i / 7 < WEEKS - 1) {
                char *name = g_date_time_format(day, "%b");
                cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.7);
                draw_text(widget, cr, x, 0, name);
                g_free(name);
                last_column = i / 7;
            }
            last_month = month;
        }
        int seconds = GPOINTER_TO_INT(g_hash_table_lookup(totals, date));
        if (seconds <= 0) {
            cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.09);
        } else {
            GdkRGBA shade;
            gdk_rgba_parse(&shade, shades[MIN((seconds - 1) / 7200, 3)]);
            gdk_cairo_set_source_rgba(cr, &shade);
        }
        cairo_rectangle(cr, x, y, step - 3, step - 3);
        cairo_fill(cr);
        g_free(date);
        g_date_time_unref(day);
    }
    g_hash_table_destroy(totals);
    return FALSE;
}

static gboolean on_year_tooltip(GtkWidget *widget, int x, int y, gboolean keyboard,
                                GtkTooltip *tooltip, gpointer data) {
    int step = year_step(widget), count = year_days();
    if (keyboard || x < 36 || y < LABEL_HEIGHT) return FALSE;
    int column = (x - 36) / step, row = (y - LABEL_HEIGHT) / step;
    int i = column * 7 + row;
    if (row > 6 || i >= count) return FALSE;

    GDateTime *day = day_from_today(i - (count - 1));
    char *key = g_date_time_format(day, "%Y-%m-%d");
    char *date = g_date_time_format(day, "%a %-d %b %Y");
    GHashTable *totals = year_totals();
    int seconds = GPOINTER_TO_INT(g_hash_table_lookup(totals, key));
    char *time = duration(seconds);
    char *text = g_strdup_printf("%s: %s", date, seconds > 0 ? time : "nothing tracked");
    gtk_tooltip_set_text(tooltip, text);
    GdkRectangle area = {36 + column * step, LABEL_HEIGHT + row * step, step, step};
    gtk_tooltip_set_tip_area(tooltip, &area);

    g_free(text);
    g_free(time);
    g_free(date);
    g_free(key);
    g_hash_table_destroy(totals);
    g_date_time_unref(day);
    return TRUE;
}

static void update_year(void) {
    GHashTable *totals = year_totals();
    int sum = 0, days = 0, count = year_days();
    for (int i = 0; i < count; i++) {
        GDateTime *day = day_from_today(i - (count - 1));
        char *date = g_date_time_format(day, "%Y-%m-%d");
        int seconds = GPOINTER_TO_INT(g_hash_table_lookup(totals, date));
        sum += seconds;
        days += seconds > 0;
        g_free(date);
        g_date_time_unref(day);
    }
    g_hash_table_destroy(totals);

    char *all = duration(sum), *each = duration(days ? sum / days : 0);
    char *text = days ? g_strdup_printf("%s over %d %s (%s a day)", all, days,
                                        days == 1 ? "day" : "days", each)
                      : g_strdup("Nothing tracked yet.");
    gtk_label_set_text(GTK_LABEL(year_label), text);
    g_free(text);
    g_free(all);
    g_free(each);
    gtk_widget_set_size_request(year_area, -1, LABEL_HEIGHT + 7 * year_step(year_area));
    gtk_widget_queue_draw(year_area);
}

static void refresh_all(void) {
    update_view(&views[0]);
    update_view(&views[1]);
    update_year();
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

static void flush_usage(void) {
    if (unsaved) {
        store_save_usage();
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
    if (!options.tracking) {
        set_status("Tracking is off.");
    } else if (paused) {
        set_status("Paused while you're away.");
    } else if (!tracker_focused(&app, &title)) {
        set_status("Can't reach Hyprland, so nothing is being tracked.");
    } else if (tracker_locked()) {
        set_status("Screen is locked.");
    } else if (*app == '\0') {
        set_status("Nothing focused.");
    } else {
        char *key = category_key(app, title);
        char *name = category_app_name(key);
        gboolean skip = store_ignored(key);
        if (elapsed > 0 && !skip) {
            GDateTime *time = g_date_time_new_now_local();
            char *date = g_date_time_format(time, "%Y-%m-%d");
            store_add(date, g_date_time_get_hour(time), key, elapsed);
            g_free(date);
            g_date_time_unref(time);
            unsaved = TRUE;
        }
        if (skip) {
            set_status("Not tracking %s.", name);
        } else {
            set_status("Tracking %s · %s", name, CATEGORIES[category_of(key)].name);
        }
        g_free(name);
        g_free(key);
    }
    g_free(app);
    g_free(title);

    if (++ticks % SAVE_EVERY == 0) {
        flush_usage();
    }
    if (gtk_widget_get_visible(window)) {
        refresh_all();
    }
    return G_SOURCE_CONTINUE;
}

// ---- Layout ----

static void on_step(GtkWidget *button, gpointer data) {
    View *v = data;
    v->back += GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "step"));
    v->back = MAX(v->back, 0);
    update_view(v);
}

static GtkWidget *page_box(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    return box;
}

static GtkWidget *left_label(void) {
    GtkWidget *label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    return label;
}

static GtkWidget *arrow(View *v, const char *icon, int step) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
    g_object_set_data(G_OBJECT(button), "step", GINT_TO_POINTER(step));
    g_signal_connect(button, "clicked", G_CALLBACK(on_step), v);
    return button;
}

static GtkWidget *build_view_page(View *v) {
    GtkWidget *page = page_box();

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    v->title = left_label();
    gtk_box_pack_start(GTK_BOX(top), v->title, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(top), arrow(v, "go-previous-symbolic", 1), FALSE, FALSE, 0);
    v->next = arrow(v, "go-next-symbolic", -1);
    gtk_box_pack_start(GTK_BOX(top), v->next, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), top, FALSE, FALSE, 0);

    v->total = left_label();
    gtk_box_pack_start(GTK_BOX(page), v->total, FALSE, FALSE, 0);

    v->chart = gtk_drawing_area_new();
    gtk_widget_set_size_request(v->chart, 500, CHART_HEIGHT + 32);
    gtk_widget_set_has_tooltip(v->chart, TRUE);
    g_signal_connect(v->chart, "draw", G_CALLBACK(on_chart_draw), v);
    g_signal_connect(v->chart, "query-tooltip", G_CALLBACK(on_chart_tooltip), v);
    gtk_box_pack_start(GTK_BOX(page), v->chart, FALSE, FALSE, 0);

    v->legend = left_label();
    gtk_label_set_line_wrap(GTK_LABEL(v->legend), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(v->legend), 60);
    gtk_box_pack_start(GTK_BOX(page), v->legend, FALSE, FALSE, 0);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 180);
    v->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(v->list), GTK_SELECTION_NONE);
    GtkWidget *empty = gtk_label_new("Nothing tracked.");
    gtk_widget_show(empty);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(v->list), empty);
    gtk_container_add(GTK_CONTAINER(scroll), v->list);
    gtk_box_pack_start(GTK_BOX(page), scroll, TRUE, TRUE, 0);
    return page;
}

static void on_filter_changed(GtkComboBox *combo, gpointer data) {
    update_year();
}

static void on_year_resized(GtkWidget *widget, GdkRectangle *area, gpointer data) {
    gtk_widget_set_size_request(widget, -1, LABEL_HEIGHT + 7 * year_step(widget));
}

static GtkWidget *build_year_page(void) {
    GtkWidget *page = page_box();
    year_filter = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(year_filter), "All screen time");
    for (int c = 0; c < CATEGORY_COUNT; c++) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(year_filter), CATEGORIES[c].name);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(year_filter), 0);
    gtk_widget_set_halign(year_filter, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(page), year_filter, FALSE, FALSE, 0);

    year_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(year_area, -1, LABEL_HEIGHT + 7 * 10);
    gtk_widget_set_has_tooltip(year_area, TRUE);
    g_signal_connect(year_area, "draw", G_CALLBACK(on_year_draw), NULL);
    g_signal_connect(year_area, "query-tooltip", G_CALLBACK(on_year_tooltip), NULL);
    g_signal_connect(year_area, "size-allocate", G_CALLBACK(on_year_resized), NULL);
    gtk_box_pack_start(GTK_BOX(page), year_area, FALSE, FALSE, 0);

    year_label = left_label();
    gtk_box_pack_start(GTK_BOX(page), year_label, FALSE, FALSE, 0);
    return page;
}

static void on_option_toggled(GtkToggleButton *button, gpointer option) {
    *(gboolean *)option = gtk_toggle_button_get_active(button);
    store_save_options();
    refresh_all();
}

static GtkWidget *check(const char *text, gboolean *option) {
    GtkWidget *button = gtk_check_button_new_with_label(text);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), *option);
    g_signal_connect(button, "toggled", G_CALLBACK(on_option_toggled), option);
    return button;
}

static void on_quit_clicked(GtkWidget *widget, gpointer app) {
    g_application_quit(G_APPLICATION(app));
}

static void on_track_again(GtkWidget *button, gpointer app) {
    char *key = g_strdup(app);
    store_set_ignored(key, FALSE);
    rebuild_ignored();
    refresh_all();
    g_free(key);
}

// The list of ignored apps on the Options tab
static void rebuild_ignored(void) {
    GList *old = gtk_container_get_children(GTK_CONTAINER(ignored_box));
    g_list_free_full(old, (GDestroyNotify)gtk_widget_destroy);

    GList *apps = store_ignored_list();
    if (apps == NULL) {
        GtkWidget *none = gtk_label_new("None. Use the menu next to an app to stop tracking it.");
        gtk_label_set_xalign(GTK_LABEL(none), 0);
        gtk_box_pack_start(GTK_BOX(ignored_box), none, FALSE, FALSE, 0);
    }
    for (GList *l = apps; l != NULL; l = l->next) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        char *name = category_app_name(l->data);
        GtkWidget *label = gtk_label_new(name);
        g_free(name);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_width_chars(GTK_LABEL(label), 24);
        GtkWidget *button = gtk_button_new_with_label("Track again");
        g_signal_connect_data(button, "clicked", G_CALLBACK(on_track_again), g_strdup(l->data),
                              (GClosureNotify)(void (*)(void))g_free, 0);
        gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), button, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ignored_box), row, FALSE, FALSE, 0);
    }
    g_list_free(apps);
    gtk_widget_show_all(ignored_box);
}

static GtkWidget *build_options_page(GtkApplication *app) {
    GtkWidget *page = page_box();
    gtk_box_pack_start(GTK_BOX(page), check("Track screen time", &options.tracking), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), check("Keep tracking after the window is closed", &options.keep_running), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), check("Weeks start on Sunday", &options.sunday_first), FALSE, FALSE, 0);
    GtkWidget *heading = gtk_label_new("Not tracked");
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_box_pack_start(GTK_BOX(page), heading, FALSE, FALSE, 0);
    ignored_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_pack_start(GTK_BOX(page), ignored_box, FALSE, FALSE, 0);
    rebuild_ignored();

    GtkWidget *quit = gtk_button_new_with_label("Quit Screentime");
    gtk_widget_set_halign(quit, GTK_ALIGN_START);
    g_signal_connect(quit, "clicked", G_CALLBACK(on_quit_clicked), app);
    gtk_box_pack_end(GTK_BOX(page), quit, FALSE, FALSE, 0);
    return page;
}

static gboolean on_close(GtkWidget *widget, GdkEvent *event, gpointer data) {
    if (options.keep_running && options.tracking) {
        gtk_widget_hide(widget);
        return TRUE;
    }
    return FALSE; // destroys the window, which ends the app
}

static void build_window(GtkApplication *app) {
    store_load();
    window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(window), "Screentime");
    gtk_window_set_default_size(GTK_WINDOW(window), 760, 640);
    g_signal_connect(window, "delete-event", G_CALLBACK(on_close), NULL);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), vbox);
    status_label = left_label();
    gtk_label_set_ellipsize(GTK_LABEL(status_label), PANGO_ELLIPSIZE_END);
    g_object_set(status_label, "margin", 8, NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(status_label), "dim-label");

    GtkWidget *tabs = gtk_notebook_new();
    gtk_notebook_set_show_border(GTK_NOTEBOOK(tabs), FALSE);
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_view_page(&views[0]), gtk_label_new("Day"));
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_view_page(&views[1]), gtk_label_new("Week"));
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_year_page(), gtk_label_new("Year"));
    gtk_notebook_append_page(GTK_NOTEBOOK(tabs), build_options_page(app), gtk_label_new("Options"));
    gtk_box_pack_start(GTK_BOX(vbox), tabs, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), status_label, FALSE, FALSE, 0);
    g_signal_connect(year_filter, "changed", G_CALLBACK(on_filter_changed), NULL);

    gtk_widget_show_all(vbox);
    refresh_all();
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
            flush_usage();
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
            "Usage: screentime [--hidden | --pause | --resume | --quit]\n");
        status = 1;
    }
    g_strfreev(argv);
    return status;
}

int main(int argc, char *argv[]) {
    GtkApplication *app = gtk_application_new("io.github.unixlover4000.Screentime",
                                              G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
    g_unix_signal_add(SIGINT, on_signal, app);
    g_unix_signal_add(SIGTERM, on_signal, app);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    if (window != NULL) {
        flush_usage();
    }
    g_object_unref(app);
    return status;
}
