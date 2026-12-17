#!/usr/bin/env python3
# Copyright 2021 The Emscripten Authors.  All rights reserved.
# Emscripten is available under two separate licenses, the MIT license and the
# University of Illinois/NCSA Open Source License.  Both these licenses can be
# found in the LICENSE file.

"""emld - emscripten linker.

emld is a drop-in replacement for a link such as ld or wasm-ld.

See emld --help for details.
"""

import logging
import sys
import time

from tools import cmdline, link
from tools.cmdline import COMPILE_AND_LINK_FLAGS
from tools.response_file import substitute_response_files
from tools.settings import default_setting
from tools.toolchain_profiler import ToolchainProfiler  # ruff: ignore[unused-import]
from tools.utils import exit_with_error

logger = logging.getLogger('emld')


def parse_args_emld(args):
  """Parse additional linker-specific arguments.

  In addition to the normal emcc arguments parsing from cmdline.py,
  we need to parse additional linker-specific argument that can come
  from either the clang driver or directly from the user.
  """
  newargs = []
  skip = False
  for i, arg in enumerate(args):
    if skip:
      skip = False
      continue
    if arg == '-m':
      if i + 1 >= len(args):
        exit_with_error("option '-m' requires an argument")
      arch = args[i + 1]
      skip = True
    elif arg in {'-mwasm32', '-mwasm64'}:
      arch = arg.removeprefix('-m')
    else:
      newargs.append(arg)
      continue
    if arch == 'wasm64':
      default_setting('MEMORY64', 1)
    elif arch != 'wasm32':
      exit_with_error(f'unsupported architecture: {arch}')
  return newargs


def is_wasm_ld_arg(arg):
  ignore_prefixes = ['-O', '-g', '-flto', '-o', '-W']

  if arg in COMPILE_AND_LINK_FLAGS:
    return False

  if any(arg.startswith(p) for p in ignore_prefixes):
    return False

  return True


def run(argv):
  ## Process argument and setup the compiler
  try:
    args = substitute_response_files(argv[1:])
  except OSError as e:
    exit_with_error(e)
  args = parse_args_emld(args)
  newargs = cmdline.parse_arguments(args)
  wasm_ld_args = [a for a in newargs if is_wasm_ld_arg(a)]
  return link.run(wasm_ld_args)


def main(args):
  # shared.DEBUG = True
  start_time = time.time()
  ret = run(args)
  logger.debug('total time: %.2f seconds', (time.time() - start_time))
  return ret


if __name__ == '__main__':
  try:
    sys.exit(main(sys.argv))
  except KeyboardInterrupt:
    logger.warning('KeyboardInterrupt')
    sys.exit(1)
