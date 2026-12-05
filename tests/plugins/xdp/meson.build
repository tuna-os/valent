# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

mock_portal = find_program('mock_portal.py')
installed_tests_wrappers += [mock_portal]
install_data(['portal.py'],
  install_dir: installed_tests_execdir,
)

# Dependencies
plugin_xdp_test_deps = [
  libvalent_test_dep,
  plugin_xdp_deps,
]

plugin_xdp_tests = {}
if libportal_has_clipboard
  plugin_xdp_tests += {'test-xdp-clipboard': mock_portal}
endif

foreach test, test_wrapper : plugin_xdp_tests
  plugin_xdp_tests_env = [
    'G_TEST_EXE=@0@'.format(join_paths(meson.current_build_dir(), test)),
    'G_TEST_LIBDIR=@0@'.format(get_option('tests_libdir')),
  ]
  foreach envvar : tests_env
    if not (test_wrapper.found() and envvar.startswith('LD_LIBRARY_PATH'))
      plugin_xdp_tests_env += envvar
    endif
  endforeach

  test_program = executable(test, '@0@.c'.format(test),
                 c_args: tests_c_args,
           dependencies: plugin_xdp_test_deps,
    include_directories: plugin_xdp_include_directories,
              link_args: tests_link_args,
             link_whole: [libvalent_test, plugin_xdp],
                install: get_option('installed_tests'),
            install_dir: installed_tests_execdir,
         export_dynamic: true,
  )

  test(test, test_wrapper,
            env: plugin_xdp_tests_env,
    is_parallel: false,
       protocol: 'tap',
          suite: ['plugins', 'xdp'],
  )
endforeach
