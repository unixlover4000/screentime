# task-heatmap
Basic heatmap task tracker written in C

## Install (Arch)

```
makepkg -Cfsi
```

Then run `task-heatmap`, or pick Task Heatmap in your app launcher.

## Auto logging (Hyprland)

Add rules on the Rules tab. While a matching window is focused, its time is logged.
Tracking runs only while the app does. To start it with Hyprland, add to `hyprland.lua`:

```lua
hl.on("hyprland.start", function ()
    hl.exec_cmd("task-heatmap --hidden")
end)
```

On the older `hyprland.conf` format, use `exec-once = task-heatmap --hidden`.

It can't tell that you have walked away. With hypridle, pause it when idle
by adding to `hypridle.conf`:

```
listener {
    timeout = 300
    on-timeout = task-heatmap --pause
    on-resume = task-heatmap --resume
}
```

Data is kept in `~/.taskheatmap`.
