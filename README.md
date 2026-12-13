# task-heatmap
Screen time tracker for Hyprland, written in C

## Install (Arch)

```
makepkg -Cfsi
```

Then run `task-heatmap`, or pick Task Heatmap in your app launcher.

## What it tracks

The focused window, checked every 5 seconds. Apps are sorted into categories using
their desktop entry; in a browser, well-known sites are picked out by the window title
(only the site's name is saved). Change any app's category from its button in the list.

## Running it

Tracking runs only while the app does. To start it with Hyprland, add to `hyprland.lua`:

```lua
hl.on("hyprland.start", function ()
    hl.exec_cmd("task-heatmap --hidden")
end)
```

Time stops while hyprlock is up. To also stop it when you walk away, add to `hypridle.conf`:

```
listener {
    timeout = 300
    on-timeout = task-heatmap --pause
    on-resume = task-heatmap --resume
}
```

Data is kept in `~/.taskheatmap`. Logs from earlier versions are left there untouched.
