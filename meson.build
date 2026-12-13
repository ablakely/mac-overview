project('mac-overview', 'c', version: '0.1.0', default_options: ['c_std=c11', 'warning_level=3'])

gtk_dep = dependency('gtk4')
glib_dep = dependency('glib-2.0')

inc = include_directories('include')
overview = executable('mac-overview', 'src/main.c', install: true, dependencies: gtk_dep)
ipc = static_library('mac-overview-ipc', 'src/i3_ipc.c', include_directories: inc)

subdir('tests')
