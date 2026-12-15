# Building

The fork builds like upstream; see also the upstream [build instructions](../../README.md#build-instructions) and [build and verify](../../CONTRIBUTING.md#build-and-verify). This page covers the macOS (Apple Silicon) setup used for fork development.

## Prerequisites

- Xcode Command Line Tools (`xcode-select --install`)
- Homebrew packages:

  ```sh
  brew install cmake ninja glslang
  ```

Compiling does not need the Gothic game data. Running does; see [dev-environment.md](dev-environment.md).

## Get the source

```sh
git clone --recurse-submodules git@github.com:Adam-Dev-Personal/OpenGothic.git
cd OpenGothic
git remote add upstream https://github.com/Try/OpenGothic.git
```

In an existing checkout, or after switching branches or syncing upstream, update the submodules (`lib/`):

```sh
git submodule update --init --recursive
```

## Configure and build

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOPENGOTHIC_DEBUG_INTERFACE=ON
cmake --build build --target Gothic2Notr
```

`-DOPENGOTHIC_DEBUG_INTERFACE=ON` compiles in the debug-hub connection for tools and agents ([debug-interface.md](debug-interface.md)). It is OFF by default, so builds without the flag (CI, packaging, releases) do not contain it.

The binary is `build/opengothic/Gothic2Notr`. Do not start it directly; start it with [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh), which uses the dev game data and dev saves:

```sh
tools/dev/run-dev.sh
```

`build/` is git-ignored. After CMake or submodule changes, a fresh configure (`rm -rf build` and the two commands above) fixes most stale-build problems.

## Worktrees and agent builds

Each git worktree builds into its own `build/`. The launcher defaults to the main checkout's binary (`~/Dev/OpenGothic/build/opengothic/Gothic2Notr`); to run a worktree's build, point `OG_BIN` at it:

```sh
OG_BIN="$PWD/build/opengothic/Gothic2Notr" tools/dev/run-dev.sh
```

Upstream's [AGENTS.md](../../AGENTS.md#exe-isolation) asks to keep agent executables separate from user builds. Here that means: agents build in their own worktree and run only through the dev launcher; the user's playable install is a separate app bundle that development never replaces ([workflow.md](workflow.md#release-policy)).

## Dev app bundle

To run a build as its own macOS app ("OpenGothic Dev", needed for agent tools such as computer use), wrap it after building. Use a build configured with `-DOPENGOTHIC_DEBUG_INTERFACE=ON` as above, so agents can also drive it via the debug hub; the script warns when the build dir's `CMakeCache.txt` does not have it.

```sh
tools/dev/make-dev-app.sh -b "$PWD/build/opengothic/Gothic2Notr"
open -n ~/Dev/OpenGothic-dev/"OpenGothic Dev.app" --args -window
```

The bundle holds a copy of the binary, so run the script again after every rebuild. The default bundle path is shared by all checkouts and worktrees: the last `make-dev-app.sh` run decides which build it holds. To keep two builds side by side, give the second one its own path with `-o` (same bundle id, so a computer-use grant covers both); start each by path, never with `open -b`. Details: [dev-environment.md](dev-environment.md#dev-app-bundle-opengothic-devapp). Upstream's `Info.plist.in` is only used for the iOS build and is not involved.

## Release builds

Releases are not built by hand: [`tools/release/make-release.sh`](../../tools/release/make-release.sh) makes a clean `Release` build without the debug interface from a scratch clone and packages it as `OpenGothic.app`. See [release.md](release.md).

## Before opening a PR

- Build `Gothic2Notr`. For shared engine code, upstream also asks to build `Spacer` (`cmake --build build --target Gothic2Notr Spacer`).
- Format new and edited C++ with clang-format 21+ as described in [CONTRIBUTING.md](../../CONTRIBUTING.md#c-formatting).
- Record the build and runtime checks you ran in the PR.
