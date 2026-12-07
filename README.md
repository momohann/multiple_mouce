# MultiMouse

接続したマウス・ペン・タッチごとに独立したポインタを持たせる Windows 用ソフトウェア。
マウスを 2 台つなげばポインタは 2 つになり、それぞれ別々に移動・クリックできる。

- 対象: Windows 10 1809 以降 / Windows 11 (x64)
- 実装: C++20、Win32 API のみ (外部ライブラリなし)
- バージョン: 0.5.1

> [!WARNING]
> 実機の Windows での動作検証は未実施。確認すべき項目は [docs/VERIFY.md](docs/VERIFY.md) にまとめてある。

## ダウンロード

| 版 | ブランチ | 入手するファイル |
|---|---|---|
| 標準版 (推奨) | [`claude/win64-exe`](https://github.com/momohann/multiple_mouce/tree/claude/win64-exe) | `MultiMouse-Setup.exe` |
| ポータブル版 | [`claude/win64-portable`](https://github.com/momohann/multiple_mouce/tree/claude/win64-portable) | `MultiMouse-portable.zip` |

- 標準版は機能・コンポーネントを選んでインストールでき、「インストールされているアプリ」から変更・削除できる。
- ポータブル版は展開してそのまま使う。全機能入り。
- どちらも起動中に新しいバージョンを確認し、同じ種類の版へ更新する。

## 主な機能

- **ポインタの割り当て**: マウス 1 台、ペン 1 本、タッチの指 1 本ごとに 1 つ。USB ハブ越しのマウスも別々に扱う。
- **ポインタごとの設定**: 速度・加速、見た目 (Windows のポインターを色違いで、または独自の画像)、使うウィンドウ・タブ、移動できるディスプレイ、Windows のマウス設定の上書き。
- **同時操作**: 2 本目以降の同時押しを合成タッチで送り、2 人が同時にドラッグできる。
- **補助サービス** (任意): 管理者のウィンドウ、タスクバー、ロック画面・サインイン画面の上でもポインタを使える。
- **追加機能** (セットアップで選択): ボタンの割り当て、ジェスチャー、画面への書き込み、スポットライト、オートクリッカーとマクロ、プロファイルなど。

使い方は設定画面の「ヘルプ (F1)」で読める。各設定の詳細は [docs/SPEC.md](docs/SPEC.md)。

## 困ったときの操作

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタをオフにし、通常のマウスに戻す |
| Shift を押しながら起動 | セーフモード (ポインタ機能を止め、設定画面だけを開く) |
| `MultiMouse.exe --restore` | カーソルと Windows のマウス設定を元に戻す |

エンジンが 2 秒以上応答しないときやマウスフックが外れ続けるときは、自動で通常のマウスに戻る。キーボードは止めないため、サインイン画面では常にキーボードで操作できる。

## ビルド

### Visual Studio 2022

「C++ によるデスクトップ開発」ワークロードと CMake が必要。

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`build\bin\` に次の 3 つができる。ランタイムは静的リンク。

| ファイル | 内容 |
|---|---|
| `MultiMouse.exe` | 本体 (`lang\en.txt` と組で英語表示) |
| `MultiMouse-Setup.exe` | 標準版のセットアップ (必要なファイルをすべて内蔵) |
| `MultiMouse-portable.zip` | ポータブル版 |

### MinGW-w64 (Linux からのクロスビルド)

```bash
cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build-mingw
```

### テストのみ (Linux / macOS)

OS に依存しない部分 (設定、座標計算、判定ルール、マクロ、更新情報、ヘルプの書式、英訳の過不足など) を検査する。

```bash
cmake -S . -B build-linux && cmake --build build-linux && ctest --test-dir build-linux
```

### 配布ブランチへの公開

コミットメッセージに `[publish-exe]` を含めてプッシュすると、GitHub Actions が MSVC でビルド・テストし、次の 2 つのブランチを更新する。

- `claude/win64-exe`: セットアップ、`version.json`、`SHA256SUMS.txt`
- `claude/win64-portable`: 展開済みのポータブル版、その zip、`version.json`、`SHA256SUMS.txt`

更新の説明文は `.github/exe-branch/update-notes.txt`、各ブランチの README は `dist/` に置く。

## ディレクトリ構成

| パス | 内容 |
|---|---|
| `src/core/` | OS に依存しない処理 (設定、JSON、マクロ、ヘルプの書式など)。Linux でもテストできる |
| `src/engine/` | 入力の受け取り、ポインタの計算と描画、クリックの送出 |
| `src/platform/` | Windows API のラッパー (補助サービス、UI Access、更新の取得など) |
| `src/ui/` | 設定画面、ヘルプ、トレイ |
| `src/setup/` | セットアップ |
| `help/` | アプリに埋め込むヘルプの原稿 (日本語・英語) |
| `lang/en.txt` | 英語の表示用の対訳表 |
| `tests/` | ユニットテストと、CI のインストール・アンインストール検査 |
| `dist/` | 配布ブランチの README |
| `docs/` | 仕様書・設計メモ・変更履歴・実機確認項目 |

## 仕組み

1. Raw Input でデバイスごとの入力を受け取り、低レベルマウスフックで実カーソルの移動を止める。
2. デバイスごとにポインタの位置を計算し、クリックを透過する最前面のウィンドウとして描く。
3. クリックの瞬間だけ実カーソルをそのポインタの位置へ移し、移動とボタンを 1 つの入力として `SendInput` で送る。
4. 補助サービス (LocalSystem) が本体を UI Access 付きで起動し直し、Winlogon デスクトップでも同じエンジンを動かす。

詳細は [docs/DESIGN.md](docs/DESIGN.md)。

## セキュリティ

入力の読み取り、UI Access、サービスなど、ウイルス対策ソフトに疑われやすい仕組みを使う。対策は次のとおり。

- キー入力の内容は記録も送信もしない。ショートカットの判定とキーボードのペアリングにだけ使う。
- 通信は更新の確認とダウンロードだけ。ダウンロードしたファイルは SHA-256 を確かめてから使う。
- DLL は System32 からのみ読み込む。CFG・CET・ASLR・DEP を有効にし、CI で確認する。
- 管理者・SYSTEM として動く部分は、管理者だけが書き込めるフォルダーのファイルしか実行しない。
- 管理者権限・UI Access で動作中にフォルダーなどを開くときは、通常の権限で開く。
- 自動操作は、管理者のウィンドウとロック画面には入力を送らない。

Windows Defender に検出された場合の対処は、各配布ブランチの README を参照。

### 残る注意点

- exe に署名がない。`version.json` と exe が同じブランチにあるため、ブランチに書き込める人は両方を変えられる。
- ポータブル版から補助サービスをオンにすると、ポータブル版の exe を管理者として実行する。自分だけが書き込めるフォルダーに置くこと。

## 制限事項

- アプリが受け取れるマウスカーソルは 1 つ。複数のポインタで同時にホバーやドラッグをすると、アプリによっては想定外の動きになる。
- 1 つのレシーバーにつないだ複数のマウス (Logicool Unifying など) は、Windows からは 1 台に見えるため 1 つのポインタになる。
- 補助サービスがない場合、管理者のウィンドウの上では通常のマウスに戻る。ロック画面にも表示されない。
- タブ機能は UI オートメーション対応のアプリ (Edge、Chrome、Firefox、エクスプローラー、ターミナルなど) に限る。
- 実カーソルから離れたポインタの形 (I ビームなど) は推定。
- タッチパッドの指はポインタにならない。タッチパッドによる移動は「デバイスのない入力」として 1 つのポインタで扱う。

## ドキュメント

- [docs/SPEC.md](docs/SPEC.md): 仕様 (設定項目、セットアップ、コマンドライン、ファイルの場所)
- [docs/DESIGN.md](docs/DESIGN.md): 設計
- [docs/CHANGELOG.md](docs/CHANGELOG.md): 変更履歴
- [docs/VERIFY.md](docs/VERIFY.md): 実機での確認項目

## ライセンス

未定。
