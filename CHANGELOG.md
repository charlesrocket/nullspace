# Changelog

All notable changes to this project will be documented in this file.

## [0.4.1] - 2027-01-02

### Bug Fixes

- Adjust blur for light mode
- Replace arrival/departure sequence
- Guard `text` size
- Fix `fmt_double()` check
- Correct `check_constraint_region()` referencing
- Use consistent `Layout`
- Reorder layouts
- Drop redundant copy/default pattern
- Sync zoom animations
- Fix xwayland destroy
- Interpolate tiled client
- Update `maximized` call
- Handle font color keys
- Rearrange surfaces
- Use per-output state broadcast
- Fix post-resize decorations
- Update client buffer size
- Update `headless_size()`
- Set explicit types
- Improve error handling
- Improve string sanitization
- Handle blur side effects
- Animate exclusive zones

### Operations

- Add linter

### Refactor

- Define initial values
- Move color check
- Void returns
- Fix missing inits
- Fix `copy_sanitized` cast

## [0.4.0] - 2026-12-17

### Bug Fixes

- Clear bell listener
- Refresh state after cfg change
- Relax init env vars
- Handle screen cast
- Detach dialogs
- Unfreeze bell in overview
- Add build state warning
- Fix activation focus
- Handle stacking requests
- Improve geometry handling
- Handle `SIGHUP`
- Unset display
- Unclobber `on_sigchld`
- Drop redundant `wm_mark_layout_dirty()`
- Check output config head
- Fix minimize/close checks
- Update default values
- Sync border outset
- Reformat output
- Refresh default infra
- Update urgent state
- Replace default background
- Rename wallpaper
- Fade-in new buffer
- Finish buffer
- Update non-config read/write commands
- Reformat usage output

### Documentation

- Clean up environment variables
- Describe contrib tools
- Add `Protocol`
- Add `Configuration`
- Fix description
- Add logo
- Link nullwiki app

### Features

- Add presentation time support
- Add single-pixel buffer support
- Add tearing control
- Implement xdg dialog
- Add logging flag
- Add borders
- Add border color keys
- Add visual options
- Add `--dump-config-keys` flag
- Add custom config option
- Add version flag
- Add border rules

### Miscellaneous tasks

- Update comment
- Edit logos

### Refactor

- Move params
- Move `text`
- Drop macro radius definitions

### Styling

- Fix formatting
- Fix `help_show()` formatting

## [0.3.1] - 2026-11-25

### Bug Fixes

- Gate debug output
- Use xwayland check
- Start topbar in compositor loop
- Handle system bell
- Move `system_bell`

### Documentation

- Update `nctl` header
- Add environment variables
- Update description
- Add zulipchat link

### Miscellaneous tasks

- Add icon

## [0.3.0] - 2026-11-21

### Bug Fixes

- Use size hints
- Improve drag/release
- Drop shadows during resize
- Broadcast toplevel states
- Improve reassignments
- Fix transient parents
- Resolve slider lag
- Cast sw double
- Adjust space threshold
- Resolve dead pointer after dnd
- Drop leftover teardown fn
- Resolve pipe messages
- Use single fork
- Resolve ub in `headless_size()`
- Fix pointer extensions
- Fix toplevel activation
- Engage blur
- Change default xwayland option

### Documentation

- Update build commands
- Fix `Build` formatting
- Update header
- Fix `ov_scale` comment

### Features

- Add `inspect` call
- Add overview
- Add `help` panel
- Implement content type
- Implement pointer gestures
- Add touch support
- Allow touch in mission control
- Add touch input toggles
- Inspect devices/displays/layers
- Implement security layers
- Switch to controller extension

### Performance

- Optimize animation objects

### Refactor

- Rename server
- Rename startup fn

### Styling

- Align pointer to the left

### Build

- Fail on warnings

## [0.2.1] - 2026-11-05

### Bug Fixes

- Correct fullscreen state
- Improve positioning
- Ensure `DISPLAY` is present
- Use ipc scheduler
- Improve unmaps
- Set output size
- Update display socket message
- Update config messages
- Update server messages
- Set cursor size
- Fix fullscreen call
- Improve inhibitor surface check
- Improve parsers
- Fix focus in monocle
- Rename input settings
- Handle pressed focus
- Update output/xwayland log messages
- Handle input attachments
- Update session commands
- Refresh exclusive zone
- Handle decorations
- Handle resize action
- Improve corner tracking
- Adjust shadows
- Handle floating shadows
- Clip shadow regions
- Handle titles in floating mode
- Set surface corners
- Handle xdg icon
- Center new clients
- Cascade new client coordinates
- Handle multiple displays
- Hide idle pointer
- Improve edge tracking
- Correct refocus
- Set `xcursor`
- Implement window maximization
- Set secret app
- Implement window minimization
- Widen commands column
- Improve floating mode presentation
- Blur decorations
- Handle blur rules
- Sync with current topbar
- Handle space rules

### Documentation

- Use session script
- Refresh header
- Fix topbar link

### Miscellaneous tasks

- Ignore images

### Performance

- Optimize background blur

### Refactor

- Extract region logic
- Move destruction
- Move layout objects

### Testing

- Add `ns-util` cases

### Build

- Fix imports
- Install portal config
- Drop `wallpaper` option
- Install desktop entry
- Install start script

## [0.2.0] - 2026-10-25

### Bug Fixes

- Add libinput result listener
- Use logging macro
- Update animation settings
- Update destroyers
- Init kevent struct
- Change startup space
- Improve list formatting
- Update instance signature
- Fix focus on close
- Sync animation speed with topbar
- Improve animations on close
- Activate xdg toplevel
- Handle popups
- Handle foreign toplevel
- Wire up idle notifier
- Set toplevel base
- Track node type
- Move `node.data`
- Improve buffering/tables
- Improve socket writes/buffering
- Update env vars
- Import session header
- Drop space counts
- Fine-tune blur settings
- Adjust blur radius
- Add popup tree
- Fix inconsistent decorations
- Destroy window surface data
- Improve focus guards
- Switch to pre-scenefx `box_blur()`
- Properly handle `EBUSY`
- Correct exclusive zone placements
- Fix default `ACTION_EXIT`

### Documentation

- Add build type

### Features

- Add default bindings
- Expose socket
- Add logger
- Add `nctl`
- Switch to scenefx
- Add png support
- Add background blur toggle
- Implement power management
- Add power commands
- Implement fullscreen action
- Implement session lock
- Add rounded corners
- Add focus follow
- Add popup shadows
- Add window rules
- Add xwayland support
- Add start command
- Implement xdg activation
- Implement ext-workspace
- Add `CFG_GAPS`
- Add config file
- Implement primary selection interface
- Implement fractional scaling

### Operations

- Add formatter

### Performance

- Gate blur passes
- Improve dirty checks

### Refactor

- Fix imports
- Fix unused params
- Update layout helpers
- Drop redundant imports
- Simplify `animation_ease()`
- Drop header guards
- Move `Window` objects
- Move `window_from_scene_node()`
- Move `output_from_wlr_output()`
- Extract `Popup`
- Define FN keys

### Styling

- Fix macros formatting
- Fix imports formatting

### Build

- Add version string
- Add `asan` option
- Gate memory sanitizer
- Gate `spng`
- Enable `FORTIFY_SOURCE`
- Move wlr flag

## [0.1.1] - 2026-10-02

### Bug Fixes

- Set animations via ipc
- Destroy `node`
- Sanitize wallpaper path
- Update focus switch

### Refactor

- Move `main()`
- Move `Seat`
- Move `LibinputConfig`
- Move `WallpaperConfig`
- Move management structs
- Rename animation functions
- Move binding structs
- Rename main output getter

## [0.1.0] - 2026-09-30

### Bug Fixes

- Use premade variants
- Resolve implicit conversions
- Check `DBUS_SESSION_BUS_ADDRESS`
- Drop second buffer
- Improve exclusive zone blur
- Handle non-origin outputs
- Improve ppm checks
- Add surface checks
- Check `dev`
- Bump `libinput` interface
- Improve arithmetic checks
- Avoid undefined values
- Add ppm buffer
- Update wallpaper variable
- Improve caching
- Drop trimming layout
- Rewrite animations
- Improve space animations
- Animate spaces in floating mode
- Improve floating mode tracking

### Documentation

- Update description
- Add `Contributing`
- Update river command

### Features

- Add basic wallpaper infra
- Add tiling layout
- Implement layer shell
- Implement focus stack
- Add start script
- Add trimming layout
- Add animations
- Add layouts
- Add wallpaper pattern
- Blur exclusive zone
- Add spaces
- Add wallpaper script
- Animate spaces
- Add input infra
- Add global config
- Implement `libinput`
- Implement ipc
- Add fx/input variables

### Miscellaneous tasks

- Add license

### Operations

- Add pull request template
- Add release job
- Fix `release` job

### Refactor

- Move source files
- `wallpaper` -> `wp`
- Move animations
- Move `Output`

### Styling

- Align bitfields
- Fix layout formatting

### Build

- Update flags
- Add `wallpaper` option
- Move executable
- Fix wallpaper option
- Fix version string


