# Contributing to plugdata

Thanks for helping out. Small fixes that address currently open issues are
especially welcome.

## Pull requests

- Target the `develop` branch (the default branch). `main` is for releases
  and is not kept up to date with development.
- Keep a pull request focused on a single issue or fix. Small changes are
  the easiest to review and land.
- Say what problem the change solves and how you verified it (build
  configuration, tests you ran locally).
- Maintainers may make small adjustments before landing a fix. A pull
  request can therefore be closed with the fix landed directly on
  `develop`; check the linked issue before assuming it was rejected.

For design-heavy changes, see [HowToDiscussDesign.txt](HowToDiscussDesign.txt)
first. User-facing documentation lives in the
[wiki](https://github.com/plugdata-team/plugdata/wiki) and at
[plugdata.org](https://plugdata.org/documentation), not in this repository.

## Building

See the [Build section in README.md](README.md#build) for the full
instructions. The parts that are easy to miss:

- Clone with submodules: `git clone --recursive ...`
- Python 3 is required by the CMake configuration.
- CMake 3.21 or later is needed for the CLAP plugin builds.
- CI builds with Ninja on all platforms. `-DQUICK_BUILD=1` skips the
  slowest objects, and building the `plugdata_standalone` target is usually
  enough for iterating on a fix.

## Tests

CI only builds on push; it does not run the test suite, so please run the
tests relevant to your change locally and mention what you ran.

Configure with `-DENABLE_TESTING=1`, build and launch the standalone app:
opening the editor runs the suite. Use `PLUGDATA_TEST_FILTER` to select
tests by name (comma-separated, case-insensitive substrings), e.g.:

```
$env:PLUGDATA_TEST_FILTER = "Command Input"
```

Not every small fix needs a test. Tests are most valuable for error-prone
code, complex interactions with other systems, or data-loss paths. If a
test only exists for code coverage, it belongs in `CoverageSweepTest`
rather than a new test file per fix; otherwise prefer extending the
existing test file for the area you touched.

## Code and comments

Match the surrounding code style; there is a `.clang-format` in the repo
root.

Use comments only for code that is not self-explanatory. A good comment is
short and states the constraint or reason a reader needs, for example:

```cpp
// Don't pop up the on-screen keyboard as soon as the dialog appears
// Use reciprocal factors for opposite zoom directions, clamp to prevent div-by-zero and sign flips
```

Comments should not narrate what changed, why a change was made, or mention
issue numbers.

Prefer extending an existing component over adding a new parallel one
(a small helper in place is fine). When a change affects one surface such
as search, check that similar surfaces (Object Browser, Deken, Settings,
Patch Store) behave consistently.

Contributions written with LLM tools are fine as long as they solve the
problem. The author is responsible for checking that the produced code is
correct and well-written, not just that it compiles.

## License and conduct

The source code in this repository is GPL-3.0 (see [LICENSE](LICENSE));
there is no CLA. By contributing you agree to the
[Code of Conduct](CODE_OF_CONDUCT.md).
