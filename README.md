# MultiMouse for Linux

複数のマウスを、それぞれ独立したポインタとして同時に使える Linux（X11）用ソフトウェア。Windows 版と同じ設定ファイルと機能を持つ。

> **使い方と機能の詳細は [ヘルプ](help/help-ja.md)**（English: [help/help-en.md](help/help-en.md)）を参照。アプリの「ヘルプ (F1)」と同じ内容である。
> この README では、概要・導入・開発の手順だけを扱う。Windows 版との違いは、ヘルプの「Linux 版の制限」にある。

このブランチ（`main-linux`）は Linux 版のソースである。Windows 版のソースは `main` にある。

## 目次

1. [できること](#できること)
2. [動作環境](#動作環境)
3. [導入](#導入)
4. [困ったとき](#困ったとき)
5. [開発](#開発)
6. [現在の状態](#現在の状態)
7. [ライセンス](#ライセンス)

## できること

- マウスを 2 台つなぐとポインタが 2 つ現れ、それぞれを別々に動かしてクリックできる。X11 のマルチポインタ（MPX）を使うため、どのポインタも本物のポインタとして働く。
- ポインタごとに速度・見た目・使えるディスプレイを設定できる。
- 発表中の画面への書き込み、オートクリックやマクロなども、Windows 版と同じように使える。

## 動作環境

- Ubuntu・Debian を中心に作っている（Fedora・Arch でも動く想定）
- X11（Xorg）のセッション。Wayland では動かない
- Python 3.9 以降と、Python 用の GTK 3。足りなければインストーラーが入れる

Ubuntu 24.04 はログイン画面の歯車から「Ubuntu on Xorg」を選ぶ。Ubuntu 25.10 以降の標準のデスクトップには X11 のセッションがない。その場合の方法は、ヘルプの「動作環境」にある。

## 導入

> [!NOTE]
> Linux 版は、実機での動作をまだ確認できていない（仮想の X サーバーでのテストのみ）。実機で試して結果を知らせてくれる協力者を募集している。結果や不具合は [Issues](https://github.com/momohann/multiple_mouce/issues) へ。試す前に「[困ったとき](#困ったとき)」の操作を確認しておくこと。

### 1. 形式を選ぶ

| 形式 | 特徴 | ファイル |
|---|---|---|
| ダウンロードキット（推奨） | 1 つのファイル。実行すると自分のユーザーにインストールする | `MultiMouse-Linux-Setup.sh` |
| zip 形式 | 展開したフォルダーで、インストールせずに使える | `MultiMouse-Linux-portable.zip` |

どちらも配布ブランチ [`claude/linux`](https://github.com/momohann/multiple_mouce/tree/claude/linux) と [Releases](https://github.com/momohann/multiple_mouce/releases)（`linux-v0.6.0` など）にある。機能は同じで、インストールしたものは自動で更新できる。

### 2. インストールする

- **ダウンロードキット**: 端末で `sh MultiMouse-Linux-Setup.sh` を実行する。
- **zip 形式**: 展開した `MultiMouse` フォルダーで `./multimouse.py` を実行する（インストールするときは `./install.sh`）。

必要なパッケージが足りないときは、インストーラーが一覧を示し、確認のうえシステムのパッケージ管理（Ubuntu・Debian では apt）で入れる。管理者のパスワードが必要なのはこのときだけで、MultiMouse 自体は自分のホームフォルダーに入る。

### 3. 使い始める

1. アプリの一覧の **MultiMouse** を起動する（端末からは `multimouse`）。
2. 各マウスを動かすと、それぞれのポインタが現れる。
3. 設定画面の左の一覧でポインタを選び、右のページで設定する。変更はすぐに反映・保存される。
4. 設定画面を閉じても動作は続く。終了するには、トレイメニューの「終了」を選ぶ。

更新とアンインストールの方法は、ヘルプの「全体設定」（メンテナンス）と「アンインストール」にある。

## 困ったとき

ポインタが思いどおりに動かないときは、まず `Ctrl+Alt+Shift+F12` を押す。マルチポインタがオフになり、入力デバイスが元の状態に戻る。

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタのオン / オフ |
| Shift を押しながら起動、または `multimouse --safe` | セーフモード（ポインタの機能を止め、設定画面だけを開く） |
| `multimouse --restore` | 動作中の MultiMouse を終了し、入力デバイスの設定を元に戻す |

症状ごとの対処は、ヘルプの「トラブルシューティング」にある。

## 開発

### 必要なもの

- Python 3.9 以降、PyGObject（GTK 3・cairo 対応）、libXi・libXtst・libXfixes・libXrandr
- テスト用: Xvfb（`xvfb-run`）、pyflakes

Ubuntu・Debian では次のコマンドで入る。

```bash
sudo apt install python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-ayatanaappindicator3-0.1 libxi6 libxtst6 libxfixes3 libxrandr2 xvfb xauth pyflakes3
```

### 実行とテスト

ビルドは不要で、このフォルダーで `./multimouse.py` を実行すれば動く。テストは次のとおり。X サーバーが必要なテスト（`tests/test_x11.py`）は、`DISPLAY` がないと飛ばされる。

```bash
xvfb-run -a -s "-screen 0 1920x1080x24 +extension RANDR" python3 -m unittest discover -s tests -t . -v
```

GitHub Actions では、静的検査と、Xvfb の上での全テスト（X のテストを飛ばさない設定）を行う。

### ソースの構成

| パス | 内容 |
|---|---|
| `multimouse.py` | 起動用のスクリプト |
| `multimouse/x11.py` | Xlib・XInput2・XFixes・XRandR・XTest の ctypes バインディング |
| `multimouse/engine.py` | ポインタの管理（マスターポインタの作成、デバイスの設定、ボタン、自動操作など） |
| `multimouse/config.py` | 設定（Windows 版と同じ JSON 形式）、プロファイル、バックアップ |
| `multimouse/devices.py`、`gamepad.py` | 入力デバイスを物理デバイスごとにまとめる処理、ゲームパッド（evdev） |
| `multimouse/overlay.py` | ポインタの印、書き込み、スポットライト、拡大鏡 |
| `multimouse/ui_*.py`、`tray.py` | 設定画面、ヘルプ、デバイスのテスト、トレイ（GTK 3） |
| `multimouse/maintenance.py` | 更新の確認と適用、自動起動 |
| `multimouse/icons/` | アイコン（Windows 版のアイコンから `tools/make_icons.py` で作る） |
| `help/` | ヘルプの原稿（Markdown） |
| `lang/en.txt` | 英語の表示用の対訳表 |
| `install.sh` | インストールとアンインストール（足りないパッケージの導入を含む） |
| `dist/README.md` | 配布ブランチの README の原稿 |
| `tests/` | ユニットテストと、X サーバーを使うテスト |
| `tools/` | 対訳表と `version.json` の点検・生成、配布物（ダウンロードキットと zip）の作成 |
| `docs/` | 設計資料・変更履歴・実機での確認項目・検討資料 |

### 変更したとき

| 変更 | 手順 |
|---|---|
| 画面に出る日本語を追加・変更した | `python3 tools/i18n_strings.py` で英訳のないものを調べ、`lang/en.txt` に加える |
| 配布するファイルを変更した | `python3 tools/make_version.py` で `version.json` を作り直す（テストで一致を確かめる） |
| 新しい版を出す | `multimouse/__init__.py` の `VERSION` を上げ、`docs/CHANGELOG.md` に節を加え、`version.json` を作り直す |

### 配布ブランチへの公開とリリース

| コミットメッセージに含める語 | GitHub Actions が行うこと |
|---|---|
| `[publish-linux]` | テストの後、配布ブランチ `claude/linux` を更新する（プログラム、`version.json`、ダウンロードキット、zip、`SHA256SUMS.txt`、README） |
| `[release]` | 配布ブランチのファイル（作り直さない）で、GitHub のリリース `linux-v<版>` を作る。説明文は `tools/make_dist.py` が作る |

- 両方を含めると、配布ブランチを更新した後にリリースを作る。
- インストール済みの MultiMouse は、配布ブランチの `version.json` で更新を確かめる。`[publish-linux]` でプッシュした時点で更新が届くため、テストが通ってから公開する。

### 資料

| 資料 | 内容 |
|---|---|
| [docs/DESIGN.md](docs/DESIGN.md) | 設計（仕組み、元に戻す処理、X のエラー、更新） |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 変更履歴 |
| [docs/VERIFY.md](docs/VERIFY.md) | 実機での確認項目 |
| [docs/WAYLAND.md](docs/WAYLAND.md) | Wayland への対応の検討 |
| [docs/CPP.md](docs/CPP.md) | C++ で作り直す場合の検討 |

## 現在の状態

- バージョン 0.6.0（同じ機能を持つ Windows 版と同じ番号）。テストは Xvfb で確認済み（ウィンドウの合成ありとなしの両方）。
- 実機での動作は未確認（確認項目は [docs/VERIFY.md](docs/VERIFY.md)）。協力者を募集している。
- X11 のアプリの多くはポインタが 1 つである前提で作られているため、複数のポインタで同時に操作すると、アプリによっては動きが不安定になる。

## ライセンス

[MIT License](LICENSE)。利用・改変・再配布は自由である。再配布するときは著作権表示とライセンスの文面を含めること。無保証である。
