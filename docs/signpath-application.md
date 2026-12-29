# SignPath Foundation 申請パック

Windows 版バイナリのコード署名（Smart App Control 対策）を
SignPath Foundation の無償 OSS 署名で受けるための準備文書。
申請そのものはメンテナのアカウント操作が必要なため、ここでは
条件照合・下書き・手順を用意する。

一次情報:

- 条件: https://signpath.org/terms.html
- GitHub 連携: https://docs.signpath.io/trusted-build-systems/github
- 申請: https://signpath.org/apply （要確認: 申請フォームの現行 URL）

## 条件照合（2026-12-29 時点）

| 条件 | 状態 |
|---|---|
| マルウェアでない | 満たす（LAN チャット/ファイル転送のみ、サーバー・テレメトリなし） |
| OSI 承認ライセンス | 満たす（2026-12-29 に MIT を採用、`LICENSE`） |
| プロプライエタリ部品なし | 満たす（FLTK 1.3 は LGPL＋静的リンク例外、静的リンク。システムライブラリは許容。FLTK 自体は署名対象ではなく、署名するのは自前ビルドの exe のみ） |
| 活発にメンテナンス | 満たす（2026-11-30〜12-28 に v0.1.0〜v0.1.5 の6リリース） |
| 署名する形態で既にリリース済み | 満たす（Windows x64 zip を GitHub Releases で配布中） |
| 機能がダウンロードページに記載 | 満たす（README 日英、デモ GIF、リリースノート） |
| 自分たちのプロジェクト/バイナリのみ署名 | 満たす（リポジトリ所有者＝メンテナ、GitHub Actions ビルド） |
| ハッキングツールでない | 満たす |
| プライバシー | 満たす（README の Code signing policy に規定文を記載） |
| システム変更の告知/アンインストール | 該当なし（インストーラーなし、zip 展開のみ、システム設定を変更しない） |
| GitHub と SignPath 両方の多要素認証 | **未確認**（メンテナが確認すること） |
| Authors/Reviewers/Approvers の役割 | README に記載済み（単独メンテナが全役割。単独体制が許容されるかは審査判断） |
| Code signing policy の掲示 | 満たす（README 日英。帰属文は規定どおり） |
| PE メタデータ（製品名/バージョン） | 満たす（`packaging/windows/version.rc.in`、製品名 "Omni Messenger"、バージョンはタグから埋め込み） |
| 検証可能な自動ビルド | 満たす（GitHub-hosted ランナー、成果物を Actions artifact としてアップロード後に署名要求） |
| リリースごとの手動承認 | 運用で対応（署名要求のたびに SignPath 上で承認） |
| **プロジェクトの評判（reputation）** | **弱い（下記）** |

## 評判の証拠とリスク

SignPath は実行可能プログラムについて「検証可能な評判」を
要求し、採否は裁量と明記している。日本人申請者の事例では、
第三者言及（レビュー・記事・コミュニティ議論）の提示を求められ、
弱いと判断されて不承認になった例がある。

omnimsg の現況（2026-12-29 実測）:

- GitHub: star 1、fork 0、watcher 0
- リリースダウンロード数: v0.1.0〜v0.1.5 合計 約45件
  （各リリース 4〜10件）
- 第三者による紹介・レビュー記事: 確認できていない
- 自前発信: README のデモ GIF 2点、リリースノート日英、
  開発記録（docs/development.md）の検証記録

正直な評価: **評判の証拠は弱く、不承認の可能性は十分にある。**
申請時に使える材料は、継続リリースの履歴（1か月で6リリース、
5プラットフォーム対応）、検証記録の厚み、X68000/NetBSD という
ニッチだが実在する利用者層への訴求。申請前に X 等で紹介投稿を
行い、反応（いいね・引用・第三者言及）が得られれば証拠として
添えられる。時間を置いて利用実績を作ってから申請する選択肢も
ある。

## 申請フォーム下書き（英語）

- Project name: Omni Messenger (omnimsg)
- Repository: https://github.com/renatus-novus-x/omnimsg
- License: MIT
- Download page: https://github.com/renatus-novus-x/omnimsg/releases
- Description: "Omni Messenger is a minimal, serverless,
  cross-platform LAN messenger inspired by IP Messenger. It
  provides text chat and file transfer between Windows, macOS,
  Linux, X68000 (Human68k / SX-Window) and NetBSD/x68k machines
  on the same LAN, with no server and no accounts. Windows
  binaries are currently unsigned and are blocked by Smart App
  Control on Windows 11, which is why we are applying for
  signing."
- Maintainer: renatus-novus-x (sole maintainer; authors,
  reviewers and approvers are the same person)
- Build: GitHub Actions (release.yml, GitHub-hosted runners),
  MSVC static build, artifacts uploaded before signing request.

注: 申請時にメンテナ本人の氏名等の確認を求められる場合がある。
それは SignPath との私的なやり取りであり、公開物（README 等）に
実名は出さない。証明書の発行者名は "SignPath Foundation" になる。

## メンテナの作業手順

1. GitHub アカウント（renatus-novus-x）の多要素認証が有効か確認。
2. SignPath アカウントを作成し、多要素認証を有効化。
3. SignPath Foundation の無償 OSS プランへ申請（上記下書きを使用）。
   審査は数週間〜1か月半程度かかる場合がある。
4. 承認後、SignPath 組織に Trusted Build System "GitHub.com" を
   追加し、SignPath GitHub App をリポジトリにインストール。
5. SignPath 上で以下を作成（slug はワークフローに固定済み）:
   - Project slug: `omnimsg`
   - Signing policy slug: `release-signing`（Foundation 証明書、
     手動承認必須）
   - Artifact configuration slug: `windows-executables`
     （ルートは zip-file、対象は `omnimsg.exe` と
     `omnimsg-gui.exe` の pe-file。メタデータ制限: 製品名
     "Omni Messenger"、製品バージョンはパラメータ `version`
     と一致。パラメータ `version` をユーザー定義パラメータ
     として宣言すること）
6. 署名要求用 API トークン（submitter 権限の専用 CI ユーザー）を
   発行し、GitHub リポジトリに登録:
   - Secret: `SIGNPATH_API_TOKEN`
   - Variable: `SIGNPATH_ORG_ID`（SignPath 組織 ID）
   この2つが揃った時点で release.yml の署名ステップが有効化される。
7. 次回リリース（タグ push）で署名要求が自動送信される。
   SignPath 上で内容を確認して手動承認すると、署名済み exe が
   zip に入って公開される。承認待ちの間ワークフローは最大
   1時間待つ。リハーサル（release-verify ブランチ）では署名
   要求は送られない。
8. 署名が有効化されたら README の「申請準備中/未署名」の文面を
   更新し、Smart App Control 有効機で起動確認する。

## 未確定事項

- 単独メンテナ体制（全役割同一人物）の可否
- 評判審査の結果（最大のリスク）
- 申請フォームの現行 URL と必須項目
- Artifact configuration の正確な XML 形式（SignPath UI で
  作成時に確認）
