<!--
SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later

This file is part of ADLplug-Next. The SPDX lines name its copyright holder and its license, in the machine-readable form of the REUSE specification: the GNU General Public License, version 3 or any later version (LICENSES/GPL-3.0-or-later.txt).
-->

# Making a release

English | [日本語](releasing.ja.md)

This page is for the maintainer. It goes through a release step by step, from the notes to the announcement. The example is 2.4.0, the first release of the branch `2.4`. What the numbers of a version mean is written at the top of [cmake/Version.cmake](../cmake/Version.cmake), and what CI does with a tag at the top of [ci.yml](../.github/workflows/ci.yml) and [publish.sh](../ci/publish.sh).

The commands use `git`, `gpg` and [`gh`](https://cli.github.com/), signed in to the maintainer's account. Run them in the top directory of a checkout, and set these variables first:

```bash
version=2.4.0
branch=2.4
files=../release-$version
repo=yumakakei/ADLplug-Next
key=6BA57BD3DF9FA0AC0975B1FBA87C68D2712AE478
```

## 1. Write the notes

These go to `main`:

- `docs/release-notes/2.4.0.md`: the first part of the release's text. CI writes the rest: the list of files, how to check them, and the requirements. Links to files of this repository name the tag, as in `blob/v2.4.0/README.md`, so that they always show the files as they were at the release.
- `README.md` and `README.ja.md`: the release in the change log, and the numbers that the builds of `main` have after it.

## 2. Make the release branch

```bash
git switch --create "$branch" main
```

Set `ADLplug_VERSION_RELEASE` in `cmake/Version.cmake` to `2.4.0`, commit, and push the branch:

```bash
git push --set-upstream origin "$branch"
```

The builds of `main` go on with the next odd number. In the first commit there after the branch was made, set `ADLplug_VERSION_BASE` to the commit that the branch starts from, and `ADLplug_VERSION_FIRST_MINOR` to 5.

## 3. Test the branch

CI runs on every push. The daily fuzzing covers only `main`, so start a run for the branch by hand. It takes about three hours:

```bash
gh workflow run fuzz.yml --ref "$branch"
```

Make the tag only when both have passed. A fault found here is fixed on the branch, and `main` gets the fix in step 7. After a commit that changes only tests or documents, CI has to pass again, but the fuzzing need not be repeated.

## 4. Push the tag

```bash
git tag --sign "v$version" --message "ADLplug-Next $version" "origin/$branch"
git push origin "v$version"
```

CI checks that the tag names the version of its commit, builds and tests every file of the release, and makes a draft release with them. This takes a little over an hour. Only the maintainer can see a draft.

When jobs fail because of a runner or the network, run them again. `gh` lists the failed runs to choose from:

```bash
gh run rerun --failed
```

When something has to be fixed after all, remove the tag, fix it on the branch, and go on from step 3. CI replaces the draft when the tag is pushed again. This is possible only until the release is published:

```bash
git tag --delete "v$version"
git push --delete origin "v$version"
```

## 5. Check the draft

Read the text of the draft on GitHub. Then download all files, and check that they match the lists of hashes and that CI built each of them from the commit of this tag. If files of an earlier draft are still there, delete their directory first:

```bash
gh release download "v$version" --dir "$files"
(cd "$files" && sha256sum -c SHA256SUMS && sha512sum -c SHA512SUMS)
commit=$(git rev-parse "v$version^{commit}")
for file in "$files"/*; do gh attestation verify "$file" --repo "$repo" --source-ref "refs/tags/v$version" --source-digest "$commit" || break; done
```

Install from these files on each system at hand, and play something in a DAW.

## 6. Sign and publish

Sign the two lists, check the signatures, and add them to the draft:

```bash
for list in SHA256SUMS SHA512SUMS; do gpg --local-user "$key" --detach-sign "$files/$list"; done
for list in SHA256SUMS SHA512SUMS; do gpg --verify "$files/$list.sig" "$files/$list"; done
gh release upload "v$version" "$files/SHA256SUMS.sig" "$files/SHA512SUMS.sig"
```

The release is published as an immutable one. After that, its files and its tag cannot be changed, and no other release can ever use the name of the tag, even if this one is deleted. The setting for this is on only while the release is published: if CI replaced the Nightly in that time, the Nightly would be immutable too, and later ones could not use its tag. So check first that CI is not running on `main`:

```bash
gh run list --workflow ci.yml --branch main --limit 3
```

Then publish:

```bash
gh api --method PUT "repos/$repo/immutable-releases"
gh release edit "v$version" --draft=false --latest
gh api --method DELETE "repos/$repo/immutable-releases"
```

For a patch release of an older branch, use `--latest=false` instead of `--latest`.

Last, check that the release is verified, and that the setting is off again (`false`):

```bash
gh release verify "v$version"
gh api "repos/$repo/immutable-releases" --jq .enabled
```

The title and the text can still be edited after publishing. To change anything else, make a patch release.

## 7. After the release

- Post an announcement in [Discussions](https://github.com/yumakakei/ADLplug-Next/discussions/categories/announcements), in English and Japanese.
- If the release fixes vulnerabilities, publish their security advisories (see the [security policy](../SECURITY.md)).
- On the branch, set `ADLplug_VERSION_RELEASE` to the next odd number, `2.4.1`, in the next commit.
- Bring what was fixed on the branch to `main`:

```bash
git switch main
git merge --no-ff --no-commit "$branch"
```

This also brings the branch's `ADLplug_VERSION_RELEASE` to `main`, without a conflict to warn of it. `main` has no release version, so make it empty again in `cmake/Version.cmake` before you commit the merge.

## Patch releases

2.4.2 is made from the same branch, `2.4`. The last number of a release is always even. Bring the fixes from `main` with `git cherry-pick`, write `docs/release-notes/2.4.2.md` and the change log, set `ADLplug_VERSION_RELEASE` to `2.4.2`, and go on from step 3.

When everything that is new on `main` belongs in the release, `git merge --ff-only main` on the branch takes the place of the cherry-picks. This works as long as `main` has every commit of the branch, as it does after step 7.
