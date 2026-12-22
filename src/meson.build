src_files = files(
  'manager.c',
  'controller.c',
  'security.c',
  'config.c',
  'log.c',
  'layer.c',
  'layout/param.c',
  'layout/vertical.c',
  'layout/horizontal.c',
  'text.c',
  'activation.c',
  'popup.c',
  'window.c',
  'overview.c',
  'icon.c',
  'border.c',
  'decoration.c',
  'session.c',
  'seat.c',
  'spawn.c',
  'server.c',
  'space.c',
  'rules.c',
  'input.c',
  'output.c',
  'cursor.c',
  'keymap.c',
  'zoom.c',
  'animation.c',
  'background.c',
  'wallpaper.c',
  'help.c',
)

if build_xwayland
  src_files += files('xwayland.c')
endif

subdir('test')
