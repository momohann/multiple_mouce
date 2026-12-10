# MultiMouse

複数のマウス・ペン・タッチを、それぞれ独立したポインタとして同時に使える Windows 用ソフトウェア。

> **使い方と機能の詳細は [ヘルプ](help/help-ja.md)**（English: [help/help-en.md](help/help-en.md)）を参照。アプリの「ヘルプ (F1)」と同じ内容である。
> この README では、概要・導入・開発の手順だけを扱う。

## 目次

1. [できること](#できること)
2. [動作環境](#動作環境)
3. [導入](#導入)
4. [困ったとき](#困ったとき)
5. [開発](#開発)
6. [現在の状態](#現在の状態)
7. [ライセンス](#ライセンス)

## できること

- マウスを 2 台つなぐとポインタが 2 つ現れ、それぞれを別々に動かしてクリックできる。ペン 1 本、タッチの指 1 本もそれぞれポインタになる。
- ポインタごとに速度・見た目・使えるウィンドウやディスプレイを設定できる。
- 2 人での同時ドラッグ、発表中の画面への書き込み、オートクリックやマクロなどにも使える。

## 動作環境

- Windows 10 1809 以降 / Windows 11（64 ビット）
- 追加のランタイムは不要

## 導入

> [!NOTE]
> 実機の Windows で動作を確認している。思いどおりに動かないときに備えて、「[困ったとき](#困ったとき)」の操作を先に確認しておくとよい。

### 1. 版を選ぶ

| 版 | 特徴 | 入手先 |
|---|---|---|
| 標準版（推奨） | インストールして使う。「インストールされているアプリ」から変更・削除できる | [`claude/win64-exe`](https://github.com/momohann/multiple_mouce/tree/claude/win64-exe) の `MultiMouse-Setup.exe` |
| ポータブル版 | インストールせず、展開したフォルダーで使う | [`claude/win64-portable`](https://github.com/momohann/multiple_mouce/tree/claude/win64-portable) の `MultiMouse-portable.zip` |

どちらも機能は同じで、新しいバージョンが出ると同じ版のまま更新できる。
同じファイルは [Releases](https://github.com/momohann/multiple_mouce/releases)（`v0.6.0` など）からも入手できる。

### 2. 起動する

- **標準版**: `MultiMouse-Setup.exe` を実行し、種類（すべてのユーザー / 自分だけ）と機能を選んで「完了」を押す。
- **ポータブル版**: zip を展開し、`MultiMouse\MultiMouse.exe` を実行する。

署名がないため、SmartScreen の警告が出ることがある。「詳細情報」→「実行」で起動できる。
Windows Defender に検出された場合の対処は、ヘルプの「ファイルとセキュリティ」にある。

### 3. 使い始める

1. 各マウスを動かすと、それぞれのポインタが現れる。
2. 設定画面の左の一覧でポインタを選び、右のページで設定する。変更はすぐに反映・保存される。
3. 設定画面を閉じても動作は続く。終了するには、トレイアイコンを右クリックして「終了」を選ぶ。

更新とアンインストールの方法は、ヘルプの「全体設定」（メンテナンス）と「アンインストール」にある。

## 困ったとき

ポインタが思いどおりに動かないときは、まず `Ctrl+Alt+Shift+F12` を押す。マルチポインタがオフになり、通常のマウスに戻る。

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタのオン / オフ |
| Shift を押しながら起動 | セーフモード（ポインタの機能を止め、設定画面だけを開く） |
| `MultiMouse.exe --restore` | カーソルと Windows のマウス設定を元に戻す |

症状ごとの対処は、ヘルプの「トラブルシューティング」にある。

## 開発

### 必要なもの

- Windows: Visual Studio 2022（「C++ によるデスクトップ開発」）と CMake 3.20 以降
- Linux: MinGW-w64（クロスビルド）、またはテストだけなら g++ と CMake

### ビルド

Visual Studio:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

MinGW-w64（Linux からのクロスビルド）:

```bash
cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
```

`bin\` にできるもの:

| ファイル | 内容 |
|---|---|
| `MultiMouse.exe` | 本体（`lang\en.txt` と組で英語表示） |
| `MultiMouse-Setup.exe` | 標準版のセットアップ（必要なファイルをすべて内蔵） |
| `MultiMouse-portable.zip` | ポータブル版 |

### テスト

OS に依存しない部分（設定、座標計算、マクロ、更新情報、ヘルプの書式、英訳の過不足など）は Linux / macOS でもテストできる。

```bash
cmake -S . -B build-linux && cmake --build build-linux && ctest --test-dir build-linux
```

GitHub Actions では、MSVC ビルド、ユニットテスト、インストールとアンインストールの検査（何も残らないこと）を行う。

### ソースの構成

| パス | 内容 |
|---|---|
| `src/core/` | OS に依存しない処理（設定、JSON、マクロ、ヘルプの書式など） |
| `src/engine/` | 入力の受け取り、ポインタの計算と描画、クリックの送出 |
| `src/platform/` | Windows API を使う処理（補助サービス、UI Access、更新の取得など） |
| `src/ui/` | 設定画面、ヘルプのウィンドウ、トレイ |
| `src/setup/` | セットアップ |
| `help/` | ヘルプの原稿（Markdown）。ビルド時に本体へ埋め込む |
| `lang/en.txt` | 英語の表示用の対訳表 |
| `dist/` | 配布ブランチの README |
| `tests/` | ユニットテストと、CI のインストール検査 |
| `docs/` | 仕様書・設計資料・変更履歴・実機確認項目 |

### 配布ブランチへの公開

コミットメッセージに `[publish-exe]` を含めてプッシュすると、GitHub Actions が MSVC でビルド・テストしたうえで、2 つの配布ブランチを更新する。

| ブランチ | 内容 |
|---|---|
| `claude/win64-exe` | 標準版（セットアップ） |
| `claude/win64-portable` | ポータブル版（展開済みのファイルと zip） |

どちらにも `version.json`（自動更新用）、`SHA256SUMS.txt`、ヘルプ、変更履歴を置く。更新の説明文は `.github/exe-branch/update-notes.txt` で書く。

### リリース

リリースは `main` で作る。開発ブランチを `main` にマージするとき、マージのコミットメッセージに `[release]` を含めると、GitHub Actions が配布ブランチのファイル（再ビルドはしない）で GitHub のリリース `v<版>` を作る。

- 添付するもの: `MultiMouse-Setup.exe`、`MultiMouse-portable.zip`、`MultiMouse-Cleanup.zip`、`SHA256SUMS.txt`
- 説明文: 概要とファイルの一覧だけを載せ、詳しくは README を案内する（`.github/exe-branch/release.py`）。その版の節が `docs/CHANGELOG.md` にないと止まる
- 配布ブランチが同じ版になっていないと止まる。先に `[publish-exe]` で公開しておく。同じ版で再び実行すると、ファイルと説明文を置き換える

### 設計資料

| 資料 | 内容 |
|---|---|
| [docs/SPEC.md](docs/SPEC.md) | 仕様（全設定項目、セットアップ、コマンドライン、ファイルの場所、制限事項） |
| [docs/DESIGN.md](docs/DESIGN.md) | 設計（仕組み、スレッド、安全装置、配布） |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 変更履歴 |
| [docs/VERIFY.md](docs/VERIFY.md) | 実機での確認項目 |
| [docs/RECEIVER.md](docs/RECEIVER.md) | 1 つのレシーバーにつないだ複数のマウスを分ける方法の検討 |

## 現在の状態

- バージョン 0.6.0。ビルドとユニットテストは CI で確認済み。
- 実機の Windows で動作を確認している（版ごとの確認項目は [docs/VERIFY.md](docs/VERIFY.md)）。
- アプリが受け取れるマウスカーソルは 1 つしかない。このため、複数のポインタで同時にホバーやドラッグをすると、アプリによっては想定外の動作になる。その他の制限は [docs/SPEC.md](docs/SPEC.md) の「制限事項」を参照。

## ライセンス

[MIT License](LICENSE)。利用・改変・再配布は自由である。再配布するときは著作権表示とライセンスの文面を含めること。無保証である。
