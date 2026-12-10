# MultiMouse for Linux（配布）

複数のマウスを、それぞれ独立したポインタとして同時に使える Linux（X11）用ソフトウェアの配布ブランチ。Windows 版と同じ設定ファイルと機能を持つ。

> **使い方と機能の詳細は [ヘルプ](help/help-ja.md)**（English: [help/help-en.md](help/help-en.md)）を参照。インストール後は、アプリの「ヘルプ (F1)」でも開ける。

- バージョン: 0.6.0
- ソース: `main-linux` のコミット `f68c2e5`

## 目次

1. [ファイル](#ファイル)
2. [動作環境](#動作環境)
3. [インストール](#インストール)
4. [困ったとき](#困ったとき)
5. [更新と削除](#更新と削除)
6. [関連リンク](#関連リンク)

## ファイル

| ファイル | 内容 |
|---|---|
| [`MultiMouse-Linux-Setup.sh`](MultiMouse-Linux-Setup.sh) | ダウンロードキット（推奨）。1 つのファイルで、実行すると自分のユーザーにインストールする |
| [`MultiMouse-Linux-portable.zip`](MultiMouse-Linux-portable.zip) | zip 形式。展開したフォルダーで、インストールせずに使える |
| `multimouse.py`、`multimouse/`、`help/`、`lang/`、`install.sh` | プログラム（zip の中身と同じ。自動更新はここから取得する） |
| `version.json` | 自動更新用の情報 |
| `SHA256SUMS.txt` | キットと zip のハッシュ値 |
| `docs/CHANGELOG.md` | 変更履歴 |
| `LICENSE` | ライセンス（MIT） |

同じファイルは [Releases](https://github.com/momohann/multiple_mouce/releases)（`linux-v0.6.0` など）からも入手できる。

## 動作環境

- Ubuntu・Debian を中心に作っている（Fedora・Arch でも動く想定）
- X11（Xorg）のセッション。Wayland では動かない
- Python 3.9 以降と、Python 用の GTK 3。足りなければインストーラーが入れる

Ubuntu 24.04 はログイン画面の歯車から「Ubuntu on Xorg」を選ぶ。Ubuntu 25.10 以降の標準のデスクトップには X11 のセッションがない。その場合の方法は、ヘルプの「動作環境」にある。

## インストール

> [!NOTE]
> Linux 版は、実機での動作をまだ確認できていない（仮想の X サーバーでのテストのみ）。実機で試して結果を知らせてくれる協力者を募集している。結果や不具合は [Issues](https://github.com/momohann/multiple_mouce/issues) へ。試す前に「[困ったとき](#困ったとき)」の操作を確認しておくこと。

| 形式 | 実行するもの |
|---|---|
| ダウンロードキット | 端末で `sh MultiMouse-Linux-Setup.sh` |
| zip 形式でインストールせずに使う | 展開した `MultiMouse` フォルダーで `./multimouse.py` |
| zip 形式でインストールする | 展開した `MultiMouse` フォルダーで `./install.sh` |

- 必要なパッケージが足りないときは、インストーラーが一覧を示し、確認のうえシステムのパッケージ管理（Ubuntu・Debian では apt）で入れる。管理者のパスワードが必要なのはこのときだけである。確認せずに入れるときは `--yes`、入れないときは `--no-deps` を付ける。
- MultiMouse 自体は自分のホームフォルダーに入る（プログラムは `~/.local/share/multimouse/`、コマンドは `~/.local/bin/multimouse`）。
- インストール後は、アプリの一覧の **MultiMouse** を起動する。各マウスを動かすと、それぞれのポインタが現れる。

## 困ったとき

ポインタが思いどおりに動かないときは、まず `Ctrl+Alt+Shift+F12` を押す。マルチポインタがオフになり、入力デバイスが元の状態に戻る。

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタのオン / オフ |
| Shift を押しながら起動、または `multimouse --safe` | セーフモード（ポインタの機能を止め、設定画面だけを開く） |
| `multimouse --restore` | 動作中の MultiMouse を終了し、入力デバイスの設定を元に戻す |

症状ごとの対処は、ヘルプの「トラブルシューティング」にある。

## 更新と削除

| 操作 | 方法 |
|---|---|
| 更新 | 新しいバージョンの通知から更新する。全体設定の「メンテナンス」で確認してもよい。新しいダウンロードキットを実行しても更新できる |
| アンインストール | `sh MultiMouse-Linux-Setup.sh --uninstall`、または `~/.local/share/multimouse/install.sh --uninstall`。入力デバイスの設定を元に戻してから削除する |
| 設定も消す | 上のどちらかに `--purge` を付ける |

## 関連リンク

- [変更履歴](docs/CHANGELOG.md)
- [ソースコード（main-linux）](https://github.com/momohann/multiple_mouce/tree/main-linux)
- [Windows 版](https://github.com/momohann/multiple_mouce)
