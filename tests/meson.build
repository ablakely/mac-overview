ipc_test = executable('test-i3-ipc', 'test_i3_ipc.c',
  include_directories: inc,
  link_with: ipc,
  dependencies: glib_dep)
test('i3 IPC framing', ipc_test)

tree_test = executable('test-i3-tree', 'test_i3_tree.c',
  include_directories: inc, link_with: ipc,
  dependencies: [glib_dep, json_dep])
test('i3 tree parsing', tree_test)
