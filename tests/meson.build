ipc_test = executable('test-i3-ipc', 'test_i3_ipc.c',
  include_directories: inc,
  link_with: ipc,
  dependencies: glib_dep)
test('i3 IPC framing', ipc_test)

tree_test = executable('test-i3-tree', 'test_i3_tree.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, json_dep])
test('i3 tree parsing', tree_test)

workspaces_test = executable('test-i3-workspaces', 'test_i3_workspaces.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, json_dep])
test('i3 workspaces parsing', workspaces_test)

session_test = executable('test-i3-session', 'test_i3_session.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, gio_dep, gio_unix_dep])
test('i3 coordinated session', session_test)

layout_test = executable('test-i3-layout', 'test_i3_layout.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, json_dep])
test('i3 layout geometry', layout_test)

preview_cache_test = executable('test-preview-cache', 'test_preview_cache.c',
  include_directories: inc, link_with: preview_cache,
  dependencies: glib_dep)
test('preview cache lifecycle', preview_cache_test)

preview_surface_test = executable('test-preview-surface',
  'test_preview_surface.c', include_directories: inc,
  link_with: [preview_surface, preview_cache],
  dependencies: [glib_dep, gio_dep, cairo_dep])
test('preview surface filtering', preview_surface_test)

search_test = executable('test-i3-search', 'test_i3_search.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, json_dep])
test('i3 workspace search', search_test)

if x11_dep.found() and xcomposite_dep.found() and xdamage_dep.found() and xcb_dep.found() and xcb_composite_dep.found() and xcb_damage_dep.found()
  preview_provider_async_test = executable('test-preview-provider-async',
    'test_preview_provider_async.c', include_directories: inc,
    link_with: [preview_provider, preview_cache, preview_x11],
    dependencies: [glib_dep, gio_dep, xcb_dep])
  test('asynchronous preview provider', preview_provider_async_test)

  preview_x11_test = executable('test-preview-x11', 'test_preview_x11.c',
    include_directories: inc, link_with: preview_x11,
    dependencies: [glib_dep, x11_dep, xcb_dep])
  test('read-only X11 preview probe', preview_x11_test)
  composite_x11_test = executable('test-preview-composite-x11',
    'test_preview_composite_x11.c', include_directories: inc,
    link_with: [preview_provider, preview_cache, preview_x11],
    dependencies: [glib_dep, xcb_dep, xcb_composite_dep, xcb_damage_dep])
endif
