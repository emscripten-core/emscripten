#!/usr/bin/env python3
# Copyright 2020 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

"""Tool for creating/maintaining the python launcher scripts for emscripten tools.

This tool makes copies of `run_python.sh`, `run_python_compiler.sh` or `pylauncher.exe`
for each entry point. On UNIX we previously used symbolic links for simplicity but this
breaks MINGW users on windows who want to use the shell script launcher but don't
have symlink support.
"""

import argparse
import os
import platform
import shutil
import stat
import sys

__scriptdir__ = os.path.dirname(os.path.abspath(__file__))
__rootdir__ = os.path.dirname(os.path.dirname(__scriptdir__))

compiler_entry_points = '''
emcc
em++
'''.split()

entry_points = '''
emar
emld
embuilder
emcmake
em-config
emconfigure
emmake
emranlib
emrun
emsize
emprofile
emdwp
emnm
emstrip
emsymbolizer
emscan-deps
empath-split
tools/file_packager
tools/webidl_binder
test/runner
'''.split()


# For some tools the entry point doesn't live alongside the python
# script.
entry_remap = {
  'emprofile': 'tools/emprofile',
  'emdwp': 'tools/emdwp',
  'emnm': 'tools/emnm',
  'emsymbolizer': 'tools/emsymbolizer',
  'empath-split': 'tools/empath-split',
}


def get_windows_exe(arch):
  if arch is None:
    arch_lower = platform.machine().lower()
  else:
    arch_lower = arch.lower()
    if arch_lower not in {'arm64', 'aarch64', 'x64', 'x86_64', 'amd64'}:
      raise ValueError(f'unsupported architecture: {arch}')
  if arch_lower in {'arm64', 'aarch64'}:
    exe = 'pylauncher-arm64.exe'
  else:
    exe = 'pylauncher.exe'
  return os.path.join(__rootdir__, 'tools/pylauncher', exe)


def make_executable(filename):
  old_mode = stat.S_IMODE(os.stat(filename).st_mode)
  os.chmod(filename, old_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def maybe_remove(filename):
  if os.path.lexists(filename):
    os.remove(filename)


def read_file(filename):
  with open(filename, encoding='utf-8') as f:
    return f.read()


def write_file(filename, content):
  maybe_remove(filename)
  with open(filename, 'w', encoding='utf-8') as f:
    f.write(content)


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--all', action='store_true', dest='all_platforms',
    help='Generate entry points for both Unix and Windows platforms',
  )
  parser.add_argument('--arch',
    help='Target architecture for Windows launchers (default: host architecture)',
  )
  parser.add_argument('--target-dir', default=__rootdir__,
    help='Directory in which to generate entry points (default: emscripten root)',
  )
  args = parser.parse_args()

  try:
    windows_exe = get_windows_exe(args.arch)
  except ValueError as e:
    parser.error(str(e))

  target_dir = os.path.abspath(args.target_dir)
  is_windows = sys.platform.startswith('win')
  is_msys2 = 'MSYSTEM' in os.environ
  do_unix = args.all_platforms or not is_windows or is_msys2
  do_windows = args.all_platforms or is_windows

  def generate_entry_points(cmd, path):
    sh_file = read_file(path + '.sh')

    for entry_point in cmd:
      launcher = os.path.join(target_dir, entry_point)
      os.makedirs(os.path.dirname(launcher), exist_ok=True)
      if do_unix:
        sh_data = sh_file
        if entry_point in entry_remap:
          sh_data = sh_data.replace('$0', '$(dirname $0)/' + entry_remap[entry_point])
        write_file(launcher, sh_data)
        make_executable(launcher)

      if do_windows:
        maybe_remove(launcher + '.bat')
        maybe_remove(launcher + '.ps1')
        maybe_remove(launcher + '.exe')
        shutil.copyfile(windows_exe, launcher + '.exe')

  generate_entry_points(entry_points, os.path.join(__scriptdir__, 'run_python'))
  generate_entry_points(compiler_entry_points, os.path.join(__scriptdir__, 'run_python_compiler'))


if __name__ == '__main__':
  sys.exit(main())
