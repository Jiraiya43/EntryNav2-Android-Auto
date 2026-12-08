# Versioning and releases

These rules apply from 1.0.0 on. Versions follow [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html),
the changelog follows [Keep a Changelog 1.1.0](https://keepachangelog.com/en/1.1.0/), and commit titles follow
[Conventional Commits 1.0.0](https://www.conventionalcommits.org/en/v1.0.0/). Where this page is stricter, it is
because the car's updater compares versions itself (`platform/update_package.cpp`).

## Branches

The project works on a single trunk, `main`, as in trunk-based development:

- `main` is the only long-lived branch. It always builds and passes the checks, and it may be ahead of the latest
  release: README.md says which version is the latest release, and each archive holds its own documentation.
- Every change comes through a short-lived branch (`fix/…`, `feat/…`, `docs/…`) and a pull request into `main`,
  squash-merged: one commit per pull request, titled as the pull request (rule 4).
- Every version, candidate or stable, is a tag on `main` (rule 9). Drivers take stable versions from the latest
  release; testers take candidates, published as pre-releases, and can go back from the Android Auto menu, which
  offers to install an older version.
- `release/X.Y` exists only to fix a stable version while `main` already holds the next one (rule 6). Fixes go into
  `main` first and are copied with `git cherry-pick -x`; that branch is never merged back.

## 1. The version string

1. `VERSION` holds `MAJOR.MINOR.PATCH` or `MAJOR.MINOR.PATCH-PRERELEASE`: ASCII, no leading zeros, no `v`, no
   `+build` part, 32 characters at most. Examples: `1.0.0`, `1.1.0-rc.1`, `1.1.0-alpha.2`. The car refuses an update
   whose `UPDATE` list has any other form ("UPDATE has no valid version"), and the Help page title shows this string.
2. Only two pre-release identifiers are used, always with a dot before the number:
   - `rc.N`: a release candidate (rule 5);
   - `alpha.N`: an experiment built from a side branch that may never be merged.

   The car orders them as SemVer does, numbers as numbers and words in ASCII order:

   `1.1.0-alpha.1 < 1.1.0-alpha.2 < 1.1.0-rc.1 < 1.1.0-rc.2 < 1.1.0-rc.10 < 1.1.0 < 1.1.1-rc.1 < 1.1.1 < 1.2.0-rc.1`

   Other words are not used: `test`, for instance, sorts after `rc`, so a car would offer `1.1.0-test.1` as newer than
   `1.1.0-rc.5`.
3. One version, one content. Every archive signed with the project's key that leaves the maintainer's PC (a release,
   a candidate, a build for a car test or for one tester) has a version never used before. Two archives with the same
   version and different files make the car offer "install this version again", which is meant only to repair an
   installation. A number is never reused, even for a build that was never published or was withdrawn.
4. `VERSION` changes only in a version commit (rule 9). Between releases, `main` keeps the last version. Unsigned
   archives (`--unsigned`, `make package-local`) install over SSH only and are never compared by the car.

## 2. What a version promises

From 1.0.0, the public surface, what a driver or an installer relies on, is:

- the cars, iDrive software versions, screens and links (wireless, USB) listed as working in
  [docs/COMPATIBILITY.md](COMPATIBILITY.md);
- the installation path: first installation over SSH ([docs/INSTALLATION.md](INSTALLATION.md)), then every later
  version from a USB stick through the Android Auto menu;
- the update archive: its name `entrynav2-android-auto-<version>-armhf.tar`, the format of its `UPDATE` list (first line
  `entrynav2-android-auto update 1`) and the signing keys installed versions trust (`platform/update_key.hpp`);
- the menu entries and boxes, the settings files of [docs/MAINTENANCE.md](MAINTENANCE.md#settings), and the features
  the README describes.

Not part of it: log lines, the link between the iDrive app and the service (always updated together), the build, SDK
and tools, and anything marked experimental (off by default, a box labelled "(experimental)").

## 3. What bumps what

| Bump | When | Examples |
|---|---|---|
| MAJOR `2.0.0` | Someone on the previous version loses something or must act by hand | dropping an iDrive software version, a car, a screen size or the USB link that a stable version supported; a version that cannot be installed from a USB stick over the previous stable one (SSH reinstall, uninstall first, new installation steps); a new update archive format or name, or an archive signed only with a key older versions do not trust (rule 10); removing a non-experimental feature, menu box or settings file, or changing its meaning; a new default with no setting to get the old behaviour back; a new requirement (phone, Android Auto version, car coding) |
| MINOR `1.1.0` | Something is added, nothing is lost | a new feature, menu box or settings file; a new car, iDrive software, screen or link; a new experimental feature, or any change to or removal of an experimental one; a new default with a setting that keeps the old behaviour; a feature or setting deprecated (removed only in the next MAJOR); a new trusted signing key |
| PATCH `1.0.1` | Fixes only | a bug fixed with no new setting and no change to settings files or other stored data, so that going back to the previous patch from the menu stays safe |
| none | Nothing changes in the car | documentation, tests, CI, refactoring: they ship with the next version |

When in doubt between two levels, take the higher one. MINOR resets PATCH to 0; MAJOR resets both.

## 4. From commits to the bump

| Commit title | Bump |
|---|---|
| `feat(scope): ...` | MINOR |
| `fix(scope): ...`, `perf(scope): ...` | PATCH |
| `type(scope)!: ...`, or a `BREAKING CHANGE:` footer | MAJOR |
| `refactor`, `test`, `docs`, `build`, `ci`, `chore` | none by itself |
| `revert: ...` | as the reverted commit; none if it was never released |

1. The pull request title becomes the squash commit's title (checked by `.github/workflows/pr-title.yml`), so a
   breaking change carries `!` in the pull request title, for example `feat(usb)!: drop iDrive software 2017`, and its
   body says what the driver must do.
2. The highest bump among the commits since the last stable version gives the next number. The type is a hint, the
   effect in the car decides: the maintainer checks rule 3 anyway, and a `fix` that needs a reinstall is a MAJOR.
3. A wrong type found after the merge is corrected in the changelog, not in the history.

## 5. Release candidates

1. Every MINOR or MAJOR release starts as a candidate from `main`: `1.1.0-rc.1`, its number given by rule 3. A PATCH
   may skip the candidate when its fix was tried in a car.
2. Each new candidate takes the next number, `rc.2`, `rc.3`..., published or not (car test builds included). The next
   published section names the unpublished ones: "1.1.0-rc.3 and rc.4 were car test builds, not published."
3. A line only goes up. If a `feat` lands while `1.0.1-rc.2` is out, the next candidate is `1.1.0-rc.1`, and one
   changelog line says that 1.0.1 will not be released.
4. An experiment from a side branch is numbered after the version `main` will release next: `1.1.0-alpha.1`. It sorts
   below every `1.1.0-rc.N`, so the next candidate is offered to that car as newer. An experiment is never numbered
   above a version still to come from `main`.
5. The stable version is the code of the last candidate: its version commit changes only `VERSION`, the changelog and
   the documentation. Any change to the programs or the iDrive app after the last candidate needs one more candidate.
6. A candidate may be tested on PC only. A stable version is tried in a car (rule 8).

## 6. Hotfixes

1. Only the latest stable version is maintained ([SECURITY.md](../SECURITY.md)). While 1.1.0 is in candidates, a bug of
   1.0.0 that cannot wait is fixed in 1.0.1:
   1. the fix is merged into `main` first, so the next `1.1.0-rc.N` has it;
   2. the maintainer creates `release/1.0` from the `v1.0.0` tag (once), applies the fix with `git cherry-pick -x`,
      through a pull request into `release/1.0`;
   3. version commit `chore: version 1.0.1` on `release/1.0` (a `1.0.1-rc.1` first if it needs a car test), tagged
      there;
   4. the `[1.0.1]` section is also added to `CHANGELOG.md` on `main`, in date order;
   5. `release/1.0` is never merged into `main`. It is deleted once 1.1.0 is out: its tags keep its versions.
2. A hotfix holds fixes only (PATCH in rule 3). A car on `1.1.0-rc.2` sees 1.0.1 as an older version: it waits for the
   next candidate, which already has the fix.
3. Once 1.1.0 is out, there is no 1.0.2: fixes go into 1.1.1. A release of an older line published after a newer stable
   one would be published with `--latest=false`.

## 7. CHANGELOG.md

1. Only maintainers edit it. Contributors fill in the "For drivers" part of the pull request template.
2. `## [Unreleased]` stays at the top. Entries are written there when a pull request is merged and moved under the
   version heading in the version commit.
3. Heading: `## [1.1.0] - 2027-01-15 · car`: the version without `v`, the ISO date of the day it is published (the day
   the tag is pushed), then `· car` or `· PC` (rule 8). A withdrawn version ends with ` [YANKED]`.
4. Opening paragraph: candidate or stable; what changes for a driver in one or two sentences; how it was tested (car,
   iDrive software, link); how it installs ("Installs from a USB stick on 0.13.0-rc.10 or later") and any manual step
   or restart. A stable version also sums up everything since the previous stable version and points to its
   candidates' sections.
5. Groups, in this order and only those used: `Added`, `Changed`, `Deprecated`, `Removed`, `Fixed`, `Security`. Known
   limits go in the opening paragraph or in ROADMAP.md. A breaking change starts with **Breaking:** and says what to do.
6. Each entry ends with "Tried in a G20." (or the car it was tried in) or "Tested on PC only.", and links its issue
   or pull request.
7. Every published version keeps its section, candidates included, newest first. A withdrawn one keeps it, with
   `[YANKED]` and a first line saying why and which version replaces it.
8. At the bottom, one link per version in the form already used (`[1.1.0]: .../releases/tag/v1.1.0`) and
   `[Unreleased]: .../compare/v1.1.0...HEAD`, updated in each version commit.
9. The changelog may be corrected later: a missed change, or a car test reported after the release (`· PC` becomes
   `· car`, with the report linked).

## 8. Tried in a car, or tested on PC

1. `· car`: the published archive of this version (same SHA-256), or a build of the same commit, was installed in at
   least one car and its changes were used there. The opening paragraph names the car, its iDrive software (first line
   of `/etc/version`) and the link.
2. `· PC`: `make check`, the ARM build, `tests/run_qemu.py` and `make verify_binary verify_wireless` only. A different
   build tried in a car (another version, experiments forced on) does not make the version `car`; the text may say
   what that build showed.
3. The same status appears in the first line of the GitHub release, in the pull request (`tested-in-car` or
   `needs-car-test` label, and the template's checkbox), and in the "Last version tried" column of
   docs/COMPATIBILITY.md when an owner reports a version.

## 9. Tagging and publishing

1. Checks: `make check`, the ARM build, `tests/run_qemu.py`, `make verify_binary verify_wireless`.
2. Pull request `chore: version 1.1.0` (or `chore: version 1.1.0-rc.1`): `VERSION`; `CHANGELOG.md` (rule 7); the version
   in the commands of `docs/INSTALLATION.md`; for a stable version, the status table of README.md and the link to the
   latest release's guide at the top of `docs/INSTALLATION.md`.
3. After the squash merge, an annotated tag on that commit of `main` (or of `release/1.0`), `v` followed by `VERSION`
   exactly:
   `git tag -a v1.1.0 -m "1.1.0"` then `git push origin v1.1.0`. A pushed tag is never moved or deleted.
4. Build from the tagged commit: `python3 tools/package_release.py` gives
   `artifacts/entrynav2-android-auto-1.1.0-armhf.tar` and its `.sha256`. The archive's dates come from the last
   commit, so an archive built before the squash merge is not the same file.
5. For a stable version: install that archive in a car from a USB stick (rule 8).
6. GitHub release from the tag, titled "EntryNav2 (EntryEvo) Android Auto 1.1.0", with the archive and its `.sha256`;
   notes: the test status line, the installation line, then the changelog section. *Pre-release* is ticked if and only
   if the version has a hyphen. For a candidate:

   ```sh
   gh release create v1.1.0-rc.1 --verify-tag --prerelease \
     --title "EntryNav2 (EntryEvo) Android Auto 1.1.0-rc.1" --notes-file notes.md \
     artifacts/entrynav2-android-auto-1.1.0-rc.1-armhf.tar artifacts/entrynav2-android-auto-1.1.0-rc.1-armhf.tar.sha256
   ```

   A stable version is created without `--prerelease` and becomes the latest release.
7. Withdrawing a version: the tag stays. The changelog heading gets `[YANKED]`, the GitHub release title starts with
   "Withdrawn:" and its first line says why and what replaces it, its archive is removed, and the fix comes as a new
   version.

## 10. Changes every installed car must follow

1. A new signing key is added to `platform/update_key.hpp` next to the old one, in a MINOR release signed with the old
   key. A release signed only with the new key is a MAJOR, and its notes say which version to install first.
2. The same goes for a new `UPDATE` format or archive name: a MINOR release that reads both first, then a MAJOR.
3. The notes of every MAJOR release give the lowest version it installs over from a USB stick.
