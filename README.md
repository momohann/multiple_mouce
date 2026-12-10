# MultiMouse for Linux

複数のマウスを、それぞれ独立したポインタとして同時に使える Linux（X11）用ソフトウェア。Windows 版と同じ設定ファイルと機能を持つ。

> **使い方と機能の詳細は [ヘルプ](help/help-ja.md)**（English: [help/help-en.md](help/help-en.md)）を参照。アプリの「ヘルプ (F1)」と同じ内容である。
> Windows 版との違いは、ヘルプの「Linux 版の制限」にまとめてある。
> この README では、概要・導入・開発の手順だけを扱う。

このブランチ（`claude/linux`）は Linux 版の配布用で、Windows 版（`main`）とは別に公開している。

## 目次

1. [できること](#できること)
2. [動作環境](#動作環境)
3. [導入](#導入)
4. [困ったとき](#困ったとき)
5. [開発](#開発)
6. [現在の状態](#現在の状態)

## できること

- マウスを 2 台つなぐとポインタが 2 つ現れ、それぞれを別々に動かしてクリックできる。X11 のマルチポインタ（MPX）を使うため、どのポインタも本物のポインタとして働く。
- ポインタごとに速度・ボタンの割り当て・見た目・使えるディスプレイを設定できる。
- 発表中の画面への書き込み、スポットライト、オートクリックやマクロなども Windows 版と同じように使える。

## 動作環境

| 項目 | 条件 |
|---|---|
| セッション | X11（Xorg）。Wayland では動かない |
| Python | 3.8 以降 |
| ライブラリ | GTK 3 と PyGObject（cairo 対応を含む）、libXi・libXtst・libXfixes・libXrandr |
| 任意 | AppIndicator（パネルのアイコン用）、ウィンドウの合成（書き込み・スポットライト用） |

ディストリビューションごとの入れ方:

```bash
# Debian / Ubuntu
sudo apt install python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-ayatanaappindicator3-0.1 libxi6 libxtst6 libxfixes3 libxrandr2
```

```bash
# Fedora
sudo dnf install python3-gobject python3-cairo gtk3 libayatana-appindicator-gtk3 libXi libXtst libXfixes libXrandr
```

```bash
# Arch
sudo pacman -S python-gobject python-cairo gtk3 libayatana-appindicator libxi libxtst libxfixes libxrandr
```

## 導入

> [!IMPORTANT]
> 実機での動作検証は未実施である（仮想の X サーバーでのみ確認）。試す前に「[困ったとき](#困ったとき)」の操作を確認しておくこと。

### 1. 入手する

[リリース linux-v0.5.2](https://github.com/momohann/multiple_mouce/releases/tag/linux-v0.5.2) から、次のどちらかをダウンロードする。

| 形式 | ファイル | 特徴 |
|---|---|---|
| ダウンロードキット（推奨） | [`MultiMouse-Linux-Setup.sh`](https://github.com/momohann/multiple_mouce/releases/download/linux-v0.5.2/MultiMouse-Linux-Setup.sh) | 1 つのファイル。実行すると、自分のユーザーにインストールする |
| zip 形式 | [`MultiMouse-Linux-portable.zip`](https://github.com/momohann/multiple_mouce/releases/download/linux-v0.5.2/MultiMouse-Linux-portable.zip) | 展開したフォルダーで、インストールせずに使える。インストールもできる |

どちらも中身は同じで、各ファイルの SHA-256 はリリースの `SHA256SUMS.txt` にある。このブランチを `git clone` しても、zip と同じファイル一式が手に入る。

### 2. インストールする（または、そのまま使う）

| 形式 | 実行するもの |
|---|---|
| ダウンロードキット | `sh MultiMouse-Linux-Setup.sh` |
| zip 形式でインストールする | 展開した `MultiMouse` フォルダーで `./install.sh` |
| zip 形式でインストールせずに使う | 展開した `MultiMouse` フォルダーで `./multimouse.py` |

- 足りないパッケージがあれば、入れ方が表示される。調べるだけなら `--check` を付ける（例: `sh MultiMouse-Linux-Setup.sh --check`）。
- インストールは自分のユーザーだけに行う。root は使わない。
- インストールすると、プログラムは `~/.local/share/multimouse/`、コマンドは `~/.local/bin/multimouse` に置かれ、アプリの一覧に「MultiMouse」と「MultiMouse Help」が加わる。

### 3. 使い始める

1. アプリの一覧から **MultiMouse** を起動する（端末からは `multimouse`。インストールせずに使うときは `./multimouse.py`）。
2. 各マウスを動かすと、それぞれのポインタが現れる。最初に動かしたマウスがシステムのポインタを動かす。
3. 設定画面の左の一覧でポインタを選び、右のページで設定する。変更はすぐに反映・保存される。
4. 設定画面を閉じても動作は続く。終了するには、トレイメニューの「終了」を選ぶ。

### 4. 更新・アンインストール

| 操作 | 方法 |
|---|---|
| 更新 | 全体設定の「メンテナンス」で「今すぐ確認」→「更新する」。または新しいダウンロードキットを実行する |
| アンインストール | `sh MultiMouse-Linux-Setup.sh --uninstall`、または `~/.local/share/multimouse/install.sh --uninstall`（入力デバイスの設定を元に戻してから削除する） |
| 設定も消す | 上のどちらかに `--purge` を付ける |
| インストールせずに使っていたとき | 全体設定「基本」の「ログイン時に起動する」をオフにして終了し、フォルダーを削除する |

## 困ったとき

ポインタが思いどおりに動かないときは、まず `Ctrl+Alt+Shift+F12` を押す。マルチポインタがオフになり、入力デバイスが元の状態に戻る。

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタのオン / オフ |
| `Ctrl+Alt+Shift+M` | トレイメニューをポインタの位置に開く（パネルにアイコンが出ないとき） |
| Shift を押しながら起動、または `multimouse --safe` | セーフモード（ポインタの機能を止め、設定画面だけを開く） |
| `multimouse --restore` | 動作中の MultiMouse を終了し、入力デバイスの設定を元に戻す |

症状ごとの対処は、ヘルプの「トラブルシューティング」にある。

## 開発

### 構成

| パス | 内容 |
|---|---|
| `multimouse.py` | 起動用のスクリプト（`--minimized` `--settings` `--show-help` `--safe` `--restore` `--quit` `--version`） |
| `multimouse/x11.py` | Xlib・XInput2・XFixes・XRandR・XTest の ctypes バインディング |
| `multimouse/engine.py` | ポインタの管理（マスターポインタの作成、デバイスの設定、ボタン、自動操作など） |
| `multimouse/config.py` | 設定（Windows 版と同じ JSON 形式）、プロファイル、バックアップ |
| `multimouse/devices.py` | 入力デバイスを物理デバイスごとにまとめる（USB / Bluetooth の 1 台 = 1 ポインタ） |
| `multimouse/overlay.py` | ポインタの印、書き込み、スポットライト、拡大鏡 |
| `multimouse/ui_*.py`、`tray.py` | 設定画面、ヘルプ、デバイスのテスト、トレイ（GTK 3） |
| `multimouse/maintenance.py` | 更新の確認と適用、自動起動 |
| `multimouse/deps.py` | 必要なパッケージの確認（起動時と `install.sh --check` で共用） |
| `help/` | ヘルプの原稿（Markdown） |
| `lang/en.txt` | 英語の表示用の対訳表 |
| `install.sh` | インストールとアンインストール |
| `version.json` | 自動更新用の版とファイルの SHA-256 |
| `tests/` | ユニットテストと、X サーバーを使うテスト |
| `tools/` | 対訳表と `version.json` の点検・生成、リリースのファイル（ダウンロードキットと zip）の作成 |
| `docs/` | 設計メモ・変更履歴・実機での確認項目 |

### テスト

このフォルダーで実行する。X サーバーが必要なテスト（`tests/test_x11.py`）は、`DISPLAY` がないと飛ばされる。

```bash
xvfb-run -a -s "-screen 0 1920x1080x24 +extension RANDR" python3 -m unittest discover -s tests -t . -v
```

このブランチにプッシュすると、GitHub Actions が Xvfb の上で同じテストを行う（X のテストを飛ばさないよう `MM_REQUIRE_X=1` を付ける）。

### 変更したときの手順

| 変更 | 手順 |
|---|---|
| 画面に出る日本語を追加・変更した | `python3 tools/i18n_strings.py` で英訳のないものを調べ、`lang/en.txt` に加える |
| 配布するファイルを変更した | `python3 tools/make_version.py` で `version.json` を作り直す（テストで一致を確認する） |
| 新しい版を出す | `multimouse/__init__.py` の `VERSION` を上げ、`docs/CHANGELOG.md` に節を加え、README の入手先のリンクを新しい版にし、`version.json` を作り直す。コミットメッセージに `[release]` を含めてプッシュする |

- `[release]` を含むプッシュでは、テストが通った後に GitHub Actions が `tools/make_dist.py` でダウンロードキットと zip を作り、リリース `linux-v<版>` を作る（同じ版で再び実行すると、ファイルを置き換える）。
- インストール済みの MultiMouse は、このブランチの `version.json` で更新を確かめる。`VERSION` を上げてプッシュした時点で更新が届くため、版を上げるのはテストが通ってからにする。

### 資料

| 資料 | 内容 |
|---|---|
| [docs/DESIGN.md](docs/DESIGN.md) | 設計（仕組み、元に戻す処理、X のエラー、更新） |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 変更履歴 |
| [docs/VERIFY.md](docs/VERIFY.md) | 実機での確認項目 |

## 現在の状態

- バージョン 0.5.2（同じ機能を持つ Windows 版と同じ番号）。テストは Xvfb で確認済み（ウィンドウの合成ありとなしの両方）。
- 実機での動作検証は未実施（確認項目は [docs/VERIFY.md](docs/VERIFY.md)）。
- X11 のアプリの多くはポインタが 1 つである前提で作られているため、複数のポインタで同時に操作すると、アプリによっては動きが不安定になる。
