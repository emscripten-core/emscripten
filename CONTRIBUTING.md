# Contributing

See the web site for more information about contributing to Emscripten:

* [Contribution section on site][contributing_site]
* [Developer's Guide][developers_guide]

For maintainer and project processes (landing PRs, releases, updating the
website, updating LLVM/musl, and deprecating features), see
[`docs/process.md`](docs/process.md).

## Pull Requests

 * Add a `[prefix]` to the start of the PR title to signify the subsystem or
   area that the PR targets, e.g. `[test] Update foo test` or `[ports] Fix
   zlib port`.
 * Add `NFC` to the end of the PR title for Non-Functional Changes (i.e.,
   changes that do not add/modify functionality, such as internal refactoring).
 * Almost all PRs should be accompanied by some kind of test (see [Writing
   Tests](#writing-tests)).

## Writing Tests

See [Emscripten Test Suite][test_suite] for information on how to get started
running tests.

 * For bug fixes, try to update an existing test rather than adding a new one.
 * The majority of tests live in `test_other.py` and `test_core.py`.  The
   difference between these is that tests in `test_core.py` are testing under
   many different combinations of settings, and so each test added there is
   the equivalent of adding ~10 new tests to `test_other.py`.
 * Prefer black box testing where possible (i.e. test the compiler using its
   public command line interface).
 * For C/C++ tests longer than a few lines, prefer separate source files over
   inline C/C++ within python.
 * C/C++ should use `assert` internally to check expectations and should return
   0 from their `main` function.
 * Avoid adding the `static` keyword to top-level functions and variables.
   Omitting `static` reduces visual noise.
 * For regression tests, try to minimize and understand the reproducer so that
   a minimal test can be created.
 * For simple tests, always prefer C over C++ since it comes with less baggage
   (i.e. it minimizes the scope of the system under test) and can be compiled
   very fast.
 * When using `@parameterized`, make the first (default) variant key an empty
   string (`''`) where possible.
 * Prefer passing compiler/linker flags via inline `cflags=` arguments to test
   methods (e.g. `do_runf(..., cflags=[...])`) rather than calling
   `self.set_setting(...)` or mutating `self.cflags`.
 * When testing changes to system libraries, remember to rebuild the libraries
   you touch (e.g. using `./embuilder`) before running tests (or use `emcc
   --clear-cache` as a blunt implement for forcing a rebuild of all libraries).

## Coding Style

### C/C++ Code

When writing new C/C++ in emscripten follow the LLVM style (as does binaryen).
You can use `clang-format` to automatically format new code (and `git
clang-format origin/main` to format just the lines you are changing).
See [`.clang-format`][clang-format] for more details.

When editing third party code such (e.g. musl, libc++) follow the upstream
conventions.

### JavaScript Code

We use the same LLVM-based style as for C/C++.  Sadly, `clang-format` doesn't
always work well with our library code since it can use custom macros and
pre-processor.  See [`.clang-format`][clang-format] for more details.

### Python Code

We generally follow the pep8 standard with the major exception that we use 2
spaces for indentation.  `ruff` is run on all PRs to ensure that Python code
conforms to this style.  See [`pyproject.toml`][pyproject.toml] for more details.

#### Static Type Checking

We are beginning to use python3's type annotation syntax, along with the `mypy`
tool to check python types statically.  See the `[tool.mypy]` section of
[`pyproject.toml`][pyproject.toml] for more details.

The goal is to one day check all type by running `mypy` with
`--disallow-untyped-defs`, but this is happening incrementally over time.

[contributing_site]: https://emscripten.org/docs/contributing/contributing.html
[developers_guide]: https://emscripten.org/docs/contributing/developers_guide.html
[test_suite]: https://emscripten.org/docs/getting_started/test-suite.html
[clang-format]: https://github.com/emscripten-core/emscripten/blob/main/.clang-format
[pyproject.toml]: https://github.com/emscripten-core/emscripten/blob/main/pyproject.toml
