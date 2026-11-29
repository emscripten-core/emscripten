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


# Import test_posixtest here to match Windows pickling vs Unix fork
# behavior. Forking shares the posix test classes across python children,
# but Windows pickling doesn't, so needs a manual import.
import test_posixtest  # ruff: ignore[unused-import]
