# Copyright 2013 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

import glob
import os
import re
import shutil
import stat
import sys
import time
from pathlib import Path
from subprocess import PIPE, STDOUT

from common import (
  EMBUILDER,
  EMCC,
  EMCONFIG,
  EMXX,
  RunnerCore,
  create_file,
  ensure_dir,
  env_modify,
  exe_suffix,
  make_executable,
  path_from_root,
  test_file,
)
from decorators import no_windows, only_windows, parameterized, with_env_modify

from tools import building, cache, config, ports, response_file, shared, utils
from tools.config import EM_CONFIG
from tools.utils import delete_dir, delete_file

SANITY_FILE = cache.get_path('sanity.txt')
expected_llvm_version = str(shared.EXPECTED_LLVM_VERSION) + '.0.0'


def restore():
  shutil.copyfile(EM_CONFIG + '_backup', EM_CONFIG)


def for_all_files(dir, callback):
  for root, dirs, files in os.walk(dir):
    for d in dirs:
      callback(os.path.join(dir, root, d))
    for f in files:
      callback(os.path.join(dir, root, f))


# restore the config file and set it up for our uses
def restore_and_set_up():
  restore()
  # make LLVM_ROOT sensitive to the LLVM env var, as we test that
  add_to_config(f'LLVM_ROOT = {config.LLVM_ROOT!r}')
  add_to_config('FROZEN_CACHE = False')


# wipe the config and sanity files, creating a blank slate
def wipe():
  delete_file(EM_CONFIG)
  delete_file(SANITY_FILE)


def add_to_config(content):
  with open(EM_CONFIG, 'a', encoding='utf-8') as f:
    f.write('\n' + content + '\n')


def get_basic_config():
  return f'''\
LLVM_ROOT = {config.LLVM_ROOT!r}
BINARYEN_ROOT = {config.BINARYEN_ROOT!r}
NODE_JS = {config.NODE_JS!r}
'''


def make_fake_tool(filename, version, report_name=None, extra_output=None):
  if not report_name:
    report_name = os.path.basename(filename)
  print(f'make_fake_tool: {filename}')
  ensure_dir(os.path.dirname(filename))
  with open(filename, 'w', encoding='utf-8') as f:
    f.write('#!/bin/sh\n')
    f.write(f'echo "{report_name} version {version}"\n')
    f.write('echo "..."\n')
    if extra_output:
      f.write(f'echo "{extra_output}"')
    f.write('exit 0\n')
  make_executable(filename)


def make_fake_clang(filename, version, targets='wasm32 - WebAssembly 32-bit'):
  """Create a fake clang that only handles --version.

  --version writes to stdout (unlike -v which writes to stderr)
  """
  output = f'clang fake output\nRegistered Targets:\n{targets}'
  make_fake_tool(filename, version, output)
  make_fake_tool(filename + '++', version, output)


# Return a new PATH that has no directories that would contain the given tool.
def path_without_tool(env_path, tool_bin):
  tool_bin = exe_suffix(tool_bin)
  python_path = os.path.normpath(os.path.dirname(sys.executable))

  def ignore_path(p):
    # We cannot ignore a path element that contains the python executable itself, otherwise
    # the bootstrap script will fail
    if os.path.isfile(os.path.join(p, tool_bin)) and os.path.normpath(p) != python_path:
      return True
    return False

  old_path = env_path.split(os.pathsep)
  return os.pathsep.join([d for d in old_path if not ignore_path(d)])


SANITY_MESSAGE = 'Emscripten: Running sanity checks'

# arguments to build a minimal hello world program, without even libc
# (-O1 avoids -O0's default assertions which bring in checking code;
#  FILESYSTEM=0 avoids bringing libc for that)
# (ERROR_ON_UNDEFINED_SYMBOLS=0 is needed because __errno_location is
#  not included on the native side but needed by a lot of JS libraries.)
MINIMAL_HELLO_WORLD = [test_file('hello_world_em_asm.c'), '-O1', '-sFILESYSTEM=0', '-sERROR_ON_UNDEFINED_SYMBOLS=0']


class sanity(RunnerCore):
  @classmethod
  def setUpClass(cls):
    super().setUpClass()
    # Unlike the other test suites we explicitly don't want to be skipping
    # the sanity checks here
    del os.environ['EMCC_SKIP_SANITY_CHECK']

    assert os.path.exists(EM_CONFIG), f'To run these tests, we need a (working!) {EM_CONFIG} file to already exist'
    shutil.copyfile(EM_CONFIG, EM_CONFIG + '_backup')

    print()
    print('Running sanity checks.')
    print(f'WARNING: This will modify {EM_CONFIG}, and in theory can break it although it should be restored properly. A backup will be saved in {EM_CONFIG}_backup')
    print()
    print('>>> the original settings file is:')
    print(utils.read_file(EM_CONFIG).strip())
    print('<<<')
    print()

    assert 'EMCC_DEBUG' not in os.environ, 'do not run sanity checks in debug mode!'

  @classmethod
  def tearDownClass(cls):
    super().tearDownClass()
    restore()

  def setUp(self):
    super().setUp()
    wipe()
    self.start_time = time.time()

  def tearDown(self):
    super().tearDown()
    print('time:', time.time() - self.start_time)

  def do(self, command, env=None):
    print('Running: ' + ' '.join(command))
    if type(command) is not list:
      command = [command]

    return self.run_process(command, stdout=PIPE, stderr=STDOUT, check=False, env=env).stdout

  def check_working(self, command, expected=None, env=None):
    if type(command) is not list:
      command = [command]
    if len(command) == 1 and os.path.normcase(command[0]) == os.path.normcase(EMCC):
      command = [command[0], '--version']
    if expected is None:
      expected = 'emcc (Emscripten gcc/clang-like replacement + linker emulating GNU ld)'

    output = self.do(command, env=env)
    self.assertContained(expected, output)
    return output

  # this should be the very first thing that runs. if this fails, everything else is irrelevant!
  def test_aaa_normal(self):
    # Your existing EM_CONFIG should work!
    restore_and_set_up()
    self.check_working(EMCC)

  @with_env_modify({'EM_CONFIG': None})
  def test_firstrun(self):
    # Remove from PATH every directory that contains clang.exe so config setup
    # cannot accidentally succeed by virtue of locating tools in PATH.
    env = os.environ.copy()
    env['PATH'] = path_without_tool(env['PATH'], 'clang')

    default_config = path_from_root('.emscripten')
    output = self.do([EMCC, '-v'], env=env)
    self.assertContained(f'emcc: warning: config file not found: {default_config}.  You can create one by hand or run `emcc --generate-config`', output)

    temp_bin = os.path.abspath('bin')
    os.mkdir(temp_bin)

    def make_new_executable(name):
      utils.write_file(os.path.join(temp_bin, name), '')
      make_executable(os.path.join(temp_bin, name))

    make_new_executable('wasm-ld')
    make_new_executable('node')

    with env_modify({'PATH': temp_bin + os.pathsep + os.environ['PATH']}):
      output = self.do([EMCC, '--generate-config'])

    config_data = utils.read_file(default_config)

    self.assertContained('An Emscripten settings file has been generated at:', output)
    self.assertContained(default_config, output)
    self.assertContained('It contains our best guesses for the important paths, which are:', output)
    self.assertContained('LLVM_ROOT', output)
    self.assertContained('NODE_JS', output)
    if not utils.WINDOWS:
      # os.chmod can't make files executable on Windows
      self.assertIdentical(temp_bin, re.search(r"^ *LLVM_ROOT *= (.*)$", output, re.M).group(1))
      possible_nodes = [os.path.join(temp_bin, 'node')]
      if os.path.exists('/usr/bin/nodejs'):
        possible_nodes.append('/usr/bin/nodejs')
      self.assertIdentical(possible_nodes, re.search(r"^ *NODE_JS *= (.*)$", output, re.M).group(1))

    template_data = utils.read_file(path_from_root('tools/config_template.py'))
    self.assertNotContained('{{{', config_data)
    self.assertNotContained('}}}', config_data)
    self.assertContained('{{{', template_data)
    self.assertContained('}}}', template_data)
    for content in ('LLVM_ROOT', 'NODE_JS', 'JS_ENGINES'):
      self.assertContained(content, config_data)

    # The guessed config should be ok
    # XXX This depends on your local system! it is possible `which` guesses wrong
    # delete_file('a.out.js')
    # output = self.run_process([EMCC, test_file('hello_world.c')], stdout=PIPE, stderr=PIPE).output
    # self.assertContained('Hello, world!', self.run_js('a.out.js'), output)

    # Second run, with bad EM_CONFIG
    for settings in ('blah', 'LLVM_ROOT="blarg"; JS_ENGINES=[]; NODE_JS=[]; SPIDERMONKEY_ENGINE=[]'):
      try:
        utils.write_file(default_config, settings)
        output = self.do(EMCC)

        if 'blah' in settings:
          self.assertContained(f'error: error in evaluating config file ({default_config})', output)
        else:
          self.assertContained('error: NODE_JS is set to empty value', output) # sanity check should fail
      finally:
        delete_file(default_config)

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_llvm(self):
    LLVM_WARNING = 'LLVM version for clang executable'

    restore_and_set_up()

    # Clang should report the version number we expect, and emcc should not warn
    assert shared.check_llvm_version()
    output = self.check_working(EMCC)
    self.assertNotContained(LLVM_WARNING, output)

    # Fake a different llvm version
    restore_and_set_up()
    add_to_config('LLVM_ROOT = "' + self.in_dir('fake') + '"')

    real_version_x = shared.EXPECTED_LLVM_VERSION
    real_version_y = 0
    make_fake_clang(self.in_dir('fake', 'clang'), expected_llvm_version)
    make_fake_tool(self.in_dir('fake', 'wasm-ld'), expected_llvm_version)

    for inc_x in range(-2, 3):
      for inc_y in range(-2, 3):
        delete_file(SANITY_FILE)
        expected_x = real_version_x + inc_x
        expected_y = real_version_y + inc_y
        if expected_x < 0 or expected_y < 0:
          continue # must be a valid llvm version
        print(f'mod LLVM version: {real_version_x} {real_version_y} -> {expected_x} {expected_y}')
        make_fake_clang(self.in_dir('fake', 'clang'), f'{expected_x}.{expected_y}')
        make_fake_tool(self.in_dir('fake', 'llvm-ar'), f'{expected_x}.{expected_y}')
        make_fake_tool(self.in_dir('fake', 'llvm-nm'), f'{expected_x}.{expected_y}')
        expect_warning = inc_x != 0
        # We have a special exception for the emscripten-release buildbot where we also allow EXPECTED_LLVM_VERSION + 1
        if 'BUILDBOT_BUILDNUMBER' in os.environ and inc_x == 1:
          expect_warning = False
        if expect_warning:
          output = self.check_working(EMCC, LLVM_WARNING)
        else:
          output = self.check_working(EMCC)
          self.assertNotContained(LLVM_WARNING, output)

  @no_windows('Test relies on Unix-specific shell script')
  def test_node(self):
    NODE_WARNING = 'node version appears too old'
    NODE_WARNING_2 = 'cannot check node version'

    restore_and_set_up()
    cmd = [EMCC, test_file('hello_world.c')]

    # Clang should report the version number we expect, and emcc should not warn
    output = self.do(cmd)
    self.assertNotContained(NODE_WARNING, output)

    # Fake a different node version
    restore_and_set_up()
    add_to_config('NODE_JS = "' + self.in_dir('fake', 'nodejs') + '"')

    ensure_dir('fake')

    for version, succeed in (('v0.8.0', False),
                             ('v4.1.0', False),
                             ('v10.18.0', False),
                             ('v16.20.0', False),
                             ('v18.19.1', True),
                             ('v18.19.1-pre', True),
                             ('cheez', False)):
      print(version, succeed)
      delete_file(SANITY_FILE)
      node_cmd = ' '.join(config.NODE_JS)
      utils.write_file(self.in_dir('fake', 'nodejs'), f'''#!/bin/sh
if [ $1 = "--version" ]; then
echo "{version}"
else
{node_cmd} $@
fi
''')
      make_executable(self.in_dir('fake', 'nodejs'))
      if not succeed:
        if version[0] == 'v':
          self.check_working(cmd, NODE_WARNING)
        else:
          self.check_working(cmd, NODE_WARNING_2)
      else:
        output = self.do(cmd)
        self.assertNotContained(NODE_WARNING, output)

  def test_emcc(self):
    SANITY_FAIL_MESSAGE = 'sanity check failed to run'

    # emcc should check sanity if no ${EM_CONFIG}_sanity
    restore_and_set_up()
    time.sleep(1)
    assert not os.path.exists(SANITY_FILE) # restore is just the settings, not the sanity
    output = self.check_working(EMCC)
    self.assertContained(SANITY_MESSAGE, output)
    # EMCC should have checked sanity successfully
    old_sanity = utils.read_file(SANITY_FILE)
    self.assertNotContained(SANITY_FAIL_MESSAGE, output)

    # emcc run again should not sanity check, because the sanity file is newer
    output = self.check_working(EMCC)
    self.assertNotContained(SANITY_MESSAGE, output)
    self.assertNotContained(SANITY_FAIL_MESSAGE, output)

    # incorrect sanity contents mean we *must* check
    utils.write_file(SANITY_FILE, 'wakawaka')
    output = self.check_working(EMCC)
    self.assertContained(SANITY_MESSAGE, output)

    # correct sanity contents mean we need not check
    utils.write_file(SANITY_FILE, old_sanity)
    output = self.check_working(EMCC)
    self.assertNotContained(SANITY_MESSAGE, output)

    # but with EMCC_DEBUG=1 we should check
    with env_modify({'EMCC_DEBUG': '1'}):
      output = self.check_working(EMCC)
    delete_dir(shared.CANONICAL_TEMP_DIR)

    self.assertContained(SANITY_MESSAGE, output)
    output = self.check_working(EMCC)
    self.assertNotContained(SANITY_MESSAGE, output)

    # Make sure the test runner didn't do anything to the setup
    output = self.check_working(EMCC)
    self.assertNotContained(SANITY_MESSAGE, output)
    self.assertNotContained(SANITY_FAIL_MESSAGE, output)

  @only_windows('test windows-specific case insensitivity')
  def test_windows_path_casing(self):
    # On Windows, the case used to run the compiler can have knock-on
    # effects.  This test verifies that C:/PATH/TO/emcc and C:/path/to/emcc
    # are treated the same, in particular from the POV of the sanity checks.
    restore_and_set_up()
    self.check_working(EMCC)

    # Calling the compiler via differently-cased paths should not trigger
    # a sanity check.
    new_emcc = EMCC.upper()
    self.assertNotEqual(new_emcc, EMCC)
    output = self.check_working(new_emcc)
    self.assertNotContained(SANITY_MESSAGE, output)

    # Calling with a differently-cased EM_LLVM_ROOT should also not trigger a
    # sanity check.
    new_llvm_root = config.LLVM_ROOT.upper()
    self.assertNotEqual(new_llvm_root, config.LLVM_ROOT)
    with env_modify({'EM_LLVM_ROOT': new_llvm_root}):
      output = self.check_working(EMCC)
    self.assertNotContained(SANITY_MESSAGE, output)

  def test_em_config_env_var(self):
    # emcc should be configurable directly from EM_CONFIG without any config file
    restore_and_set_up()
    create_file('main.cpp', '''
      #include <stdio.h>
      int main() {
        printf("hello from emcc with no config file\\n");
        return 0;
      }
    ''')

    wipe()
    expected = 'error: inline EM_CONFIG data no longer supported.  Please use a config file.'
    with env_modify({'EM_CONFIG': get_basic_config()}):
      self.assert_fail([EMCC, 'main.cpp', '-Wno-deprecated', '-o', 'a.out.js'], expected)

  def clear_cache(self):
    self.run_process([EMCC, '--clear-cache'])
    self.assertCacheEmpty()

  def assertCacheEmpty(self):
    if os.path.exists(cache.cachedir):
      # The cache is considered empty if it contains no files at all or just the cache.lock
      self.assertIn(os.listdir(cache.cachedir), ([], ['cache.lock']))

  def ensure_cache(self):
    self.do([EMCC, '-O2', test_file('hello_world.c')])

  def test_emcc_caching(self):
    BUILDING_MESSAGE = 'generating system library: %s'

    restore_and_set_up()
    self.clear_cache()

    # Building a file that *does* need something *should* trigger cache
    # generation, but only the first time
    for i in range(3):
      print(i)
      self.clear()
      output = self.do([EMXX, '-O' + str(i), test_file('hello_libcxx.cpp'), '-sDISABLE_EXCEPTION_CATCHING=0'])
      if i == 0:
        libname = cache.get_lib_name('libc++-debug.a')
      else:
        libname = cache.get_lib_name('libc++.a')
      # -O0 and -O1 will each build a version of libc++.a, but higher level will re-use the
      # one built at -O1.
      self.assertContainedIf(BUILDING_MESSAGE % libname, output, i < 2)
      self.assertContained('Hello, world!', self.run_js('a.out.js'))
      self.assertExists(cache.cachedir)
      self.assertExists(os.path.join(cache.cachedir, libname))

  def test_cache_clearing_manual(self):
    # Manual cache clearing
    restore_and_set_up()
    self.ensure_cache()
    self.assertExists(cache.cachedir)
    output = self.do([EMCC, '--clear-cache'])
    self.assertIn('clearing cache', output)
    self.assertIn(SANITY_MESSAGE, output)
    self.assertCacheEmpty()

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_cache_clearing_auto(self):
    # Changing LLVM_ROOT, even without altering .emscripten, clears the cache
    restore_and_set_up()
    self.ensure_cache()
    make_fake_clang(self.in_dir('fake', 'bin', 'clang'), expected_llvm_version)
    with env_modify({'EM_LLVM_ROOT': self.in_dir('fake', 'bin')}):
      self.assertExists(cache.cachedir)
      output = self.do([EMCC])
      self.assertIn('clearing cache', output)
      self.assertCacheEmpty()

  # FROZEN_CACHE prevents cache clears, and prevents building
  def test_FROZEN_CACHE(self):
    restore_and_set_up()
    self.clear_cache()
    self.ensure_cache()
    self.assertExists(cache.cachedir)
    # changing config file should not clear cache
    add_to_config('FROZEN_CACHE = True')
    self.do([EMCC])
    self.assertExists(cache.cachedir)
    # building libraries is disallowed
    output = self.do([EMBUILDER, 'build', 'libemmalloc'])
    self.assertContained('FROZEN_CACHE is set, but cache file is missing', output)

  # Test that if multiple processes attempt to access or build stuff to the
  # cache on demand, that exactly one of the processes will, and the other
  # processes will block to wait until that process finishes.
  def test_emcc_multiprocess_cache_access(self):
    restore_and_set_up()

    cache_dir_name = self.in_dir('test_cache')
    libname = cache.get_lib_name('libc.a')
    with env_modify({'EM_CACHE': cache_dir_name}):
      tasks = []
      num_times_libc_was_built = 0
      for i in range(3):
        p = self.run_process([EMCC, test_file('hello_world.c'), '-O2', '-o', f'{i}.js'], stderr=STDOUT, stdout=PIPE)
        tasks += [p]
      for p in tasks:
        print('stdout:\n', p.stdout)
        if 'generating system library: ' + libname in p.stdout:
          num_times_libc_was_built += 1

    # The cache directory must exist after the build
    self.assertExists(cache_dir_name)
    # The cache directory must contain a built libc
    self.assertExists(os.path.join(cache_dir_name, libname))
    # Exactly one child process should have triggered libc build!
    self.assertEqual(num_times_libc_was_built, 1)

  # Test that sysroot headers can be installed from a read-only
  # emscripten tree.
  @parameterized({
    '': ('0',),
    'symlink': ('1',),
  })
  def test_readonly_sysroot_install(self, symlink):
    if symlink == '1' and utils.WINDOWS:
      self.skipTest('symlink sysroot is not supported on Windows')
    restore_and_set_up()

    def make_readonly(filename):
      old_mode = stat.S_IMODE(os.stat(filename).st_mode)
      os.chmod(filename, old_mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))

    try:
      for_all_files(path_from_root('system/include'), make_readonly)

      with env_modify({'EM_CACHE': self.in_dir('test_cache'), 'EMCC_SYMLINK_SYSROOT': symlink}):
        self.run_process([EMCC, test_file('hello_world.c'), '-c'])
    finally:
      for_all_files(path_from_root('system/include'), utils.make_writable)

  @no_windows('symlink sysroot is not supported on Windows')
  def test_symlink_sysroot(self):
    restore_and_set_up()
    src = path_from_root('system/include/emscripten/_test_symlink_sysroot.h')
    self.addCleanup(delete_file, src)
    include_dir = self.in_dir('test_cache/sysroot/include/emscripten')
    dst = os.path.join(include_dir, '_test_symlink_sysroot.h')
    create_file('main.c', '''
      #include <emscripten/_test_symlink_sysroot.h>
      #include <emscripten/version.h>
      _Static_assert(VAL == EXPECTED, "stale header");
    ''')

    with env_modify({'EM_CACHE': self.in_dir('test_cache'), 'EMCC_SYMLINK_SYSROOT': '1'}):
      # Sysroot files are symlinked, except for the generated version.h.
      self.run_process([EMCC, test_file('hello_world.c'), '-c'])
      self.assertTrue(os.path.islink(os.path.join(include_dir, 'emscripten.h')))
      self.assertFalse(os.path.islink(os.path.join(include_dir, 'version.h')))

      # New headers are picked up automatically.
      create_file(src, '#define VAL 1', absolute=True)
      self.run_process([EMCC, 'main.c', '-c', '-DEXPECTED=1'])
      self.assertTrue(os.path.islink(dst))

      # Edits take effect without re-installing the sysroot.
      create_file(src, '#define VAL 2', absolute=True)
      err = self.run_process([EMCC, 'main.c', '-c', '-DEXPECTED=2'], stderr=PIPE).stderr
      self.assertNotContained('generating system headers', err)

      # Links to removed headers are cleaned up.
      delete_file(src)
      self.assert_fail([EMCC, 'main.c', '-c', '-DEXPECTED=2'], "'emscripten/_test_symlink_sysroot.h' file not found")
      self.assertFalse(os.path.lexists(dst))

    # Ports that overwrite a sysroot file must not write through the link.
    create_file('target.h', 'orig')
    create_file('new.h', 'new')
    os.symlink('target.h', 'link1.h')
    os.symlink('target.h', 'link2.h')
    ports.Ports.write_file('link1.h', 'new')
    ports.maybe_copy('new.h', 'link2.h')
    self.assertFalse(os.path.islink('link1.h') or os.path.islink('link2.h'))
    self.assertEqual(utils.read_file('target.h'), 'orig')

  @parameterized({
    '': (False, False),
    'response_files': (True, False),
    'relative': (False, True),
  })
  def test_emcc_cache_flag(self, use_response_files, relative):
    restore_and_set_up()

    if relative:
      cache_dir_name = 'emscripten_cache'
    else:
      cache_dir_name = self.in_dir('emscripten_cache')
    self.assertFalse(os.path.exists(cache_dir_name))
    args = ['--cache', cache_dir_name]
    if use_response_files:
      rsp = response_file.create_response_file(args, shared.TEMP_DIR)
      args = ['@' + rsp]

    self.run_process([EMCC, test_file('hello_world.c')] + args, stderr=PIPE)
    if use_response_files:
      os.remove(rsp)

    # The cache directory must exist after the build
    self.assertTrue(os.path.exists(cache_dir_name))
    # The cache directory must contain a sysroot
    self.assertTrue(os.path.exists(os.path.join(cache_dir_name, 'sysroot')))

  def test_emconfig(self):
    restore_and_set_up()
    create_file('custom_config', get_basic_config())

    # Make a syntax error in the original config file so that attempting to access it would fail.
    utils.write_file(EM_CONFIG, 'asdfasdfasdfasdf\n')

    # Test both relative and absolute paths to the config
    self.run_process([EMCC, '--em-config', os.path.abspath('custom_config'), *MINIMAL_HELLO_WORLD])
    self.assertContained('Hello, world!', self.run_js('a.out.js'))

    self.run_process([EMCC, '--em-config', 'custom_config', *MINIMAL_HELLO_WORLD])
    self.assertContained('Hello, world!', self.run_js('a.out.js'))

  def test_config_expandvars(self):
    restore_and_set_up()
    config_dir = self.in_dir('config_dir')
    ensure_dir(config_dir)
    cfg_file = os.path.join(config_dir, 'custom_config')
    custom_var_dir = self.in_dir('custom_var_dir')
    ensure_dir(custom_var_dir)

    extra_config = '''
FROZEN_CACHE = True
LLVM_ROOT = '$TEST_CUSTOM_ENV_VAR/llvm'
NODE_JS = ['$CFGDIR/node', '$CFGDIR/node2']
WASMER = '~/wasmer'
'''
    create_file(cfg_file, get_basic_config() + extra_config, absolute=True)

    with env_modify({'EM_CONFIG': cfg_file, 'TEST_CUSTOM_ENV_VAR': custom_var_dir, 'EM_LLVM_ROOT': None, 'EM_NODE_JS': None}):
      def get_em_config(var_name):
        out = self.run_process([EMCONFIG, var_name], stdout=PIPE).stdout.strip()
        return out

      self.assertEqual(get_em_config('LLVM_ROOT'), custom_var_dir + '/llvm')
      self.assertEqual(get_em_config('NODE_JS'), str([config_dir + '/node', config_dir + '/node2']))
      self.assertEqual(get_em_config('WASMER'), os.path.expanduser('~/wasmer'))
      self.assertEqual(get_em_config('FROZEN_CACHE'), 'True')

  def test_config_listify(self):
    restore_and_set_up()
    config_dir = self.in_dir('config_dir')
    ensure_dir(config_dir)
    cfg_file = os.path.join(config_dir, 'custom_config')

    extra_config = '''
NODE_JS = '/path/to/node with spaces'
CLOSURE_COMPILER = ['/path/to/closure', '--legacy-flag']
'''
    create_file(cfg_file, get_basic_config() + extra_config, absolute=True)

    with env_modify({'EM_CONFIG': cfg_file, 'EM_NODE_JS': None, 'EM_CLOSURE_COMPILER': None}):
      def get_em_config(var_name):
        return self.run_process([EMCONFIG, var_name], stdout=PIPE, stderr=PIPE)

      proc = get_em_config('NODE_JS')
      self.assertEqual(proc.stdout.strip(), "['/path/to/node with spaces']")

      proc = get_em_config('CLOSURE_COMPILER')
      self.assertEqual(proc.stdout.strip(), "['/path/to/closure', '--legacy-flag']")

  def test_emcc_ports(self):
    restore_and_set_up()

    # listing ports
    out = self.do([EMCC, '--show-ports'])
    self.assertContained('Available official ports:', out)
    self.assertContained('sdl2', out)
    self.assertContained('sdl2_image', out)
    self.assertContained('sdl2_net', out)

    # using ports
    RETRIEVING_MESSAGE = 'retrieving port'
    BUILDING_MESSAGE = 'generating port'

    PORTS_DIR = ports.Ports.get_dir()

    for i in (0, 1):
      self.do([EMCC, '--clear-cache'])
      print(i)
      if i == 0:
        delete_dir(PORTS_DIR)
      else:
        self.do([EMCC, '--clear-ports'])
      self.assertNotExists(PORTS_DIR)

      # Building a file that doesn't need ports should not trigger anything
      output = self.do([EMCC, test_file('hello_world_sdl.c')])
      self.assertNotContained(RETRIEVING_MESSAGE, output)
      self.assertNotContained(BUILDING_MESSAGE, output)
      self.assertNotExists(PORTS_DIR)

      def first_use():
        output = self.do([EMCC, test_file('hello_world_sdl.c'), '-sUSE_SDL=2'])
        self.assertContained(RETRIEVING_MESSAGE, output)
        self.assertContained(BUILDING_MESSAGE, output)
        self.assertExists(PORTS_DIR)

      def second_use():
        # Using it again avoids retrieve and build
        output = self.do([EMCC, test_file('hello_world_sdl.c'), '-sUSE_SDL=2'])
        self.assertNotContained(RETRIEVING_MESSAGE, output)
        self.assertNotContained(BUILDING_MESSAGE, output)

      # Building a file that need a port does trigger stuff
      first_use()
      second_use()

      # if the url doesn't match, we retrieve and rebuild
      utils.write_file(os.path.join(PORTS_DIR, 'sdl2', '.emscripten_url'), 'foo')

      first_use()
      second_use()

  @no_windows('Test relies on Unix-specific shell script')
  def test_js_engine_path(self):
    # Test that running JS commands works for all JS_ENGINES, and is not path dependent
    restore_and_set_up()

    sample_script = test_file('print_args.js')

    # Fake some JS engines
    # Note that the path contains 'd8'.
    test_path = self.in_dir('fake', 'abcd8765')
    ensure_dir(test_path)

    for engine in config.JS_ENGINES:
      delete_file(SANITY_FILE)
      engine = engine[0]
      filename = os.path.splitext(os.path.basename(engine))[0] + '_runner'
      print(filename, engine)

      test_engine_path = os.path.join(test_path, filename)
      with open(test_engine_path, 'w', encoding='utf-8') as f:
        f.write('#!/bin/sh\n')
        f.write(f'exec {engine} $@\n')
      make_executable(test_engine_path)

      out = self.run_js(sample_script, engine=[test_engine_path], args=['--foo'])

      self.assertEqual('0: --foo', out.strip())

  def test_wacky_env(self):
    restore_and_set_up()

    def build():
      return self.check_working([EMCC, *MINIMAL_HELLO_WORLD], '')

    def test():
      self.assertContained('Hello, world!', self.run_js('a.out.js'))

    print('normal build')
    with env_modify({'EMCC_FORCE_STDLIBS': None}):
      self.clear_cache()
      build()
      test()

    print('wacky env vars, these should not mess our bootstrapping')
    with env_modify({'EMCC_FORCE_STDLIBS': '1'}):
      self.clear_cache()
      build()
      test()

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_vanilla(self):
    restore_and_set_up()
    self.clear_cache()

    def make_fake(report):
      add_to_config(f'LLVM_ROOT = {self.in_dir("fake", "bin")!r}')
      # BINARYEN_ROOT needs to exist in the config, even though this test
      # doesn't actually use it.
      add_to_config(f'BINARYEN_ROOT = {self.in_dir("fake", "bin")!r}')

      make_fake_clang(self.in_dir('fake', 'bin', 'clang'), expected_llvm_version, report)
      make_fake_tool(self.in_dir('fake', 'bin', 'wasm-ld'), expected_llvm_version)

    # fake llc output

    def test_with_fake(report, expected):
      make_fake(report)
      with env_modify({'EMCC_DEBUG': '1'}):
        self.check_working([EMCC, *MINIMAL_HELLO_WORLD, '-c'], expected)

    test_with_fake('got js backend! JavaScript (asm.js, emscripten) backend', 'LLVM has not been built with the WebAssembly backend')
    delete_dir(shared.CANONICAL_TEMP_DIR)

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_llvm_add_version(self):
    restore_and_set_up()

    add_to_config(f'LLVM_ROOT = {self.in_dir("fake")!r}')

    def make_fake(version):
      print(f"fake LLVM version: {version}")
      make_fake_clang(self.in_dir('fake', f'clang-{version}'), expected_llvm_version)
      make_fake_tool(self.in_dir('fake', f'llvm-ar-{version}'), expected_llvm_version)
      make_fake_tool(self.in_dir('fake', f'llvm-nm-{version}'), expected_llvm_version)

    make_fake('9.9')
    self.assert_fail([EMCC, '-v'], 'No such file or directory')
    with env_modify({'EM_LLVM_ADD_VERSION': '9.9', 'EM_CLANG_ADD_VERSION': '9.9'}):
      self.check_working([EMCC])

  def test_required_config_settings(self):
    # with no binaryen root, an error is shown
    restore_and_set_up()

    # Remove wasm-opt from PATH so config setup cannot accidentally succeed by
    # virtue of locating it in PATH.
    env = os.environ.copy()
    env['PATH'] = path_without_tool(env['PATH'], 'wasm-opt')

    add_to_config('BINARYEN_ROOT = ""')
    self.check_working([EMCC, test_file('hello_world.c')], f'BINARYEN_ROOT is set to empty value in {EM_CONFIG}', env=env)

    add_to_config('del BINARYEN_ROOT')
    self.check_working([EMCC, test_file('hello_world.c')], f'BINARYEN_ROOT not set in config ({EM_CONFIG}), and `wasm-opt` not found in PATH', env=env)

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_empty_config(self):
    restore_and_set_up()
    make_fake_tool(self.in_dir('fake', 'wasm-opt'), 'foo')
    make_fake_clang(self.in_dir('fake', 'clang'), expected_llvm_version)
    make_fake_tool(self.in_dir('fake', 'llvm-ar'), expected_llvm_version)
    make_fake_tool(self.in_dir('fake', 'llvm-nm'), expected_llvm_version)
    utils.write_file(EM_CONFIG, '')
    with env_modify({'PATH': self.in_dir('fake') + os.pathsep + os.environ['PATH']}):
      self.check_working([EMCC])

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_missing_config(self):
    restore_and_set_up()
    make_fake_tool(self.in_dir('fake', 'wasm-opt'), 'foo')
    make_fake_clang(self.in_dir('fake', 'clang'), expected_llvm_version)
    make_fake_tool(self.in_dir('fake', 'llvm-ar'), expected_llvm_version)
    make_fake_tool(self.in_dir('fake', 'llvm-nm'), expected_llvm_version)
    delete_file(EM_CONFIG)
    with env_modify({'PATH': self.in_dir('fake') + os.pathsep + os.environ['PATH']}):
      self.check_working([EMCC])

  def test_embuilder_force(self):
    restore_and_set_up()
    self.do([EMBUILDER, 'build', 'libemmalloc'])
    # Second time it should not generate anything
    self.assertNotContained('generating system library', self.do([EMBUILDER, 'build', 'libemmalloc']))
    # Unless --force is specified
    self.assertContained('generating system library', self.do([EMBUILDER, 'build', 'libemmalloc', '--force']))

  def test_embuilder_force_port(self):
    restore_and_set_up()
    self.do([EMBUILDER, 'build', 'zlib'])
    # Second time it should not generate anything
    self.assertNotContained('generating port', self.do([EMBUILDER, 'build', 'zlib']))
    # Unless --force is specified
    self.assertContained('generating port', self.do([EMBUILDER, 'build', 'zlib', '--force']))

  def test_embuilder_auto_tasks(self):
    restore_and_set_up()
    self.assertContained('Building targets: zlib', self.do([EMBUILDER, 'build', 'zlib', 'MINIMAL']))
    # Second time it should not generate anything
    self.assertNotContained('generating port', self.do([EMBUILDER, 'build', 'zlib']))
    self.assertNotContained('generating system library', self.do([EMBUILDER, 'build', 'libemmalloc']))
    # Unless --force is specified
    self.assertContained('Building targets: zlib', self.do([EMBUILDER, 'build', 'zlib', 'MINIMAL', '--force']))

  def test_embuilder(self):
    restore_and_set_up()
    # the --lto flag makes us build LTO libraries
    self.clear_cache()
    self.run_process([EMBUILDER, 'build', 'libemmalloc'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten'))
    self.clear_cache()
    self.run_process([EMBUILDER, 'build', 'libemmalloc', '--lto'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'lto'))

  def test_embuilder_wildcards(self):
    restore_and_set_up()
    glob_match = os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'libemmalloc*.a')
    self.run_process([EMBUILDER, 'clear', 'libemmalloc*'])
    self.assertFalse(glob.glob(glob_match))
    self.run_process([EMBUILDER, 'build', 'libemmalloc*'])
    self.assertGreater(len(glob.glob(glob_match)), 3)

  def test_embuilder_with_use_port_syntax(self):
    restore_and_set_up()
    self.run_process([EMBUILDER, 'build', 'sdl2_image:formats=png,jpg', '--force'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'libSDL2_image-jpg-png.a'))
    self.assertContained('error building port `sdl2_image:formats=invalid` | invalid is not a supported format', self.do([EMBUILDER, 'build', 'sdl2_image:formats=invalid', '--force']))

  def test_embuilder_external_ports_simple(self):
    restore_and_set_up()
    simple_port_path = test_file("other/ports/simple.py")
    # embuilder handles external port target that ends with .py
    self.run_process([EMBUILDER, 'build', f'{simple_port_path}', '--force'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'lib_simple.a'))

  def test_embuilder_external_ports(self):
    # embuilder handles external port target that contains port options
    restore_and_set_up()
    external_port_path = test_file("other/ports/external.py")
    self.run_process([EMBUILDER, 'build', f'{external_port_path}:value1=12:value2=36', '--force'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'lib_external.a'))

  def test_embuilder_external_ports_options(self):
    # embuilder handles external port target that contains port options (influences library name,
    # like sdl2_image:formats=png)
    restore_and_set_up()
    external_port_path = test_file("other/ports/external.py")
    self.run_process([EMBUILDER, 'build', f'{external_port_path}:dependency=sdl2', '--force'])
    self.assertExists(os.path.join(config.CACHE, 'sysroot', 'lib', 'wasm32-emscripten', 'lib_external-sdl2.a'))

  def test_embuilder_transitive_pic(self):
    restore_and_set_up()
    self.run_process([EMBUILDER, 'clear', 'sdl2*'])
    self.run_process([EMBUILDER, '--pic', 'clear', 'sdl2*'])
    self.run_process([EMCC, '-sMAIN_MODULE=2', '-sUSE_SDL=2', '-sUSE_SDL_GFX=2', test_file('hello_world.c')])

  @no_windows('Test relies on Unix-specific make_fake_tool')
  def test_binaryen_version(self):
    restore_and_set_up()
    add_to_config('BINARYEN_ROOT = "' + self.in_dir('fake') + '"')

    make_fake_tool(self.in_dir('fake', 'bin', 'wasm-opt'), 'foo')
    self.check_working([EMCC, test_file('hello_world.c'), '-O2'], 'error parsing binaryen version (wasm-opt version foo). Please check your binaryen installation')

    make_fake_tool(self.in_dir('fake', 'bin', 'wasm-opt'), '70')
    self.check_working([EMCC, test_file('hello_world.c'), '-O2'], 'unexpected binaryen version: 70 (expected ')

    make_fake_tool(self.in_dir('fake', 'bin', 'wasm-opt'), str(building.EXPECTED_BINARYEN_VERSION))
    output = self.do([EMCC, test_file('hello_world.c'), '-O2'])
    self.assertNotContained('unexpected binaryen version', output)

    # We have a special exception for the emscripten-release buildbot where we also allow EXPECTED_BINARYEN_VERSION + 1
    make_fake_tool(self.in_dir('fake', 'bin', 'wasm-opt'), str(building.EXPECTED_BINARYEN_VERSION + 1))
    if 'BUILDBOT_BUILDNUMBER' in os.environ:
      output = self.do([EMCC, test_file('hello_world.c'), '-O2'])
      self.assertNotContained('unexpected binaryen version', output)
    else:
      self.check_working([EMCC, test_file('hello_world.c'), '-O2'], 'unexpected binaryen version')

  def test_bootstrap(self):
    restore_and_set_up()
    self.run_process([EMCC, test_file('hello_world.c')])

    # Touching package.json should cause compiler to fail with bootstrap message
    Path(utils.path_from_root('package.json')).touch()
    expected = 'emcc: error: emscripten setup is not complete ("npm packages" is out-of-date). Run `bootstrap.py` to update'
    self.assert_fail([EMCC, test_file('hello_world.c')], expected)

    # Running bootstrap.py should fix that
    self.run_process([sys.executable, utils.path_from_root('bootstrap.py')])

    # Now the compiler should work again
    self.run_process([EMCC, test_file('hello_world.c')])

  # Verify that running bootstrap.py in a first-time run scenario should not
  # cause an exception. (A first time run scenario is before .emscripten, env.
  # vars nor PATH has been configured)
  def test_bootstrap_without_em_config(self):
    # Remove all environment variables that might help config.py to locate Emscripten tools.
    env = os.environ.copy()
    for e in ['LLVM_ROOT', 'EMSDK_NODE', 'EMSDK_PYTHON', 'EMSDK', 'EMSCRIPTEN', 'BINARYEN_ROOT', 'EMCC_SKIP_SANITY_CHECK', 'EM_CONFIG']:
      env.pop(e, None)

    # Remove from PATH every directory that contains clang.exe so that bootstrap.py cannot
    # accidentally succeed by virtue of locating tools in PATH.
    env['PATH'] = path_without_tool(env['PATH'], 'clang')

    # Running bootstrap.py should not fail
    self.run_process([sys.executable, utils.path_from_root('bootstrap.py')], env=env)

  # Verify that if user specifies a relative path to Python executable, then
  # Emscripten is still able to build.
  def test_emcc_with_relative_python_path(self):
    restore_and_set_up()
    # Clear the cache, since rebuilding the cache has been observed to fail
    # if Python path is specified as relative.
    self.clear_cache()

    try:
      relative_python = os.path.relpath(os.environ.get('EMSDK_PYTHON'), os.getcwd())
    except ValueError:
      self.skipTest('Python and Emscripten are located on different drives, cannot run this test.')

    relative_python_escaped = relative_python.replace("\\", "\\\\")
    add_to_config(f'PYTHON = "{relative_python_escaped}"')

    env = os.environ.copy()
    env['EMSDK_PYTHON'] = relative_python

    output = self.do([EMCC, test_file('hello_world.c')], env=env)
    self.assertNotContained('error', output)
    self.assertExists('a.out.js')

  def test_emcc_javascript_compilation_caching(self):
    restore_and_set_up()

    # Create a separate temporary cache folder to avoid dirtying or reading from the default cache.
    test_cache_dir = self.in_dir('test_cache')
    js_output_cache_dir = os.path.join(test_cache_dir, 'js_output')

    def js_cache_files():
      if not os.path.exists(js_output_cache_dir):
        return []
      return sorted([f for f in os.listdir(js_output_cache_dir) if f.endswith('.js')])

    def js_cache_size():
      return len(js_cache_files())

    with env_modify({'EM_CACHE': test_cache_dir}):
      # 1. First compile. Cache-miss: should compile and populate the cache.
      self.run_process([EMCC, test_file('hello_world.c'), '-O2', '-o', 'out.js'])
      self.assertExists(js_output_cache_dir)

      self.assertEqual(js_cache_size(), 1, f'Expected 1 cached JS file, found: {js_cache_files()}')

      cached_file_path = os.path.join(js_output_cache_dir, js_cache_files()[0])
      initial_mtime = os.path.getmtime(cached_file_path)

      # 2. Second compile. Cache-hit: mtime of cache file should remain strictly identical (not overwritten).
      self.run_process([EMCC, test_file('hello_world.c'), '-O2', '-o', 'out.js'])

      self.assertEqual(js_cache_size(), 1)
      self.assertEqual(os.path.getmtime(cached_file_path), initial_mtime, 'Cache was overwritten on second compile (expected a cache hit)')

      # 3. Third compile with custom user library. Cache-bypass: should not add any cache entries.
      create_file('my_lib.js', 'addToLibrary({ my_custom_symbol: () => {} });')
      self.run_process([EMCC, test_file('hello_world.c'), '-O2', '--js-library=my_lib.js', '-o', 'out.js'])

      self.assertEqual(js_cache_size(), 1, 'Cache entry was incorrectly created for custom JS library compile')

      # 4. Fourth compile with a changed compiler option. Distinct Cache Entry: should generate a second cache entry.
      self.run_process([EMCC, test_file('hello_world.c'), '-O2', '-sASSERTIONS=1', '-o', 'out.js'])

      self.assertEqual(js_cache_size(), 2, f'Expected 2 cached JS files after compiling with different options, found: {js_cache_files()}')
