# `nullspace`

<img src="asset/logo-round.png" alt="Logo" width="160"/>

This is a fluid Wayland compositor for Unix. It features bespoke visuals, robust window management with tiling/floating mode, an intuitive control system, DE integrations ([TopBar](https://codeberg.org/charlesrocket/topbar)), custom rules, and much more.

## Dependencies

- pkg-config
- meson
- ninja
- clang
- wayland
- wlroots
- scenefx
- xkbcommon
- libinput
- pixman
- spng

## Build

```
meson setup build -Dbuildtype=release
meson install -C build
```

## Usage

```
nullspace-start
```

### Configuration

The config file is stored in `~/.config/nullspace/config`.

### Environment variables

* `NULLSPACE_VERBOSE` | _`false`_/`true`
* `NULLSPACE_LOG_LEVEL` | `debug`/_`info`_/`warn`/`error`/`trace`
* `NULLSPACE_HEADLESS_SIZE` | _`1280x720`_

### Controller interface
```
nctl list
```

### Docs

The documentation portal is deployed on the Codeberg [page](https://hellbyte.codeberg.page/nullwiki/).

### Protocol

See `nullspace-controller-v1.xml`.

## Contributing

Patches are accepted via [Codeberg](https://codeberg.org/charlesrocket/nullspace) or e-mail.

* [Zulip](https://nullspace.zulipchat.com/)
