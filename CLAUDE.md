# Reviewnicorn

A Qt 6 / C++20 / QML desktop app for reviewing GitHub pull requests. See README.md for the layout, how to build, and the
environment variables for running against a fixture and taking window snapshots.

## Building here

`./dev build`, `./dev test`, `./dev` (run) and `./dev demo` (made-up pull request, no GitHub or Claude).
The host has no Qt headers or CMake, so the script runs itself in the distrobox container
`reviewnicorn-build`; other commands that need Qt go through `distrobox enter reviewnicorn-build -- ...`.
`./dev` and `./dev demo` open a window on the user's screen: for checking the interface yourself, use a
virtual display as below.

To look at the interface, run under `xvfb-run` with `REVIEWNICORN_MOCK`, `REVIEWNICORN_DATA_DIR` and
`REVIEWNICORN_SNAPSHOT` set (README.md), then read the PNG. `xdotool` in the container can click and
scroll. Test with the default renderer (`LIBGL_ALWAYS_SOFTWARE=1`) as well as `QT_QUICK_BACKEND=software`:
they differ (see DiffView::updatePaintNode).

## Conventions

- Coroutines (`src/core/task.h`): take parameters by value, never make a capturing lambda a coroutine, and
  never `co_await` inside a `catch` block (keep the failure in a variable and handle it after).
- C++ types reach QML through `main.cpp`, under the module `Reviewnicorn.Core`: singletons `App`, `Prefs`,
  `Theme`, `Helpers`; the item `DiffView`. Every QML file imports it.
- Lists that change go to QML as a `VariantListModel` (one role, `item`, a map with an `id`), so delegates
  survive updates. A delegate that declares `required property var item` must not be a `Loader`, which has
  an `item` of its own.
- `font.pixelSize` takes whole numbers. `Tip` (tooltip) may be placed in a Row or Column.
- Actions that wait on GitHub take a JavaScript callback as their last argument, called with whether it worked.
- `GitHub::shared()` fetches and keeps read-only answers on disk; `GitHub::cached()` answers only from there.
  A new read goes through `send()` like the rest and is cached for free. `PRStore::show()` runs once on
  each: anything that acts on a pull request (starting the AI, the merge box) must check `stale` first.
- GitHub's HTML is shown with `RichText` (`src/app/richtext.cpp`, wrapped by `HtmlText.qml`): litehtml
  (`third_party/litehtml`, a pinned copy) lays it out under GitHub's stylesheet
  (`resources/github-markdown-*.css`). A styling problem is fixed in the short block of CSS overrides in
  `gitHubStyles()`, not by drawing things by hand. `<details>` folding is done on the HTML beforehand
  (`Html::fold`). Don't copy from Qt's `qlitehtml`: it is GPL.
- Claude's answers in Ask Claude are Markdown: `Helpers.markdownHtml()` (md4c, `third_party/md4c`) turns
  them into HTML for an `HtmlText`. `REVIEWNICORN_MOCK_ANSWER=<file>` answers without running Claude.
- A pull request in a stack merges through `GitHub::mergeStack()` (REST `merge-async`), never the ordinary
  merge, which GitHub refuses for stacks. `scripts/make-fixture.py --stack` gives the demo a stack.
- The app icon is drawn by `scripts/make-icon.py`, which writes the SVG, the PNG and the macOS `.icns`.
- Changes the reader makes (resolve, reply, comment, edit, delete, react) are drawn before GitHub answers:
  `PRStore::change()` with one of the `apply…` helpers, then the request, then a reload or a revert.
  `REVIEWNICORN_MOCK_DELAY=1500` with the demo shows the in-between state.
- The prompts given to Claude are in `src/core/prompts.cpp`; bump the matching `promptVersion` when changing one.
