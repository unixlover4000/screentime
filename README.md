# screentime

Screen time tracker for Hyprland. It records how long each app is focused and sorts apps into categories.

![Screentime day view with sample data](assets/screenshot.png)

*Shown with sample data.*

## Install

```
makepkg -Cfsi
```

## Start on login

Add this to `~/.config/hypr/hyprland.lua`:

```lua
hl.on("hyprland.start", function ()
    hl.exec_cmd("screentime --hidden")
end)
```

It then tracks in the background. Run `screentime` to open the window, or `screentime --quit` to stop it.

## Idle time

Time stops while hyprlock is open. To also stop it when you're idle, add this to `~/.config/hypr/hypridle.conf`:

```
listener {
    timeout = 300
    on-timeout = screentime --pause
    on-resume = screentime --resume
}
```
