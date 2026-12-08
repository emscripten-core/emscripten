"""See test_posixtest.py.

This class is only in its own file so that we can
run the non-browser versions in parallel.

Currently only entire modules can be marked as
parallel.
"""

from browser_common import BrowserCore


class posixtest_browser(BrowserCore):
  """Run the suite in the browser (serially).

  This class get populated dynamically below.
  """


# The test methods of posixtest_browser are added by test_posixtest.py. When
# tests are run in parallel, the test runner uses `multiprocessing` to send
# them to worker processes. With the 'fork' start method the workers inherit
# those methods from the parent process, but with the 'spawn' and 'forkserver'
# start methods (the default on Windows and macOS, and on Linux since Python
# 3.14) each worker unpickles its tests in a fresh interpreter, which only
# imports this module. Import test_posixtest here so that the methods exist
# there too.
import test_posixtest  # ruff: ignore[unused-import]
