# Versions

0.11 ran to 0.11.47: forty-seven releases under one number, from the companion's first grenade to Harbor's intro. A
number like that says nothing. From 0.12 on, the number tells what a release is.

## The number: MAJOR.MINOR.PATCH

Three plain numbers, e.g. `0.12.3`. Nothing else is possible: the game lets a friend join only with exactly the
host's version string (`info.xml`), the launcher compares versions part by part to decide on an update, and Windows
keeps each part of a file version under 65536.

| Part | Goes up when | Example |
|---|---|---|
| **MINOR** | the release brings **something new**: a mechanic, a companion skill, a menu, a change in how saves or campaigns work, or a level that plays differently | carrying things, revive, the co-op menu |
| **PATCH** | the release **only fixes or polishes** what that minor has; nothing new to learn | a crash, a stuck story, a companion that fights worse than it should |
| **MAJOR** | see below | 1.0.0 |

Rules:

1. **At most 9 patches per minor.** `x.y.9` is the last; the next release is `x.(y+1).0` even if it only fixes things
   (call it a fix pack). `tools/bump_version.ps1` refuses `x.y.10`.
2. **Something new waits for the next minor.** A patch never brings a feature. If a fix needs one, the release is a
   minor.
3. **Every minor has a name**: one line saying what it is about ("0.12: Harbor and the scripted scenes"). The
   changelog groups its patches under it.
4. **Every release has one line in [CHANGELOG.md](../CHANGELOG.md)**, in the players' words: what changes for them,
   not which function changed. The GitHub release notes say the same at more length.
5. **A version is never reused**, and a release is never renumbered after it is out.

### MAJOR: 1.0 and later

The project stays at **0.x** until the whole campaign, all 11 levels from Contact to Reckoning, has been played
through in co-op (host, a friend and the AI companion), with no known blocker and with saves that load. That release
is **1.0.0**.

After 1.0, MAJOR goes up only when campaigns saved with the old version cannot be continued with the new one.

## Same version = same game

Everybody who plays together needs the identical version: every release, even a patch, changes the version string,
and the launcher installs it at its next start. A mismatch at joining says who has to update.

The one exception is a development build (below): it has the last release's version, so the game lets it play with
that release even when its code differs. Play a development build only with players who have the same one, or with
the release when the changes do not touch what goes over the network.

## Builds that are not releases

A build made from the repository (`build_coop.bat`) carries the version of the **last release**, so friends on that
release can still join it. It is told apart by its **build id**: the commit it was built from, with `+changes` if
the working tree differed. The game log shows it on its first lines:

```
[CoopBuild] version=0.12.0.0 build=949fbb5+changes built=Oct 25 2026_11:20:00 dll=...
```

A release is built from a clean tree, so its build id is the bare commit. When a newer release is out, the launcher
replaces a development build like any other.

## Making a release

1. `tools/bump_version.ps1 -Patch` (fixes only), `-Minor -Title "<what it is about>"` (something new) or
   `-Major -Title "<what it is about>"`. It writes the new version into `CMakeLists.txt` and adds the version's line
   to `CHANGELOG.md`, to be filled in.
2. Write the changelog line(s) under that heading.
3. Commit the version, the changelog and the code: the build id of a release is its commit.
4. `build_coop.bat` **after** the commit, then the tests. A fix found by the tests: commit it, build again, test
   again.
5. `tools/package.ps1`. It refuses a version whose changelog line is missing or not filled in, anything it would ship
   (`Mod\`, the code, the installer) that is not in the commit, and a `Coop.dll` whose build id is not that commit.
   `-AllowDirty` makes a test package: never publish one.
6. `tools/publish_update.ps1`, push, and `gh release create v<version>` with the archive, `install.ps1`,
   `update.txt` and the update package.

### An urgent fix while main has new work

When main already holds new things for the next minor and a released version needs a fix now: branch from the
release's tag (`git switch -c fix-0.12 v0.12.2`), fix, `-Patch` (0.12.3), release from that branch with the steps
above, then merge the branch back into main at once, so main never hands out 0.12.3 again.
