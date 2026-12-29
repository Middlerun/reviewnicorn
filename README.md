# Reviewnicorn

*A better way to do manual code reviews*

Reviewnicorn is a desktop app for reviewing GitHub pull requests, with AI assistance to help you understand
the changes. It runs on Linux, Windows and macOS.

An AI pass (via the `claude` CLI) analyses the changes to help explain them:

- Each file gets a one-line summary of the changes
- Files are categorised by how significant the changes are: Risky, Important, Routine or Trivial
- Changed files are grouped into the logical changes the pull request is made of, which you can review
  one at a time
- Sticky notes are added to lines that are particularly worth a look

Integration with Claude and GitHub is done via their CLIs, so no extra auth is needed in-app.

![The Files changed tab of a pull request: files grouped into three logical changes, each file with a one-line summary and marked Risky, Important, Routine or Trivial](docs/screenshot.png)

## What it needs

The app is built with Qt 6: C++20 for the logic, Qt Quick (QML) for the interface.

To build: CMake 3.21+, a C++20 compiler, and Qt 6.7 or later with the Core, Network, Gui, Qml, Quick,
QuickControls2, Svg and Test modules.

To run, on the `PATH`:

- `gh`, signed in (`gh auth login`). The app takes its GitHub token from it.
- `git`, for the clones the AI reads.
- `claude` (Claude Code), signed in. Without it the app still works as a reviewer; only the summaries,
  groups, notes and Ask Claude are missing.

## Build and run

One script does everything, the same way on Linux and macOS:

    ./dev setup     # once: Homebrew's qt, cmake, ninja and gh on macOS; on a Linux desktop with no Qt to
                    # build against (Bazzite, Silverblue), a distrobox container that has them
    ./dev           # build what changed and run (`./dev run -pr owner/repo#123` opens a pull request)
    ./dev demo      # run on a made-up pull request: no GitHub, no Claude, separate settings
    ./dev test      # build and run the tests
    ./dev build     # just build
    ./dev clean     # delete the build folder

While the app runs from `./dev`, saving a file in `qml/` reloads the interface at once. The pull request
stays open, because the app's state lives in C++; what the interface itself remembers (the tab, scroll
positions) starts again. If a file has a mistake the error is printed in the terminal and the next save
tries again. Changes to C++ need the app stopped and `./dev` run again, which rebuilds only what changed.

On a Linux desktop with no Qt, the script runs itself inside the container, so the commands are the same.
On a Linux desktop that has the Qt 6 development packages it uses them directly.

By hand, it is an ordinary CMake project:

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build build
    ./build/bin/Reviewnicorn        # macOS: build/bin/Reviewnicorn.app/Contents/MacOS/Reviewnicorn

The tests cover the logic (diff parsing and transforms, code owners, highlighting, analysis caches).

Only the Linux build has been built and run. Nothing in the code is specific to Linux, and `./dev` has a
macOS path, but neither the macOS nor the Windows build has been tried.

## Where things are

    src/core       Logic with no interface: models, diff parsing, highlighting, code owners, prompts, caches,
                   and task.h, the small coroutine toolkit everything asynchronous is written with
    src/services   The outside world: running programs, GitHub's API, git clones, the claude CLI
    src/app        What the interface talks to: AppModel (sidebar), PRStore (one pull request), DiffView
                   (draws a file's diff), theme, settings, image providers
    qml            The interface
    icons          Lucide icons (ISC licence, see icons/LICENSE)
    docs           The screenshot above
    resources      The app icon: AppIcon.svg, the AppIcon.png the app is built with and AppIcon.icns for the macOS bundle; GitHub's Markdown stylesheets (MIT, see github-markdown-css.LICENSE)
    third_party    litehtml, the HTML layout engine (BSD, a pinned copy: see VERSION.txt there)
                   md4c (MIT) turns the Markdown of Claude's answers into HTML
    scripts        make-icon.py draws the icon; make-fixture.py writes the made-up pull request
    tests          Tests of src/core

Clones and caches go in the platform's data folder under `Reviewnicorn` (`~/.local/share/Reviewnicorn` on
Linux). The folder is created owner-only, because it can contain private repository content. Settings go
through QSettings.

What GitHub last said is kept there too, so the app has something to show before GitHub answers
(stale-while-revalidate): `inbox.json` holds the sidebar's rows, and `github/` holds the answers to the
requests a pull request is loaded with. A pull request opened before appears at once as it was, then
updates in place when the fetch finishes; the reload button turns while that is happening. If GitHub can't
be reached, the kept copy stays on screen with the error. Answers not fetched again for 30 days are deleted
at launch. Nothing is kept when running on a fixture.

## Running without GitHub or Claude

`./dev demo` does this. It writes a fixture with `scripts/make-fixture.py` and sets `REVIEWNICORN_MOCK`
(every GitHub request is answered from the fixture; changes are accepted and ignored),
`REVIEWNICORN_DATA_DIR` (a data folder that already holds summaries and groups for the made-up pull
request, so Claude isn't run) and `REVIEWNICORN_SETTINGS_DIR`.

## Aids for checking the interface without looking at it

These development aids are ignored in ordinary builds. They are honoured only when CMake has
`REVIEWNICORN_DEV_AIDS=ON` (which `./dev` sets).

| Variable | Effect |
| --- | --- |
| `REVIEWNICORN_SNAPSHOT=<file.png>` | Writes an image of the window to the file every 3 seconds |
| `REVIEWNICORN_THEME=light\|dark` | Overrides the Appearance setting and the system colour scheme |
| `REVIEWNICORN_DATA_DIR=<folder>` | Uses another folder for clones and caches |
| `REVIEWNICORN_QML_DIR=<qml folder>` | Reads the interface from those files and reloads it when one is saved (`./dev` sets it) |
| `REVIEWNICORN_SETTINGS_DIR=<folder>` | Keeps settings in a file in that folder |
| `REVIEWNICORN_NO_AI=1` | Never runs Claude for summaries or groups (cached ones still show) |
| `REVIEWNICORN_DEBUG_FILES=1` | Opens pull requests on the Files changed tab |
| `REVIEWNICORN_DEBUG_EXPAND=1` | Also expands every file (`=notes`: only the shortest file with notes) |
| `REVIEWNICORN_DEBUG_DIFF=<list>` | Does things to the first expanded file: `reveal`, `whole`, `ask`, `compose`, `find=<text>` |
| `REVIEWNICORN_DEBUG_HIDE_DESCRIPTION=1` | Leaves the description out of the conversation |
| `REVIEWNICORN_DEBUG_BOTTOM=1` | Scrolls the conversation to its end |
| `REVIEWNICORN_DEBUG_HOVER=1` | Shows sidebar rows as if hovered |
| `REVIEWNICORN_MOCK_ANSWER=<file>` | Ask Claude answers every question with that file's text, without running Claude |
| `REVIEWNICORN_MOCK_DELAY=<milliseconds>` | With a fixture, makes changes (comments, resolving, reactions) take that long |
| `REVIEWNICORN_DEBUG_SCROLL=<seconds>` | After that long, scrolls by itself and reports frame times |

With no display, run under `xvfb-run`. Qt's messages go to the journal on some systems; set
`QT_FORCE_STDERR_LOGGING=1` to see them in the terminal.

## Limitations

- Descriptions and comments are laid out by litehtml under GitHub's own Markdown stylesheet, not by a
  web view. Video, embedded SVG and anything that needs JavaScript don't show; long lines of code wrap
  instead of scrolling sideways.
- Dragging a text selection past the edge of the window doesn't scroll the list.
