project('mac-overview', 'c', version: '0.1.0', default_options: ['c_std=c11', 'warning_level=3'])

cc = meson.get_compiler('c')
math_dep = cc.find_library('m', required: true)
gtk_dep = dependency('gtk4', version: '>=4.10')
glib_dep = dependency('glib-2.0')
gio_dep = dependency('gio-2.0')
gio_unix_dep = dependency('gio-unix-2.0')
json_dep = dependency('json-glib-1.0')
cairo_dep = dependency('cairo')
x11_dep = dependency('x11', required: false)
xcomposite_dep = dependency('xcomposite', required: false)
xdamage_dep = dependency('xdamage', required: false)
xcb_dep = dependency('xcb', required: false)
xcb_composite_dep = dependency('xcb-composite', required: false)
xcb_damage_dep = dependency('xcb-damage', required: false)

inc = include_directories('include')
ipc = static_library('mac-overview-ipc', ['src/i3_ipc.c', 'src/i3_ipc_async.c', 'src/i3_ipc_events.c', 'src/i3_tree.c', 'src/i3_workspaces.c', 'src/i3_session.c', 'src/i3_layout.c', 'src/i3_search.c'], include_directories: inc, dependencies: [glib_dep, gio_dep, gio_unix_dep, json_dep])
preview_cache = static_library('mac-overview-preview-cache', 'src/preview_cache.c',
  include_directories: inc, dependencies: glib_dep)
preview_surface = static_library('mac-overview-preview-surface',
  'src/preview_surface.c', include_directories: inc,
  dependencies: [glib_dep, gio_dep, cairo_dep, math_dep])
if x11_dep.found() and xcomposite_dep.found() and xdamage_dep.found() and xcb_dep.found() and xcb_composite_dep.found() and xcb_damage_dep.found()
  preview_x11 = static_library('mac-overview-preview-x11', 'src/preview_x11.c',
    include_directories: inc,
    dependencies: [glib_dep, x11_dep, xcomposite_dep, xdamage_dep, xcb_dep, xcb_composite_dep, xcb_damage_dep])
  preview_provider = static_library('mac-overview-preview-provider',
    'src/preview_provider.c', include_directories: inc,
    link_with: [preview_cache, preview_x11], dependencies: [glib_dep, gio_dep, xcb_dep])
endif
overview_links = [ipc, preview_surface]
overview_dependencies = [gtk_dep, gio_dep, gio_unix_dep, json_dep]
overview_c_args = []
if x11_dep.found() and xcomposite_dep.found() and xdamage_dep.found() and xcb_dep.found() and xcb_composite_dep.found() and xcb_damage_dep.found()
  overview_links += [preview_provider, preview_cache, preview_x11]
  overview_dependencies += [xcb_dep]
  overview_c_args += ['-DHAVE_PREVIEW_PROVIDER=1']
endif
overview = executable('mac-overview', 'src/main.c', install: true,
  include_directories: inc, link_with: overview_links,
  dependencies: overview_dependencies, c_args: overview_c_args)
install_data('data/org.maccontrol.MacOverview.desktop',
  install_dir: join_paths(get_option('datadir'), 'applications'))
install_data('docs/touchegg-integration.md',
  install_dir: join_paths(get_option('datadir'), 'doc', 'mac-overview'))

subdir('tests')
