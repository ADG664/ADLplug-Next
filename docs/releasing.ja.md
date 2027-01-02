<!--
SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later

このファイルは，docs/releasing.md の日本語版で，ADLplug-Next の一部です．SPDX の行は，著作権者とライセンスを REUSE 仕様の機械可読な形式で示しています．ライセンスは，GNU General Public License バージョン 3 またはそれ以降のバージョン（LICENSES/GPL-3.0-or-later.txt）です．
-->

# リリースの手順

[English](releasing.md) | 日本語

このページは，メンテナー向けの手順書です．リリースノートの用意から公開後のお知らせまでを，順に説明します．例は，ブランチ `2.4` の最初のリリースとなる 2.4.0 です．バージョンの数字の意味は [cmake/Version.cmake](../cmake/Version.cmake) の先頭に，CI がタグをどう扱うかは [ci.yml](../.github/workflows/ci.yml) と [publish.sh](../ci/publish.sh) の先頭に書いてあります．

コマンドには `git`，`gpg`，[`gh`](https://cli.github.com/) を使います．`gh` は，メンテナーのアカウントでサインインしておきます．チェックアウトの一番上のディレクトリで，先に次の変数を設定してから実行してください．

```bash
version=2.4.0
branch=2.4
files=../release-$version
repo=yumakakei/ADLplug-Next
key=6BA57BD3DF9FA0AC0975B1FBA87C68D2712AE478
```

## 1. リリースノートを書く

次のものを `main` に入れます．

- `docs/release-notes/2.4.0.md`: リリースの説明文の前半です．残りのファイルの一覧，確かめ方，必要な環境は，CI が書きます．このリポジトリのファイルへのリンクには，`blob/v2.4.0/README.md` のようにタグの名前を入れます．こうすると，いつ開いても，リリースしたときの内容が表示されます．
- `README.md` と `README.ja.md`: 変更履歴にこのリリースを加え，リリース後の `main` のビルドの番号も書き直します．

## 2. リリースブランチを作る

```bash
git switch --create "$branch" main
```

`cmake/Version.cmake` の `ADLplug_VERSION_RELEASE` を `2.4.0` にしてコミットし，ブランチを push します．

```bash
git push --set-upstream origin "$branch"
```

`main` のビルドの番号は，次の奇数に進めます．ブランチを作った後，`main` に最初に加えるコミットで，`ADLplug_VERSION_BASE` をブランチの出発点になったコミットに，`ADLplug_VERSION_FIRST_MINOR` を 5 にします．

## 3. ブランチをテストする

CI は push のたびに動きます．毎日の fuzzing の対象は `main` だけなので，ブランチの fuzzing は手動で始めます．約 3 時間かかります．

```bash
gh workflow run fuzz.yml --ref "$branch"
```

タグは，両方が成功してから付けます．ここで見つかった不具合はブランチで直し，`main` には手順 7 で取り込みます．テストや文書だけを変えたコミットの後は，CI がもう一度成功すれば，fuzzing をやり直す必要はありません．

## 4. タグを push する

```bash
git tag --sign "v$version" --message "ADLplug-Next $version" "origin/$branch"
git push origin "v$version"
```

CI は，タグの名前がコミットのバージョンと同じであることを確かめ，リリースのすべてのファイルをビルドしてテストし，リリースの下書きを作ります．1 時間あまりかかります．下書きは，メンテナーにしか見えません．

ランナーやネットワークの問題で失敗したジョブは，もう一度実行します．失敗した CI の一覧が表示されるので，対象を選んでください．

```bash
gh run rerun --failed
```

何かを直す必要が出てきたときは，タグを消し，ブランチで直して，手順 3 から進めます．もう一度タグを push すると，CI が下書きを置き換えます．これができるのは，公開する前だけです．

```bash
git tag --delete "v$version"
git push --delete origin "v$version"
```

## 5. 下書きを確かめる

GitHub で下書きの説明文を読みます．次に，すべてのファイルをダウンロードして，ハッシュの一覧と一致することと，どれもこのタグのコミットから CI が作ったものであることを確かめます．前の下書きのファイルが残っている場合は，先にそのディレクトリを消してください．

```bash
gh release download "v$version" --dir "$files"
(cd "$files" && sha256sum -c SHA256SUMS && sha512sum -c SHA512SUMS)
commit=$(git rev-parse "v$version^{commit}")
for file in "$files"/*; do gh attestation verify "$file" --repo "$repo" --source-ref "refs/tags/v$version" --source-digest "$commit" || break; done
```

手元にあるそれぞれのシステムで，これらのファイルからインストールし，DAW で音を鳴らしてみます．

## 6. 署名して公開する

2 つの一覧に署名し，その署名を確かめて，下書きに加えます．

```bash
for list in SHA256SUMS SHA512SUMS; do gpg --local-user "$key" --detach-sign "$files/$list"; done
for list in SHA256SUMS SHA512SUMS; do gpg --verify "$files/$list.sig" "$files/$list"; done
gh release upload "v$version" "$files/SHA256SUMS.sig" "$files/SHA512SUMS.sig"
```

リリースは，変更できないもの（immutable）として公開します．公開すると，ファイルとタグは変えられなくなります．リリースを消しても，同じ名前のタグは二度と使えません．この設定を有効にするのは，公開する間だけです．その間に CI が Nightly を置き換えると，Nightly まで変更できなくなり，次の Nightly が同じタグを使えなくなるためです．そこで，先に `main` で CI が動いていないことを確かめます．

```bash
gh run list --workflow ci.yml --branch main --limit 3
```

続けて公開します．

```bash
gh api --method PUT "repos/$repo/immutable-releases"
gh release edit "v$version" --draft=false --latest
gh api --method DELETE "repos/$repo/immutable-releases"
```

古いブランチのパッチリリースでは，`--latest` の代わりに `--latest=false` を使います．

最後に，リリースが検証に通ることと，設定が無効（`false`）に戻っていることを確かめます．

```bash
gh release verify "v$version"
gh api "repos/$repo/immutable-releases" --jq .enabled
```

題名と説明文は，公開した後も直せます．ほかのものを変えるには，パッチリリースを出します．

## 7. リリースの後

- [Discussions](https://github.com/yumakakei/ADLplug-Next/discussions/categories/announcements) に，英語と日本語でお知らせを投稿します．
- リリースで脆弱性を直したときは，そのセキュリティアドバイザリーを公開します（[セキュリティポリシー](../SECURITY.ja.md) を参照）．
- ブランチでは，次のコミットで `ADLplug_VERSION_RELEASE` を次の奇数の `2.4.1` にします．
- ブランチで直したものを `main` に取り込みます．

```bash
git switch main
git merge --no-ff --no-commit "$branch"
```

このとき，ブランチの `ADLplug_VERSION_RELEASE` も，衝突の警告なしに `main` に入ります．`main` はリリースのバージョンを持たないので，マージをコミットする前に，`cmake/Version.cmake` で空に戻してください．

## パッチリリース

2.4.2 は，同じブランチ `2.4` から出します．リリースの最後の数は，いつも偶数です．`main` で直したものを `git cherry-pick` で取り込み，`docs/release-notes/2.4.2.md` と変更履歴を書き，`ADLplug_VERSION_RELEASE` を `2.4.2` にして，手順 3 から進めます．

`main` に新しく入ったものをすべてリリースに含めるときは，cherry-pick の代わりに，ブランチで `git merge --ff-only main` を実行します．これは，手順 7 の後のように，ブランチのコミットがすべて `main` に入っている場合に使えます．
