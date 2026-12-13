// Asks Hyprland what is focused
#pragma once
#include <glib.h>

// Class and title of the focused window; FALSE if Hyprland can't be reached
gboolean tracker_focused(char **app, char **title);
gboolean tracker_locked(void);
