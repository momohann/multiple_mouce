# MultiMouse 標準版（Windows x64）

複数のマウス・ペン・タッチを、それぞれ独立したポインタとして同時に使える Windows 用ソフトウェアのインストール版。

> **使い方と機能の詳細は [ヘルプ](https://github.com/momohann/multiple_mouce/blob/claude/win64-exe/docs/help-ja.md)**（English: [help-en.md](https://github.com/momohann/multiple_mouce/blob/claude/win64-exe/docs/help-en.md)）を参照。インストール後は、アプリの「ヘルプ (F1)」でも開ける。

- バージョン: 0.6.0
- ソース: `claude/inspiring-newton-pzpxeh` のコミット `0d4d1a0`
- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、CFG・CET・ASLR・DEP 有効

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
| [`MultiMouse-Setup.exe`](MultiMouse-Setup.exe) | セットアップ。必要なファイルをすべて内蔵しており、インストール中の通信はない |
| [`MultiMouse-Cleanup.zip`](MultiMouse-Cleanup.zip) | 後片付けツール。MultiMouse を先に削除してしまったときに使う |
| `version.json` | 自動更新用の情報 |
| `SHA256SUMS.txt` | 各ファイルのハッシュ値 |
| `docs/` | ヘルプと変更履歴 |
| `LICENSE.txt` | ライセンス（MIT） |

## 動作環境

- Windows 10 1809 以降 / Windows 11（64 ビット）
- 追加のランタイムは不要

## インストール

> [!NOTE]
> 実機の Windows で動作を確認している。思いどおりに動かないときに備えて、「[困ったとき](#困ったとき)」の操作を先に確認しておくとよい。

1. `MultiMouse-Setup.exe` を実行する。
2. インストールの種類を選ぶ。

   | 種類 | インストール先 | 管理者の確認 |
   |---|---|---|
   | すべてのユーザー（推奨） | `C:\Program Files\MultiMouse` | 必要 |
   | 自分だけ | `%LOCALAPPDATA%\Programs\MultiMouse` | 補助サービスを選んだときだけ |

3. 機能とコンポーネントを選ぶ。項目を選ぶと説明が出る。
4. 「完了」を押すと MultiMouse が起動する。各マウスを動かすと、それぞれのポインタが現れる。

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
| 更新 | 新しいバージョンの通知から更新する。新しい `MultiMouse-Setup.exe` を実行してもよい。前回の選択は引き継がれる |
| 機能の追加・削除 | 「設定 > アプリ > インストールされているアプリ」で MultiMouse の「…」→「変更」 |
| アンインストール | 同じ画面で「アンインストール」。設定・ログ・補助サービス・ショートカットまで削除する |

MultiMouse を先に削除してしまった場合は、`MultiMouse-Cleanup.zip` を展開し、`MultiMouse-Cleanup.bat` を実行する。

## 関連リンク

- [ポータブル版](https://github.com/momohann/multiple_mouce/tree/claude/win64-portable)
- [変更履歴](https://github.com/momohann/multiple_mouce/blob/claude/win64-exe/docs/CHANGELOG.md)
- [ソースコード](https://github.com/momohann/multiple_mouce)
