# MultiMouse ポータブル版 (Windows x64)

接続したマウス・ペン・タッチごとに独立したポインタを持たせるソフトウェアの、インストール不要の配布物。
ソースコードと仕様は [main ブランチ](https://github.com/momohann/multiple_mouce) にある。インストールして使う場合は [標準版 (`claude/win64-exe`)](https://github.com/momohann/multiple_mouce/tree/claude/win64-exe)。

| ファイル | 内容 |
|---|---|
| [`MultiMouse-portable.zip`](MultiMouse-portable.zip) | 下記のファイル一式 (ダウンロードはこれ 1 つでよい) |
| `MultiMouse.exe` | 本体 |
| `lang/en.txt` | 英語の表示用ファイル |
| `tools/` | 削除後の後片付けツール |
| `version.json` | 自動更新用の情報 |
| `SHA256SUMS.txt` | ファイルのハッシュ値 |

- 対象: Windows 10 1809 以降 / Windows 11 (64bit)
- 追加のランタイムは不要。全機能入り

> [!WARNING]
> 実機の Windows での動作検証は未実施。最初は下記の緊急キーを確認してから試すこと。

- バージョン: 0.5.1
- ソース: `claude/inspiring-newton-pzpxeh` のコミット `449b534`
- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、CFG・CET・ASLR・DEP 有効

## 使い始める

1. `MultiMouse-portable.zip` を、自分だけが書き込めるフォルダー (例: `%LOCALAPPDATA%\MultiMouse-portable`) に展開する。
2. `MultiMouse\MultiMouse.exe` を実行する。各マウスを動かすと、それぞれのポインタが現れる。
3. 使い方は設定画面の「ヘルプ (F1)」で読める。

署名がないため SmartScreen の警告が出ることがある。「詳細情報」→「実行」で起動できる。

## 緊急時の操作

| 操作 | 効果 |
|---|---|
| `Ctrl+Alt+Shift+F12` | マルチポインタをオフにし、通常のマウスに戻す |
| Shift を押しながら起動 | セーフモード (ポインタ機能を止め、設定画面だけを開く) |
| `MultiMouse.exe --restore` | カーソルと Windows のマウス設定を元に戻す |

## 更新

起動中に新しいバージョンが見つかると通知が出る。更新を選ぶと、このブランチから `MultiMouse.exe` と `lang\en.txt` を取得し、SHA-256 を確かめてから置き換えて再起動する。設定は引き継がれる。

手動で更新する場合は、全体設定の「メンテナンス」→「ファイルから更新...」で新しい `MultiMouse.exe` を選ぶ。

## 削除

1. 全体設定の「アンインストール…」を押す (`MultiMouse.exe --uninstall` と同じ)。自動起動・補助サービス・復元用の記録を削除し、マウス設定を元に戻す。
2. 展開したフォルダーを削除する。

MultiMouse を先に消してしまった場合は、`tools\MultiMouse-Cleanup.bat` を実行する。

## Windows Defender に検出されたとき

1. 入手したファイルのハッシュが `SHA256SUMS.txt` と一致するか確かめる。一致しなければ使わない。

   ```powershell
   Get-FileHash .\MultiMouse-portable.zip -Algorithm SHA256
   ```

2. 一致する場合は誤検知の可能性が高い。<https://www.microsoft.com/wdsi/filesubmission> から「Home customer」として報告する。
3. 定義の更新 (「Windows セキュリティ」→「ウイルスと脅威の防止」→「保護の更新」) の後に再度試す。

フォルダー単位の除外設定は勧めない。

## 変更履歴

[docs/CHANGELOG.md](https://github.com/momohann/multiple_mouce/blob/main/docs/CHANGELOG.md) を参照。
