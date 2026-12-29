[English](README.en.md) | [日本語](README.md)

[![windows](https://github.com/renatus-novus-x/omnimsg/workflows/windows/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Awindows)
[![macos](https://github.com/renatus-novus-x/omnimsg/workflows/macos/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Amacos)
[![ubuntu](https://github.com/renatus-novus-x/omnimsg/workflows/ubuntu/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Aubuntu)

# <img src="assets/PNG/omnimsg-256x256.png" width="48" align="middle" alt="omnimsg アイコン"> Omni Messenger

Omni Messenger（omnimsg）は、サーバーなしで使える軽量なクロスプラットフォーム LAN メッセンジャーです。

![Windows と SX-Window でメッセージとファイルをやり取りする omnimsg のデモ](docs/demo-windows-sx.gif)

![NetBSD/x68k と Windows でメッセージとファイルをやり取りする omnimsg のデモ](docs/demo-netbsd-windows.gif)

- 同一サブネット内でのテキストチャット（UDP ブロードキャスト）
- ファイル転送（UDP でファイルを案内し、受信側が TCP でダウンロード）
- ニックネーム、チャット、ファイル名の日本語対応（通信には Shift_JIS を使用。[通信仕様](docs/protocol.md)を参照）
- サーバー不要
- Windows、macOS、Linux、X68000（Human68k／SX-Window、elf2x68k／elf2x68k-sx + libsocket）、NetBSD/x68k に対応

構成
----

コンソール、FLTK GUI、SX-Window の3つのフロントエンドが、コールバックを介して共通のコアを使います。各プラットフォームの違いは、コアの下の互換レイヤーで吸収します。

![Omni Messenger の構成](docs/architecture-ja.png)

[英語版の構成図](docs/architecture-en.png)

使い方
------

対話モードでチャットするには、次のように起動します。

```bash
  omnimsg --nick Alice --broadcast 192.168.0.255
  omnimsg --nick Bob   --broadcast 192.168.0.255
```

メッセージを1件だけ送信して終了するには、`--send` を使います。

```bash
  omnimsg --nick Alice --broadcast 192.168.0.255 --send "hello"
```

### 起動オプション

```text
  --nick <name>            ニックネーム（既定はホスト名。X68000 では OS 名）
  --port <port>            UDP ポート（既定は 24250。ファイル転送の TCP はその次のポート）
  --broadcast <ip[,ip...]> ブロードキャスト先（既定は各サブネットのブロードキャストアドレス。
                           取得できない場合は 255.255.255.255）
  --send <text>           メッセージを1件送信して終了
  --help                  ヘルプを表示
```

### 対話モードのコマンド

```text
  /help                ヘルプを表示
  /quit                終了
  /members             LAN のメンバー一覧を表示（自分を含む）
  /send <path>         LAN 上の全員にダウンロード可能なファイルを案内
  /files               他のメンバーから案内されたファイルの一覧を表示
  /get <id>            ファイルをダウンロードし、recv_<name> として保存
                       X68000 では 8.3 形式の R<name><number> として保存
                       既存のファイルは上書きしない
  /cancel              ダウンロード中の転送を中止
```

転送中もチャットと在席確認は止まりません（X68000 を除く）。進捗はパーセントで表示され、GUI では Get ボタンが転送中 Cancel に変わります。

X68000 の `/send` では、TCP の待受を開かずに1台の受信側へ転送します。ポート番号を `0` としてファイルを案内し、受信側から要求が来たら、X68000 側から受信側へ接続してファイルを送ります（reverse-fetch）。受信側に TCP の待受が必要なため、X68000 同士のファイル転送には対応していません。X68000 と Windows、macOS、Ubuntu の間では、どちらの方向にも転送できます。

自分が送信したメッセージは画面に1回だけ表示されます。同じ端末から自分のニックネームで送られたパケットは受信時に除外するため、異なる `--nick` を指定すれば、同じ端末で2つのインスタンスを使えます。自分自身は起動時に `(self)` として登録され、自端末からのブロードキャストが返らない環境でもメンバー一覧に表示されます。

ニックネーム、メッセージ、ファイル名は Shift_JIS で通信します。X68000 と日本語の Windows コンソール（CP932）ではそのまま扱い、macOS と Linux では UTF-8 の端末との間で自動変換します。Shift_JIS で表現できない文字は、その文字のままでは送信できません。

デモモード
----------

GUI 版には、2台の端末でチャットとファイル転送を自動実演するデモモードがあります。相手が見つかると、IP アドレス、次にニックネームの順に比較して小さい側が日本語で挨拶します。相手が自己紹介した後、さらに2行のメッセージをやり取りします。最初に挨拶した側が `demo-hello.txt` を案内し、相手が自動でダウンロードして受信を確認します。各段階の待ち時間は最大約20秒です。タイムアウト時はデモが終了し、アプリは引き続き使えます。

- FLTK GUI は `omnimsg-gui --demo` で起動します。
- SX-Window GUI は、アプリの起動先フォルダーに `DEMO` という名前のファイルを置きます。SX-Window のデスクトップからの起動では引数を渡せないためです。

デモモードは GUI 版に搭載されています。

ダウンロード
------------

最新のコンソール版と GUI 版は [GitHub Releases](https://github.com/renatus-novus-x/omnimsg/releases/latest) からダウンロードできます。

- Windows x64
- macOS Universal（Intel / Apple Silicon）
- Ubuntu x64
- X68000（Human68k コンソール / SX-Window）
- NetBSD/x68k（コンソール / FLTK GUI。日本語フォント同梱）

Windows 版は現在コード署名を行っていないため、スマート アプリ コントロールが有効な Windows 11 では起動がブロックされる場合があります（署名の申請準備中です）。セキュリティ機能のため、無効化はおすすめしません。

代替として、WSL（Windows Subsystem for Linux）上の Ubuntu で Ubuntu 版を動かすこともできます。ただし WSL2 の既定の NAT 方式では LAN のブロードキャストが届かず、他の端末を見つけられません。Windows 11 では、ミラーモードにすると WSL が LAN と同じネットワークに見えるようになります。PowerShell で次を実行して設定し、`wsl --shutdown` の後に Ubuntu を起動し直してください。

```powershell
Set-Content -Path "$env:USERPROFILE\.wslconfig" -Value "[wsl2]`nnetworkingMode=mirrored"
```

ミラーモードでは WSL への受信が Windows 側ファイアウォールで止められるため、管理者 PowerShell で受信許可も追加してください（UDP 24250 が在席・チャット、TCP 24251 がファイル転送用です）。

```powershell
New-NetFirewallRule -DisplayName "omnimsg UDP" -Direction Inbound -Protocol UDP -LocalPort 24250 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "omnimsg TCP" -Direction Inbound -Protocol TCP -LocalPort 24251 -Action Allow -Profile Private
```

このルールはプライベートプロファイル向けです。接続が「パブリック ネットワーク」扱いだと効かないため、`Get-NetConnectionProfile` で `NetworkCategory` を確認し、`Public` なら自宅 LAN ではプライベートへ切り替えてください（インターフェイス名は環境に合わせます）。

```powershell
Set-NetConnectionProfile -InterfaceAlias "Wi-Fi" -NetworkCategory Private
```

切り替え後、在席通知の間隔（45秒）以内に相手が Members に現れます。omnimsg-gui の再起動は不要です。

WSL の Ubuntu では GUI 版に Xft ライブラリと日本語フォントが別途必要な場合があります（`sudo apt install libxft2 fonts-noto-cjk`）。コンソール版はそのまま動きます。

macOS 版の GUI は `omnimsg.app` です。ダブルクリックで起動できます。公証（notarization）を行っていないため、初回は右クリック→「開く」が必要です。初回起動時にローカルネットワークへのアクセス許可を求められます。Finder から起動した場合、受信したファイルは `~/Downloads` に保存されます。

ビルド
------

### Windows / macOS / Linux

```bash
  cmake -S . -B build
  cmake --build build
```

コンソール版をビルドします。FLTK 1.3 が見つかる場合は、GUI 版（`omnimsg-gui`）もビルドします。FLTK GUI は Windows、macOS、Ubuntu、NetBSD-x68k で共通です。メンバー一覧、チャットログ、ファイル案内欄、入力欄を備え、レイアウトは IP Messenger を参考にしています。

GUI の日本語表示には日本語フォントが必要です。Linux では Noto Sans CJK JP を指定しており、標準の Ubuntu Desktop には含まれますが、日本語が空白の字形で表示される場合は `sudo apt install fonts-noto-cjk` で導入してください。NetBSD/x68k 版のパッケージにはフォントを同梱しています。

### X68000 のコンソール版（elf2x68k）

```bash
  make -f Makefile.x68k
```

### SX-Window 版（elf2x68k-sx 環境）

```bash
  bash sx/build_sx.sh        # omnimsg-sx.x を生成
```

### NetBSD/x68k

```bash
  sh netbsd/build_console.sh   # コンソール版（ベースシステムの cc のみ）
```

GUI 版は FLTK 1.3（pkgsrc）を入れた NetBSD/x68k 上で、Windows / macOS / Linux と同じ CMake 手順でビルドします。配布パッケージは `netbsd/make_package.sh` で作成し、日本語フォント（Noto Sans CJK JP）を同梱します。

X68000 での動作
---------------

- 受信は `SO_SOCKLENRECV` で受信バッファのデータ量を確認することで、ノンブロッキングで処理します。
- キー入力は IOCS の `_B_KEYSNS` / `_B_KEYINP` でノンブロッキングに処理します。入力中もメッセージを表示し、その後に入力途中の行を描き直します。エミュレーターでの検証結果と実機の検証状況は[開発記録](docs/development.md)を参照してください。
- 現行の elf2x68k libsocket は `poll()` を備えています。X68000 の `/send` は reverse-fetch を使うため、待受ソケットを使いません。POSIX では標準入力、UDP ソケット、TCP 待受ソケットを `poll()` で監視します。
- 待ち時間は IOCS の `_ONTIME`（TRAP #15）から得られる 1/100 秒の時刻を使い、ビジーウェイトで処理します。

ドキュメント
------------

- [通信仕様](docs/protocol.md)
- [開発記録](docs/development.md)（実装状況、既知の問題、検証結果）
- [開発ガイド](AGENTS.md)（開発者と AI アシスタント向けのプロジェクトルール）

## ライセンス

Omni Messenger は [MIT License](LICENSE) で公開しています。
GUI 版は [FLTK](https://www.fltk.org/) 1.3（LGPL、静的リンク例外付き）を静的リンクしており、配布パッケージには `FLTK-LICENSE.txt` としてそのライセンス文を同梱しています。

## Code signing policy

Windows 版のリリースバイナリは、オープンソース向け無償署名プログラム SignPath Foundation によるコード署名を予定しています（申請準備中。現行リリースは未署名です）。

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org)

- Committers and reviewers: renatus-novus-x（単独メンテナ。非コミッターからの変更はメンテナがレビューします）
- Approvers: renatus-novus-x
- Privacy policy: This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.（チャットとファイル転送は同一 LAN 内の相手とのみ行い、サーバーやテレメトリはありません）

## 謝辞

SX-Window 版のファイル選択ダイアログは、『月刊C MAGAZINE』連載「X68k活用講座 SX-WINDOWプログラミング」（吉野智興）で紹介された SFGetFile（オリジナル：山本浩一）の設計を参考に、自前で実装したものです。

本プロジェクトの開発（ビルド、エミュレータでの検証、ドキュメント整備）には、Meta のパーソナル AI エージェント Muse を活用しています。

パーソナルエージェントに興味があれば、こちらから Muse を試せます： https://muse.ai/join （参加後48時間以内に「設定」のコード入力で **RARMB6** を使うと、あなたと私の両方にボーナストークンが付きます）
