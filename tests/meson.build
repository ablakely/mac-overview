ipc_test = executable('test-i3-ipc', 'test_i3_ipc.c',
  include_directories: inc,
  link_with: ipc,
  dependencies: glib_dep)
test('i3 IPC framing', ipc_test)
