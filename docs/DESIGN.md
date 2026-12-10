# 設計メモ（Linux 版）

- Python 3 と GTK 3 (PyGObject)。X のライブラリ (libX11・libXi・libXfixes・libXrandr・libXtst) は ctypes で直接呼ぶ (`multimouse/x11.py`)。ビルドは不要で、`install.sh` が `~/.local/share/multimouse` に置く。Windows 版 (`main`) とは別に、ソースを `main-linux`、配布物を `claude/linux` に置く。
- **ポインタ**: XInput 2 のマルチポインタ (MPX)。メインのマウスはシステムのポインタ (Virtual core pointer) のまま使い、2 台目以降は最初に動かしたときにマスターポインタ `MultiMouse:<n>` を作ってスレーブを付け替える。タッチスクリーン・ペンは Windows 版と同じくシステムのポインタに残す。タッチパッドはマウスと同じく自分のポインタを持つ (Windows 版 0.6.0 と同じ)。
- **ポインタごとの設定**: libinput のプロパティ (加速・自然なスクロールなど)、Coordinate Transformation Matrix (速度・反転)、XI1 のボタンマップ (割り当て・ロック)。カスタム・曲線の移動は、行列を 0 にして生の移動量から計算し、`XIWarpPointer` で動かす。表示専用はスレーブを切り離す (floating)。移動範囲は XFixes のポインターバリア。クリックやキーの送出は XTEST。
- **元に戻す**: 変えたプロパティと作ったマスターを `~/.local/state/multimouse/restore.json` に記録し、終了・オフ・`--restore` で戻す。異常終了したときは、次の起動時に戻す。
- **X のエラー**: Xlib のエラーハンドラーはプロセスで 1 つで GDK と共有するため、`Display` の各メソッドの間だけ自前のハンドラーに差し替える。GDK 自身が受ける非同期の XI_BadDevice (削除したマスターへのカーソル変更など) で落ちないよう、起動時に `gdk_error_trap_push` を 1 つ積んだままにする。
- **設定**: `~/.config/multimouse/settings.json`。形式 (version 3) と既定値は Windows 版と同じで、知らないキーは残す。デバイスの識別子は `linux:` で始まる (USB / Bluetooth の 1 台 = 1 ポインタ。sysfs で物理デバイスにまとめる)。
- **更新**: 配布ブランチ `claude/linux` の `version.json` (`tools/make_version.py` で生成) に全ファイルの SHA-256 を載せ、すべて確かめてから置き換える。置き換えられるのは決めたファイル (`multimouse.py`・`install.sh`) とフォルダー (`multimouse/`・`lang/`・`help/`) だけ。README はソースと配布ブランチで別の内容のため、更新の対象にしない。取得は https だけで、別のホストへ転送されたときはトークンを送らない。
- **更新の取得**: 先にブランチの最新コミットを API (`commits/<branch>`、`application/vnd.github.sha`) で求め、`version.json` と各ファイルをそのコミットから読む。キャッシュで新旧のファイルが混ざらない。自動の確認は 6 時間ごと (30 分のタイマーで期限を見る)。失敗は表示せず約 1 時間後に再試行し、通知は版ごとに 1 回、全画面のウィンドウが前面にある間は出さない。
- **配布**: `main-linux` へのプッシュで `[publish-linux]` を含むと、CI が `tools/make_dist.py --branch` で配布ブランチの中身 (プログラム、`version.json`、ダウンロードキット、zip、`SHA256SUMS.txt`、`dist/README.md` から作る README、LICENSE、変更履歴) を作り、`claude/linux` にコミットする。`[release]` では、配布ブランチのファイルをそのまま使ってリリース `linux-v<版>` を作る。
- **ゲームパッド**: evdev (`/dev/input/event*`) から読む。ゲームパッドのボタン (`BTN_SOUTH`) とスティック (`ABS_X`・`ABS_Y`) を持つデバイスを sysfs で選び、軸の範囲は `EVIOCGABS` で求める。systemd の `uaccess` でログイン中の利用者が読めるため、権限の設定は要らない。読めないときは同じ機器の `/dev/input/js*` を使う。何も占有しないため、ゲームにも入力は届く。
- **筆圧**: ペンの値のうち、ドライバーが「Abs Pressure」と名付けた軸を使う (名前がなければ 3 番目の軸)。
- **アイコン**: Windows 版の `res/app.ico` から `tools/make_icons.py` で PNG を作り、`multimouse/icons/` に置く (オフ時は Windows のトレイと同じ灰色)。トレイ・ウィンドウ・アプリの一覧・通知・自動起動で使う。
- **待機時の負荷**: 1 秒間入力がなく、動きのある表示もないときは、アプリの周期処理を 15 ms から 500 ms に、オーバーレイの描画を 16 ms から 250 ms に落とす。X のイベントや表示の変化で、すぐに元の間隔に戻す。
- **テスト**: `tests/`。X を使うテストは Xvfb の上で、実際にマスターを作り、行列・ボタンマップ・移動・マクロ・アプリ全体の画面 (日本語・英語) を確かめる。
- **必要なパッケージ**: `multimouse/deps.py` に 1 か所でまとめ、起動時と `install.sh --check` の両方で使う。`install.sh` (とダウンロードキット) は、足りないときにパッケージ管理 (apt・dnf・pacman の順に探す) で入れる。端末では確認してから `sudo`、端末がなければ `--yes` のときだけ入れる (`pkexec` も使える)。パッケージはシステムの Python 用のため、既定では `/usr/bin/python3` を使う。
