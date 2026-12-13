project('mac-overview', 'c', version: '0.1.0', default_options: ['c_std=c11', 'warning_level=3'])

gtk_dep = dependency('gtk4', version: '>=4.10')
glib_dep = dependency('glib-2.0')
gio_dep = dependency('gio-2.0')
gio_unix_dep = dependency('gio-unix-2.0')
json_dep = dependency('json-glib-1.0')

inc = include_directories('include')
ipc = static_library('mac-overview-ipc', ['src/i3_ipc.c', 'src/i3_ipc_async.c', 'src/i3_ipc_events.c', 'src/i3_tree.c', 'src/i3_workspaces.c', 'src/i3_session.c', 'src/i3_layout.c', 'src/i3_search.c'], include_directories: inc, dependencies: [glib_dep, gio_dep, gio_unix_dep, json_dep])
preview_cache = static_library('mac-overview-preview-cache', 'src/preview_cache.c',
  include_directories: inc, dependencies: glib_dep)
overview = executable('mac-overview', 'src/main.c', install: true,
  include_directories: inc, link_with: ipc,
  dependencies: [gtk_dep, gio_dep, gio_unix_dep, json_dep])

subdir('tests')
