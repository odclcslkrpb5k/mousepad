plugins = [
  'gspell',
  'shortcuts',
  'git-gutter',
  'test',
]

# sources beyond the standard <name>-plugin.[ch] and mousepad-plugin-<name>.c
plugin_extra_sources = {
  'git-gutter': [
    'git-gutter-plugin' / 'git-gutter-diff.c',
    'git-gutter-plugin' / 'git-gutter-diff.h',
    'git-gutter-plugin' / 'git-gutter-document.c',
    'git-gutter-plugin' / 'git-gutter-document.h',
    'git-gutter-plugin' / 'git-gutter-git.c',
    'git-gutter-plugin' / 'git-gutter-git.h',
    'git-gutter-plugin' / 'git-gutter-renderer.c',
    'git-gutter-plugin' / 'git-gutter-renderer.h',
  ],
}

foreach plugin : plugins
  if enable_plugin[plugin]
    plugin_dir = '@0@-plugin'.format(plugin)
    module_plugin = 'mousepad-plugin-@0@'.format(plugin)
    plugin_sources = [
      plugin_dir / '@0@-plugin.c'.format(plugin),
      plugin_dir / '@0@-plugin.h'.format(plugin),
      plugin_dir / '@0@.c'.format(module_plugin),
    ]
    plugin_sources += plugin_extra_sources.get(plugin, [])

    shared_module(
      module_plugin,
      plugin_sources,
      sources: xfce_revision_h,
      gnu_symbol_visibility: 'hidden',
      c_args: [
        '-DG_LOG_DOMAIN="@0@"'.format(module_plugin),
      ],
      include_directories: include_directories('..'),
      dependencies: plugin_deps[plugin],
      link_with: libmousepad,
      install: true,
      install_dir: mousepad_plugin_directory,
    )

    gschema_file = plugin_dir / 'org.xfce.mousepad.plugins.@0@.gschema.xml'.format(plugin)
    if fs.is_file(gschema_file)
      install_data(gschema_file, install_dir: gio_schemasdir)
    endif
  endif
endforeach

if enable_plugin['git-gutter']
  test(
    'git-gutter-diff',
    executable(
      'test-git-gutter-diff',
      [
        'git-gutter-plugin' / 'test-git-gutter-diff.c',
        'git-gutter-plugin' / 'git-gutter-diff.c',
        'git-gutter-plugin' / 'git-gutter-git.c',
      ],
      dependencies: [glib, gio],
      install: false,
    ),
  )
endif
