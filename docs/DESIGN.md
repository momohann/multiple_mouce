# 設計メモ（Linux 版）

- Python 3 と GTK 3 (PyGObject)。X のライブラリ (libX11・libXi・libXfixes・libXrandr・libXtst) は ctypes で直接呼ぶ (`multimouse/x11.py`)。ビルドは不要で、`install.sh` が `~/.local/share/multimouse` に置く。Windows 版 (`main` ブランチ) とは別のブランチ `claude/linux` で開発・配布する。
- **ポインタ**: XInput 2 のマルチポインタ (MPX)。メインのマウスはシステムのポインタ (Virtual core pointer) のまま使い、2 台目以降は最初に動かしたときにマスターポインタ `MultiMouse:<n>` を作ってスレーブを付け替える。タッチパッド・タッチスクリーン・ペンは Windows 版と同じくシステムのポインタに残す。
- **ポインタごとの設定**: libinput のプロパティ (加速・自然なスクロールなど)、Coordinate Transformation Matrix (速度・反転)、XI1 のボタンマップ (割り当て・ロック)。カスタム・曲線の移動は、行列を 0 にして生の移動量から計算し、`XIWarpPointer` で動かす。表示専用はスレーブを切り離す (floating)。移動範囲は XFixes のポインターバリア。クリックやキーの送出は XTEST。
- **元に戻す**: 変えたプロパティと作ったマスターを `~/.local/state/multimouse/restore.json` に記録し、終了・オフ・`--restore` で戻す。異常終了したときは、次の起動時に戻す。
- **X のエラー**: Xlib のエラーハンドラーはプロセスで 1 つで GDK と共有するため、`Display` の各メソッドの間だけ自前のハンドラーに差し替える。GDK 自身が受ける非同期の XI_BadDevice (削除したマスターへのカーソル変更など) で落ちないよう、起動時に `gdk_error_trap_push` を 1 つ積んだままにする。
- **設定**: `~/.config/multimouse/settings.json`。形式 (version 3) と既定値は Windows 版と同じで、知らないキーは残す。デバイスの識別子は `linux:` で始まる (USB / Bluetooth の 1 台 = 1 ポインタ。sysfs で物理デバイスにまとめる)。
- **更新**: `claude/linux` ブランチの `version.json` (`tools/make_version.py` で生成) に全ファイルの SHA-256 を載せ、すべて確かめてから置き換える。置き換えられるのは決めたファイル (`multimouse.py`・`install.sh`・`README.md`) とフォルダー (`multimouse/`・`lang/`・`help/`) だけ。取得は https だけで、別のホストへ転送されたときはトークンを送らない。
- **テスト**: `tests/`。X を使うテストは Xvfb の上で、実際にマスターを作り、行列・ボタンマップ・移動・マクロ・アプリ全体の画面 (日本語・英語) を確かめる。
- **必要なパッケージ**: `multimouse/deps.py` に 1 か所でまとめ、起動時と `install.sh --check` の両方で使う。足りないものは名前を表示して止まる。
