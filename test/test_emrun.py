# Copyright 2026 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

import argparse
import os
import re
import shlex
import subprocess
import urllib.error
import urllib.request
from subprocess import PIPE, STDOUT

from browser_common import DEFAULT_BROWSER_DATA_DIR, BrowserCore, get_browser, has_browser
from common import (
  EMCC,
  EMRUN,
  WINDOWS,
  RunnerCore,
  create_file,
  force_delete_dir,
  path_from_root,
  read_file,
  test_file,
)
from decorators import also_with_pthreads, parameterized

from emrun import remove_tree


class emrun(RunnerCore):
  emrun_proc = None

  def tearDown(self):
    if self.emrun_proc:
      print('Terminating emrun server')
      self.emrun_proc.terminate()
      self.emrun_proc.communicate()
      self.emrun_proc = None
    super().tearDown()

  def start_emrun(self, args, **kwargs):
    """Start an emrun subprocess and ensure it is terminated in tearDown."""
    assert self.emrun_proc is None
    kwargs.setdefault('stdout', PIPE)
    kwargs.setdefault('stderr', STDOUT)
    cmd = [EMRUN, '--timeout', '30'] + args
    print(f'Starting emrun: {shlex.join(cmd)}')
    self.emrun_proc = subprocess.Popen(cmd, text=True, encoding='utf-8', **kwargs)
    return self.emrun_proc

  def test_emrun_info(self):
    if not has_browser():
      self.skipTest('need a browser')
    result = self.run_process([EMRUN, '--system-info', '--browser_info'], stdout=PIPE).stdout
    assert 'CPU' in result
    assert 'Browser' in result
    assert 'Traceback' not in result

    result = self.run_process([EMRUN, '--list-browsers'], stdout=PIPE).stdout
    assert 'Traceback' not in result

  def test_no_browser(self):
    # Test --no-browser mode where we have to take care of launching the browser ourselves
    # and then killing emrun when we are done.
    if not has_browser():
      self.skipTest('need a browser')

    self.run_process([EMCC, test_file('test_emrun.c'), '--emrun', '-o', 'hello_world.html'])
    proc = self.start_emrun(['--no-browser', '.', '--port=3333'])
    if get_browser():
      url = 'http://localhost:3333/hello_world.html?argv0'
      print(f'Starting browser to {url}')
      BrowserCore.browser_open(url)
      try:
        stdout = proc.stdout.read()
        self.assertContained('Dumping out file', stdout)
      finally:
        print('Terminating browser')
        BrowserCore.browser_terminate()

  @parameterized({
    'default': ([], '127.0.0.1'),
    'public': (['--public'], '0.0.0.0'),
    'hostname': (['--hostname', '0.0.0.0'], '0.0.0.0'),
    # When both --public and --hostname are passed, the last one takes effect.
    'public_then_hostname': (['--public', '--hostname', '127.0.0.1'], '127.0.0.1'),
    'hostname_then_public': (['--hostname', '127.0.0.1', '--public'], '0.0.0.0'),
    # --android implies --public, unless --hostname is given.
    'android': (['--android'], '0.0.0.0'),
    'android_hostname': (['--android', '--hostname', '127.0.0.1'], '127.0.0.1'),
    # With --android-tunnel the device connects via localhost.
    'android_tunnel': (['--android-tunnel'], '127.0.0.1'),
  })
  def test_hostname(self, args, expected_host):
    # Verify which network interface the emrun web server listens on. This does
    # not need a browser or an Android device.
    create_file('app.html', 'page')
    env = os.environ.copy()
    if '--android' in args or '--android-tunnel' in args:
      # --android requires adb in PATH. Put a stub adb there that does nothing.
      os.mkdir('fake_adb')
      if WINDOWS:
        create_file('fake_adb/adb.bat', '@exit /b 0\n')
      else:
        create_file('fake_adb/adb', '#!/bin/sh\nexit 0\n')
        os.chmod('fake_adb/adb', 0o755)
      env['PATH'] = self.in_dir('fake_adb') + os.pathsep + env['PATH']
    proc = self.start_emrun(['--no-browser', '--verbose', '--port', '0'] + args + [self.in_dir('app.html')], env=env)
    host = None
    for line in proc.stdout:
      print(line, end='')
      m = re.search(r'Starting web server: http://([^:/]+):\d+/', line)
      if m:
        host = m.group(1)
        break
    self.assertEqual(host, expected_host)

  def test_remove_tree(self):
    # emrun uses remove_tree() to delete its temporary Firefox profile.
    os.makedirs('profile/subdir')
    create_file('profile/prefs.js', '')
    create_file('profile/subdir/readonly', '')
    os.chmod('profile/subdir/readonly', 0o444)
    remove_tree('profile')
    self.assertNotExists('profile')

  def test_program_arg_separator(self):
    # Verify that trying to pass argument to the page without the `--` separator will
    # generate an actionable error message
    err = self.expect_fail([EMRUN, '--foo'])
    self.assertContained('error: unrecognized arguments: --foo', err)
    self.assertContained('remember to add `--` between arguments', err)

  @also_with_pthreads
  @parameterized({
    '': ([],),
    'zero_port': (['--port', '0'],),
    'private_browsing': (['--private_browsing'],),
    'dump_dir': (['--dump_out_directory=foo_bar'],),
    'dump_dir_with_spaces': (['--dump_out_directory', 'other dir/multiple'],),
  })
  def test_emrun(self, args):
    self.emcc('test_emrun.c', ['--emrun', '-o', 'test_emrun.html'])
    if not has_browser():
      self.skipTest('need a browser')

    # We cannot run emrun from the temp directory the suite will clean up afterwards, since the
    # browser that is launched will have that directory as startup directory, and the browser will
    # not close as part of the test, pinning down the cwd on Windows and it wouldn't be possible to
    # delete it. Therefore switch away from that directory before launching.
    os.chdir(path_from_root())

    # emrun tests may run in parallel processes, so each test case should use a unique port number
    # to avoid port address already in use errors.
    port = '6939'
    if '-pthread' in self.cflags:
      port = '6940'

    args_base = ['--safe_firefox_profile',
                 '--kill-exit', '--port', port, '--verbose',
                 '--log-stdout', self.in_dir('stdout.txt'),
                 '--log-stderr', self.in_dir('stderr.txt')]

    if get_browser() is not None:
      # If EMTEST_BROWSER carried command line arguments to pass to the browser,
      # (e.g. "firefox -profile /path/to/foo") those can't be passed via emrun,
      # so strip them out.
      browser_cmd = shlex.split(get_browser())
      browser_path = browser_cmd[0]
      args_base += ['--browser', browser_path]
      browser_args = browser_cmd[1:]
      if 'firefox' in browser_path and ('-profile' in browser_args or '--profile' in browser_args):
        # emrun uses its own -profile, strip it out
        parser = argparse.ArgumentParser(add_help=False) # otherwise it throws with -headless
        parser.add_argument('-profile')
        parser.add_argument('--profile')
        browser_args = parser.parse_known_args(browser_args)[1]
      elif 'chrome' in browser_path.lower():
        # Run Chrome in a new profile directory of its own. Otherwise Chrome
        # uses the default profile of the user, which all the Chrome versions
        # on the system share, and an older Chrome crashes at startup if a
        # newer Chrome has used that profile.
        profile_dir = f'{DEFAULT_BROWSER_DATA_DIR}-emrun-{port}'
        force_delete_dir(profile_dir)
        browser_args.append(f'--user-data-dir={profile_dir}')
      if browser_args:
        args_base += ['--browser_args', ' ' + shlex.join(browser_args)]

    args = args_base + args + [self.in_dir('test_emrun.html'), '--', '1', '2', '--3', 'escaped space', 'with_underscore']
    proc = self.start_emrun(args)
    print(proc.stdout.read(), end='')
    self.assertEqual(proc.wait(), 100)
    dump_dir = 'dump_out'
    if '--dump_out_directory' in args:
      dump_dir = 'other dir/multiple'
    elif '--dump_out_directory=foo_bar' in args:
      dump_dir = 'foo_bar'
    self.assertExists(self.in_dir(f'{dump_dir}/test.dat'))
    self.assertExists(self.in_dir(f'{dump_dir}/heap.dat'))
    self.assertExists(self.in_dir(f'{dump_dir}/nested/with space.dat'))
    stdout = read_file(self.in_dir('stdout.txt'))
    stderr = read_file(self.in_dir('stderr.txt'))
    self.assertContained('argc: 6', stdout)
    self.assertContained('argv[3]: --3', stdout)
    self.assertContained('argv[4]: escaped space', stdout)
    self.assertContained('argv[5]: with_underscore', stdout)
    self.assertContained('Hello, world!', stdout)
    self.assertContained('Testing ASCII characters: !"$%&\'()*+,-./:;<=>?@[\\]^_`{|}~', stdout)
    self.assertContained('Testing char sequences: %20%21 &auml;', stdout)
    self.assertContained('hello, error stream!', stderr)

  def test_file_dump_outside_dump_out_directory(self):
    # Verify that emrun refuses file dump POSTs that would write outside the dump
    # out directory. This does not need a browser: the POST is sent directly.
    os.makedirs('serve')
    create_file('serve/app.html', '')
    proc = subprocess.Popen([EMRUN, '--no-browser', '--port', '0', 'serve/app.html'],
                            stdout=PIPE, stderr=subprocess.STDOUT, text=True)
    try:
      for line in proc.stdout:
        if m := re.search(r'Now listening at http://[^:]+:(\d+)/', line):
          break
      with self.assertRaises(urllib.error.HTTPError) as e:
        urllib.request.urlopen(f'http://127.0.0.1:{m[1]}/?file=../escaped.dat', data=b'DATA')
      self.assertEqual(e.exception.code, 403)
      self.assertNotExists('serve/escaped.dat')
    finally:
      proc.terminate()
      print(proc.communicate()[0])
