// Asks Hyprland what is focused and matches it against the rules
#pragma once
#include <glib.h>
#include "store.h"

// Class and title of the focused window; FALSE if Hyprland can't be reached
gboolean tracker_focused(char **app, char **title);
// Classes of all open windows, sorted, without repeats
GPtrArray *tracker_open_apps(void);
// The rule for a window, preferring one that also matches the title
const Rule *tracker_match(const char *app, const char *title);
