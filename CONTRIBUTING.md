# Contributing

Thanks for your interest! The most useful, in this order:

1. **A compatibility report** for another car: the check in the [installation guide](docs/INSTALLATION.md) changes
   nothing on the car. Open a *Compatibility report* issue with what it prints.
2. **A bug report**, with the version, the car's iDrive software and, if you can, the logs (*Keep logs*, then *Copy
   logs to USB stick* in the Android Auto menu).
3. **A pull request**, ideally after talking about it in an issue. Small pull requests, one change each, are the
   easiest to review and to try in a car.

The project is in English: code, comments, logs, documentation, commit messages and pull request titles. The iDrive
menu texts exist in every language the app supports (`hmiapp/make_db.py`). [README.fr.md](README.fr.md) and
[docs/INSTALLATION.fr.md](docs/INSTALLATION.fr.md) are French translations; [CHANGELOG.fr.md](CHANGELOG.fr.md) is the
French changelog up to 0.13.0-rc.19, no longer updated.

## Never in git

- **The car's password.** Kept in `.secrets/hu-password.txt` (ignored by git); `tools/verify_repo.py` searches every
  pushed commit for it, to check it never leaked.
- **BMW files**: the copy of the car's system, its libraries, logs and captures. The tests that need them read them
  from `~/entrynav2/rootfs`, outside the repository. Only exception: the few short captures in `tests/fixtures/`, whose
  origin is noted in [tests/fixtures/README.md](tests/fixtures/README.md).
- **Personal data**: the car's serial number (VIN), Bluetooth and Wi-Fi addresses, GPS positions, street names.
- **Compiled programs.**

`.gitignore` only allows what it lists. `tools/verify_repo.py` reads back from git every file of every pushed commit.
After a clone, turn this check on for every push:

```sh
git config core.hooksPath .githooks
```

## The car's safety

- Wireless by default; over a USB cable only with the `usb` file, which the menu's box sets: the mode is never guessed
  from what is plugged in. Bluetooth is always given back to iDrive when the service stops.
- USB: only an Android phone gets requests or a reset. An interface is never taken from a driver or a BMW program.
- No BMW service restarted on its own, no BMW file changed. Two folders added, always removable.
- Any new write to the car or on its network is stated in the pull request, then in the changelog and the installation
  guide.
- The compatibility check writes nothing to the flash memory: only to `/tmp`.
- Don't change `vehicleId` in `core/sdr_builder.cpp`: the phone files its settings for the car under it.
  `tests/test_sdr_g20.cpp` freezes the bytes sent to the phone.
- Never regenerate a frozen capture in `tests/fixtures/` to make a test pass: `test_session_phone`,
  `test_wireless_phone` and `test_kombi_golden` compare every byte sent to the phone and to the cluster. A capture only
  changes with a wanted change of behaviour, explained in the commit.
- No setting through environment variables: constants, command-line arguments, a few switch files in
  `/var/local/data/AA`.
- No new diagnostic log lines: reuse an existing line when something must be said.

## Say what is proven

Always tell "tried in a car" from "tested on PC". Nothing is validated until a car has shown it. The changelog and the
roadmap follow this rule, and so do pull requests.

Any command meant for the car is first tested with the car's BusyBox 1.21 under QEMU: no `ip neigh`, no
`netstat -p`, no character classes in `tr`, and the processes of an SSH session die when it closes.

## Tests

| Level | Command | Needs |
|---|---|---|
| PC, like the CI | `make check` | `g++`, `libssl-dev`, `libdbus-1-dev`, `protobuf-compiler`, `python3-protobuf`, clang-format 18.1.8 and ruff 0.6.9 (`pip install -r requirements-dev.txt`) |
| PC, memory and UB | `make test-host-sanitizers` | `g++` with ASan/UBSan, `libssl-dev`; frame and session tests, leak detection on |
| ARM | `bash toolchain/tc.sh make -j4 all hmiapp test-arm-all` | Docker, the copy of the car's system |
| ARM under QEMU | `python3 -I tests/run_qemu.py` | `qemu-user`, the copy of the system |
| Validated programs | `make verify_binary verify_wireless` | same |
| Installation procedure | the commands of [docs/INSTALLATION.md](docs/INSTALLATION.md), with the car's BusyBox under QEMU | same |

Host checks support `make -j4 test-host` and share objects in `tests/build-host/normal`; sanitizer outputs live in
`tests/build-host/sanitized`. Compiler or flag changes invalidate the objects. `make clean` removes both directories.
Individual executables are there too, for example `tests/build-host/normal/test-update-package`.
CI runs the host suite serially and in parallel, comparing completed checks and skips, and dry-runs `test-arm-all`
(including media). The dry-run and link-only SDK do not replace firmware-linked ARM/QEMU tests or trials in a car.

## Style

| Language | Rules | Tool |
|---|---|---|
| C and C++ | GCC 4.7 with `-std=gnu++0x` (no C++14), `.clang-format` | `python tools/format_sources.py` (clang-format 18.1.8) |
| Python | 3.9 and later, a `main()` function, `pathlib`, no `assert` for checks | `python tools/format_sources.py`, `ruff check .` (0.6.9) |
| Shell | POSIX `sh` for BusyBox 1.21, ASCII, 4-space indent | `shellcheck`, `shfmt -i 4` |

One tag per module in the logs (`[Video]`, `[KombiNav]`…). Every source file starts with:

```cpp
// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One line that says what the file does.
```

## Commits, branches and the changelog

- One branch per topic, from `main`: `fix/…`, `feat/…`, `docs/…`.
- [Conventional Commits](https://www.conventionalcommits.org/) titles: `type(scope): description`, 72 characters at
  most (the CI checks pull request titles). Types: `feat`, `fix`, `refactor`, `perf`, `test`, `docs`, `build`, `ci`,
  `chore`. The body says why.
- One commit = one consistent change that builds and passes `make check`.
- Pull requests are squash-merged into `main`: one commit, titled with the pull request's title followed by `(#N)`.
  No need to rebase or reword your commits.
- **Don't edit `CHANGELOG.md`.** The maintainer writes the entry when merging or in the version commit. If your change
  is visible in the car, say in one sentence in the pull request what changes for the driver.
- Versions follow [SemVer](https://semver.org/) and are tagged `vX.Y.Z`.

## Releasing a version

1. `make check`, the ARM build, `tests/run_qemu.py`, `make verify_binary verify_wireless`.
2. Update `VERSION`, `CHANGELOG.md` (the version's section, date, "PC" or "car") and the version in the commands of
   `docs/INSTALLATION.md` and `docs/INSTALLATION.fr.md`: `tests/test_docs.py` checks that both guides have the same
   commands.
3. `python3 tools/package_release.py`: `artifacts/entrynav2-android-auto-X.Y.Z-armhf.tar` and its `.sha256`, with its
   `UPDATE` list signed by the project's key (`.secrets/update-signing-key.pem`, held by the maintainer only) for the
   USB stick update. Without that key, `--unsigned` makes an archive that installs over SSH only.
4. Pull request `chore: version X.Y.Z`, then the `vX.Y.Z` tag on `main` and a GitHub release titled "EntryNav2
   (EntryEvo) Android Auto X.Y.Z" with the archive, its `.sha256` and the changelog's section. A version never tried in
   a car is marked *pre-release*.
