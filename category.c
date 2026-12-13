#include <string.h>
#include <gio/gdesktopappinfo.h>
#include "category.h"
#include "store.h"

enum { DEVELOPMENT, BROWSING, SOCIAL, ENTERTAINMENT, GAMES,
       PRODUCTIVITY, EDUCATION, CREATIVITY, UTILITIES, OTHER };

const Category CATEGORIES[CATEGORY_COUNT] = {
    {"Development", "#3584e4"}, {"Browsing", "#2ec27e"}, {"Social", "#e66aa0"},
    {"Entertainment", "#ff7800"}, {"Games", "#e01b24"}, {"Productivity", "#9141ac"},
    {"Education", "#e5a50a"}, {"Creativity", "#00a6b4"}, {"Utilities", "#986a44"},
    {"Other", "#8a8a8a"}};

typedef struct {
    const char *match;
    const char *name;
    int category;
} Known;

// Apps whose desktop entry is missing or says too little
static const Known APPS[] = {
    {"kitty", NULL, DEVELOPMENT}, {"foot", NULL, DEVELOPMENT}, {"alacritty", NULL, DEVELOPMENT},
    {"com.mitchellh.ghostty", NULL, DEVELOPMENT}, {"org.wezfurlong.wezterm", NULL, DEVELOPMENT},
    {"code", NULL, DEVELOPMENT}, {"jetbrains-idea", NULL, DEVELOPMENT},
    {"discord", NULL, SOCIAL}, {"vesktop", NULL, SOCIAL}, {"spotify", NULL, ENTERTAINMENT},
    {"steam", NULL, GAMES}, {"com.anthropic.claude", "Claude", PRODUCTIVITY},
    {"obsidian", NULL, PRODUCTIVITY}};

// Websites recognised by the browser's window title
static const Known SITES[] = {
    {"youtube", "YouTube", ENTERTAINMENT}, {"netflix", "Netflix", ENTERTAINMENT},
    {"twitch", "Twitch", ENTERTAINMENT}, {"reddit", "Reddit", SOCIAL},
    {"instagram", "Instagram", SOCIAL}, {"whatsapp", "WhatsApp", SOCIAL},
    {"discord", "Discord", SOCIAL}, {"github", "GitHub", DEVELOPMENT},
    {"stack overflow", "Stack Overflow", DEVELOPMENT}, {"gmail", "Gmail", PRODUCTIVITY},
    {"google docs", "Google Docs", PRODUCTIVITY}, {"claude", "Claude", PRODUCTIVITY},
    {"wikipedia", "Wikipedia", EDUCATION}, {"moodle", "Moodle", EDUCATION}};

static GDesktopAppInfo *desktop_entry(const char *class) {
    static GHashTable *cache;
    if (cache == NULL) {
        cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    }
    gpointer found = NULL;
    if (g_hash_table_lookup_extended(cache, class, NULL, &found)) {
        return found;
    }

    GList *all = g_app_info_get_all();
    for (GList *l = all; l != NULL && found == NULL; l = l->next) {
        if (!G_IS_DESKTOP_APP_INFO(l->data)) {
            continue;
        }
        const char *id = g_app_info_get_id(l->data);
        const char *wm = g_desktop_app_info_get_startup_wm_class(l->data);
        char *stem = g_strndup(id ? id : "", id && g_str_has_suffix(id, ".desktop") ? strlen(id) - 8 : 0);
        const char *last = strrchr(stem, '.');
        if (g_ascii_strcasecmp(stem, class) == 0 || (wm && g_ascii_strcasecmp(wm, class) == 0) ||
            (last && g_ascii_strcasecmp(last + 1, class) == 0)) {
            found = g_object_ref(l->data);
        }
        g_free(stem);
    }
    g_list_free_full(all, g_object_unref);
    g_hash_table_insert(cache, g_strdup(class), found);
    return found;
}

static gboolean is_browser(const char *class) {
    static const char *NAMES[] = {"firefox", "chrom", "brave", "librewolf", "zen", "vivaldi", "qutebrowser"};
    char *lower = g_ascii_strdown(class, -1);
    gboolean yes = FALSE;
    for (guint i = 0; i < G_N_ELEMENTS(NAMES); i++) {
        yes = yes || strstr(lower, NAMES[i]) != NULL;
    }
    g_free(lower);
    return yes;
}

char *category_key(const char *class, const char *title) {
    char *key = NULL;
    if (is_browser(class)) {
        // Only the site's name is kept, never the title itself
        char *lower = g_utf8_strdown(title, -1);
        for (guint i = 0; i < G_N_ELEMENTS(SITES) && key == NULL; i++) {
            if (strstr(lower, SITES[i].match) != NULL) {
                key = g_strdup_printf("%s/%s", class, SITES[i].name);
            }
        }
        g_free(lower);
    }
    if (key == NULL) {
        key = g_strdup(class);
    }
    g_strdelimit(key, "\t\n", ' ');
    return key;
}

static int from_desktop_entry(const char *class) {
    GDesktopAppInfo *info = desktop_entry(class);
    const char *list = info ? g_desktop_app_info_get_categories(info) : NULL;
    if (list == NULL) {
        return OTHER;
    }
    // Checked in this order, so the most telling category wins
    static const struct { const char *tag; int category; } TAGS[] = {
        {"Game", GAMES}, {"WebBrowser", BROWSING}, {"InstantMessaging", SOCIAL}, {"Chat", SOCIAL},
        {"Email", SOCIAL}, {"TerminalEmulator", DEVELOPMENT}, {"Development", DEVELOPMENT},
        {"AudioVideo", ENTERTAINMENT}, {"Audio", ENTERTAINMENT}, {"Video", ENTERTAINMENT},
        {"Graphics", CREATIVITY}, {"Office", PRODUCTIVITY}, {"Education", EDUCATION},
        {"Science", EDUCATION}, {"Settings", UTILITIES}, {"System", UTILITIES}, {"Utility", UTILITIES}};

    char **tags = g_strsplit(list, ";", -1);
    int result = OTHER;
    for (guint i = 0; i < G_N_ELEMENTS(TAGS) && result == OTHER; i++) {
        if (g_strv_contains((const char *const *)tags, TAGS[i].tag)) {
            result = TAGS[i].category;
        }
    }
    g_strfreev(tags);
    return result;
}

int category_of(const char *key) {
    const char *chosen = store_override(key);
    for (int i = 0; chosen != NULL && i < CATEGORY_COUNT; i++) {
        if (strcmp(chosen, CATEGORIES[i].name) == 0) return i;
    }

    const char *site = strchr(key, '/');
    if (site != NULL) {
        for (guint i = 0; i < G_N_ELEMENTS(SITES); i++) {
            if (strcmp(site + 1, SITES[i].name) == 0) return SITES[i].category;
        }
    }
    if (is_browser(key)) return BROWSING;
    if (g_str_has_prefix(key, "steam_app_")) return GAMES;
    for (guint i = 0; i < G_N_ELEMENTS(APPS); i++) {
        if (g_ascii_strcasecmp(key, APPS[i].match) == 0) return APPS[i].category;
    }
    return from_desktop_entry(key);
}

char *category_app_name(const char *key) {
    const char *site = strchr(key, '/');
    if (site != NULL) return g_strdup(site + 1);
    for (guint i = 0; i < G_N_ELEMENTS(APPS); i++) {
        if (APPS[i].name && g_ascii_strcasecmp(key, APPS[i].match) == 0) return g_strdup(APPS[i].name);
    }
    GDesktopAppInfo *info = desktop_entry(key);
    return g_strdup(info ? g_app_info_get_display_name(G_APP_INFO(info)) : key);
}

GIcon *category_app_icon(const char *key) {
    char *class = g_strndup(key, strcspn(key, "/"));
    GDesktopAppInfo *info = desktop_entry(class);
    g_free(class);
    return info ? g_app_info_get_icon(G_APP_INFO(info)) : NULL;
}
