# MultiMouse ポータブル版（Windows x64）

複数のマウス・ペン・タッチを、それぞれ独立したポインタとして同時に使える Windows 用ソフトウェアの、インストール不要版。

> **使い方と機能の詳細は [ヘルプ](https://github.com/momohann/multiple_mouce/blob/claude/win64-portable/docs/help-ja.md)**（English: [help-en.md](https://github.com/momohann/multiple_mouce/blob/claude/win64-portable/docs/help-en.md)）を参照。起動後は、アプリの「ヘルプ (F1)」でも開ける。

- バージョン: 0.6.0
- ソース: `claude/inspiring-newton-pzpxeh` のコミット `0d4d1a0`
- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、CFG・CET・ASLR・DEP 有効

## 目次

1. [ファイル](#ファイル)
2. [動作環境](#動作環境)
3. [使い始める](#使い始める)
4. [困ったとき](#困ったとき)
5. [更新と削除](#更新と削除)
6. [関連リンク](#関連リンク)

## ファイル

ダウンロードするのは `MultiMouse-portable.zip` だけでよい。中身はこのブランチの次のファイルと同じである。

| ファイル | 内容 |
|---|---|
| [`MultiMouse-portable.zip`](MultiMouse-portable.zip) | 下記の本体・英語ファイル・後片付けツール・ライセンス一式 |
| `MultiMouse.exe` | 本体（全機能入り） |
| `lang/en.txt` | 英語の表示用ファイル |
| `tools/` | 後片付けツール。MultiMouse を先に削除してしまったときに使う |
| `version.json` | 自動更新用の情報 |
| `SHA256SUMS.txt` | 各ファイルのハッシュ値 |
| `docs/` | ヘルプと変更履歴 |
| `LICENSE.txt` | ライセンス（MIT） |

## 動作環境

- Windows 10 1809 以降 / Windows 11（64 ビット）
- 追加のランタイムは不要

## 使い始める

> [!NOTE]
> 実機の Windows で動作を確認している。思いどおりに動かないときに備えて、「[困ったとき](#困ったとき)」の操作を先に確認しておくとよい。

1. `MultiMouse-portable.zip` を、自分だけが書き込めるフォルダー（例: `%LOCALAPPDATA%\MultiMouse-portable`）に展開する。
2. `MultiMouse\MultiMouse.exe` を実行する。
3. 各マウスを動かすと、それぞれのポインタが現れる。

署名がないため、SmartScreen の警告が出ることがある。「詳細情報」→「実行」で起動できる。
Windows Defender に検出された場合の対処は、ヘルプの「ファイルとセキュリティ」にある。

## 困ったとき

ポインタが思いどおりに動かないときは、まず `Ctrl+Alt+Shift+F12` を押す。マルチポインタがオフになり、通常のマウスに戻る。

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタのオン / オフ |
| Shift を押しながら起動 | セーフモード（ポインタの機能を止め、設定画面だけを開く） |
| `MultiMouse.exe --restore` | カーソルと Windows のマウス設定を元に戻す |

症状ごとの対処は、ヘルプの「トラブルシューティング」にある。

## 更新と削除

| 操作 | 方法 |
|---|---|
| 更新 | 新しいバージョンの通知から更新する。このブランチから `MultiMouse.exe` と `lang\en.txt` を取得し、SHA-256 を確かめてから置き換える。設定は引き継がれる |
| 手動で更新 | 全体設定の「メンテナンス」→「ファイルから更新...」で、新しい `MultiMouse.exe` を選ぶ |
| 削除 | 全体設定の「メンテナンス」→「アンインストール…」。自動起動・補助サービス・復元用の記録と MultiMouse のファイルを削除し、マウス設定を元に戻す |

MultiMouse を先に削除してしまった場合は、`tools\MultiMouse-Cleanup.bat` を実行する。

## 関連リンク

- [標準版（インストール版）](https://github.com/momohann/multiple_mouce/tree/claude/win64-exe)
- [変更履歴](https://github.com/momohann/multiple_mouce/blob/claude/win64-portable/docs/CHANGELOG.md)
- [ソースコード](https://github.com/momohann/multiple_mouce)
