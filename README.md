# MultiMouse 標準版 (Windows x64)

接続したマウス・ペン・タッチごとに独立したポインタを持たせるソフトウェアの、インストール用の配布物。
ソースコードと仕様は [main ブランチ](https://github.com/momohann/multiple_mouce) にある。ポータブル版は [`claude/win64-portable`](https://github.com/momohann/multiple_mouce/tree/claude/win64-portable)。

| ファイル | 内容 |
|---|---|
| [`MultiMouse-Setup.exe`](MultiMouse-Setup.exe) | セットアップ。必要なファイルをすべて内蔵しており、インストール中の通信はない |
| [`MultiMouse-Cleanup.zip`](MultiMouse-Cleanup.zip) | 削除後に残った設定などを取り除く後片付けツール |
| `version.json` | 自動更新用の情報 |
| `SHA256SUMS.txt` | ファイルのハッシュ値 |

- 対象: Windows 10 1809 以降 / Windows 11 (64bit)
- 追加のランタイムは不要

> [!WARNING]
> 実機の Windows での動作検証は未実施。最初は下記の緊急キーを確認してから試すこと。

- バージョン: 0.5.1
- ソース: `claude/inspiring-newton-pzpxeh` のコミット `449b534`
- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、CFG・CET・ASLR・DEP 有効

## インストール

1. `MultiMouse-Setup.exe` を実行する。
2. 種類を選ぶ。

   | 種類 | インストール先 | 管理者の確認 |
   |---|---|---|
   | すべてのユーザー (推奨) | `C:\Program Files\MultiMouse` | 必要 |
   | 自分だけ | `%LOCALAPPDATA%\Programs\MultiMouse` | 補助サービスを選んだときだけ |

3. 機能とコンポーネントを選ぶ。項目を選ぶと説明が出る。
4. 「完了」で MultiMouse が起動する。各マウスを動かすと、それぞれのポインタが現れる。

署名がないため SmartScreen の警告が出ることがある。「詳細情報」→「実行」で起動できる。

## 緊急時の操作

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタをオフにし、通常のマウスに戻す |
| Shift を押しながら起動 | セーフモード (ポインタ機能を止め、設定画面だけを開く) |
| `MultiMouse.exe --restore` | カーソルと Windows のマウス設定を元に戻す |

## 使い方

設定画面の「ヘルプ (F1)」、トレイメニューの「ヘルプ」、スタートメニューの「MultiMouse Help」で、アプリ内のヘルプが開く。

## 更新・変更・削除

| 操作 | 方法 |
|---|---|
| 更新 | 更新の通知から行うか、新しい `MultiMouse-Setup.exe` を実行する。前回の選択は引き継がれる |
| 機能の追加・削除 | 「設定 > アプリ > インストールされているアプリ」で MultiMouse の「…」→「変更」 |
| アンインストール | 同じ画面の「アンインストール」。設定・ログ・補助サービス・ショートカットまで削除する |

MultiMouse を先に消してしまった場合は、`MultiMouse-Cleanup.zip` を展開して `MultiMouse-Cleanup.bat` を実行する。

## Windows Defender に検出されたとき

1. 入手したファイルのハッシュが `SHA256SUMS.txt` と一致するか確かめる。一致しなければ使わない。

   ```powershell
   Get-FileHash .\MultiMouse-Setup.exe -Algorithm SHA256
   ```

2. 一致する場合は誤検知の可能性が高い。<https://www.microsoft.com/wdsi/filesubmission> から「Home customer」として報告する。
3. 定義の更新 (「Windows セキュリティ」→「ウイルスと脅威の防止」→「保護の更新」) の後に再度試す。

フォルダー単位の除外設定は勧めない。

## 変更履歴

[docs/CHANGELOG.md](https://github.com/momohann/multiple_mouce/blob/main/docs/CHANGELOG.md) を参照。
