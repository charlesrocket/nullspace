project(
  'nullspace',
  'c',
  meson_version: '>= 1.8.0',
  version: '0.4.0',
  default_options: [
    'c_std=c11',
    'werror=true',
    'warning_level=3',
  ],
)

prefix = get_option('prefix')
data_dir = prefix / get_option('datadir')
pkg_dir = data_dir / meson.project_name()
wallpaper_dir = pkg_dir / 'wallpapers'
cc = meson.get_compiler('c')

add_project_arguments(cc.get_supported_arguments([
  '-DVERSION="@0@"'.format(meson.project_version()),
  '-U_FORTIFY_SOURCE',
  '-Wshadow',
  '-Wconversion',
  '-Wnull-dereference',
  '-Wdouble-promotion',
  '-Wfloat-equal',
  '-Wsign-conversion',
  '-Wredundant-decls',
  '-Wswitch',
  '-Wunreachable-code',
  '-Wextra-semi',
  '-Wunused',
  '-DWLR_USE_UNSTABLE',
]), language: 'c')

if get_option('asan')
  add_project_arguments([
    '-fno-omit-frame-pointer',
    '-fno-optimize-sibling-calls',
  ], language: 'c')
endif

wayland_server = dependency('wayland-server')
wayland_client = dependency('wayland-client')
wayland_proto = dependency('wayland-protocols')
wlroots = dependency('wlroots-0.20', include_type: 'system')
scenefx = dependency('scenefx-0.5', include_type: 'system')
xkbcommon = dependency('xkbcommon')
xcb = dependency('xcb', required: get_option('xwayland'))
xcb_randr = dependency('xcb-randr', required: get_option('xwayland'))
libinput = dependency('libinput')
pixman = dependency('pixman-1')
spng = dependency('spng')
pango = dependency('pango')
cairo = dependency('cairo')
pangocairo = dependency('pangocairo')
pthreads = dependency('threads')

deps = [
  wayland_server,
  wayland_client,
  scenefx,
  wlroots,
  xkbcommon,
  xcb_randr,
  xcb,
  libinput,
  pixman,
  spng,
  pango,
  cairo,
  pangocairo,
  pthreads,
]

build_xwayland = xcb.found() and xcb_randr.found()

if build_xwayland
  add_project_arguments('-DXWAYLAND', language: 'c')
endif

inc_public = include_directories('include')
inc_test = include_directories('test')

test_support = files(
  'test/ns-harness.c',
)

subdir('protocol')

includes = [
  inc_public,
  proto_inc,
]

test_includes = [
  inc_test,
]

subdir('contrib')
subdir('src')

executable(
  'nullspace',
  'src/main.c',
  src_files,
  proto_sources,
  dependencies: deps,
  include_directories: includes,
  install: true,
)

install_data(
  'asset/nullspace.desktop',
  install_dir: data_dir / 'wayland-sessions'
)

install_data(
  'asset/nullspace-portals.conf',
  install_dir: data_dir / 'xdg-desktop-portal'
)

install_data(
  'asset/wallpaper/cold.png',
  'asset/wallpaper/warm.png',
  install_dir: wallpaper_dir,
)

install_data('contrib/start', install_dir: prefix / 'bin',
  rename: 'nullspace-start',
  install_mode: ['rwxr-xr-x', 'root', 'wheel']
)
