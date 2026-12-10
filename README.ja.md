# m5watch-trackpad

[English](README.md) | **日本語** | [简体中文](README.zh-CN.md)

M5Stack StopWatch（C152）を Mac 用のマウスにするファームウェア。Bluetooth（BLE）で繋がり、`usb` 版は USB ケーブルでも有線マウスになる。画面の長押しで Claude Code の音声入力キー（Space）を押し続ける。仕様は [SPEC.md](SPEC.md)（日本語）。

## 操作

| 操作 | 動き |
|---|---|
| 画面の中央部をなぞる | カーソル移動（速く動かすほど遠くへ） |
| 画面をタップ | 左クリック |
| 左ボタン / 右ボタン | 左クリック / 右クリック（左を押したまま画面をなぞるとドラッグ） |
| 外周リングを円に沿ってなぞる | スクロール（時計回り＝下） |
| 外周リングを長押し → そのまま離す | トラックパッド ⇄ トラックボール（指をはじくと慣性で滑る） |
| 外周リング（3 時か 9 時）を長押し → 上下になぞる | 慣性の摩擦を 5 段階で調整（上＝軽い、下＝重い） |
| 中央部を長押し | 押している間 Space を押しっぱなし（Claude Code の音声入力） |

画面はネオンの光で、使っている間は文字を出さない（モードは図、摩擦は羽とおもり、接続と電池は縁の印と弧）。10 秒触らないと、操作のヒントを英語と日本語で交互に出す。

## ビルドと書き込み

```sh
~/.platformio/penv/bin/pio run -e ble                       # BLE のみ（初回はこちら）
~/.platformio/penv/bin/pio run -e ble -t upload --upload-port /dev/cu.usbmodemXXXX
~/.platformio/penv/bin/pio run -e usb -t upload --upload-port /dev/cu.usbmodemXXXX   # BLE + USB 有線
```

ホストテスト：

```sh
c++ -std=c++17 -Wall -Wextra -Iinclude test/pointer_engine_test.cpp -o /tmp/pet && /tmp/pet
c++ -std=c++17 -Wall -Wextra -Iinclude test/hid_reports_test.cpp -o /tmp/hrt && /tmp/hrt
c++ -std=c++17 -Wall -Wextra -Iinclude test/held_state_test.cpp -o /tmp/hst && /tmp/hst
c++ -std=c++17 -Wall -Wextra -Iinclude test/neon_style_test.cpp -o /tmp/nst && /tmp/nst
```

書き込み後のシリアルに `STOPWATCH_MOUSE_READY` が出る。

## Mac 側の設定

1. システム設定 → Bluetooth で `StopWatch Mouse` に接続する（Just Works、パスキーなし）。
2. Claude Code（ターミナル）で `/voice` を実行し、音声入力を hold モードで有効にする。マイクは Mac の「サウンド → 入力」で選んだものが使われる。
3. ターミナルに Claude Code を開いた状態で画面中央を長押し → 話す → 指を離すと文字起こしされる。

`usb` 版を USB で繋ぐと、USB が優先され BLE には送らない（同じ Mac で二重に動かないように）。抜くと BLE に戻る。

## 元に戻す

- **初めて書き込む前に、純正のフラッシュ全体（16 MB）を自分で保存しておく。** このリポジトリには純正のファームは入っていない。`backups/` は Git 管理外にしてある。
  ```sh
  mkdir -p backups
  python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> read_flash 0 0x1000000 backups/c152-before-trackpad.bin
  ```
  戻すには：
  `python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> write_flash 0 backups/c152-before-trackpad.bin`
- 保存せずに書き込んだ場合、純正に戻すには M5Stack の公式復旧手順（下）を使う。
- USB が見えなくなったら赤ボタンの長押しでダウンロードモードに入れる。M5Stack の公式復旧手順：<https://docs.m5stack.com/en/guide/restore_factory/stopwatch>

## 出典

電源レールの準備・`scripts/patch_m5gfx_board_retry.py`・BLE のペアリング設定は [buddy-watch](https://github.com/hawkymisc/buddy-watch)（MIT）から。それらの著作権表示は [LICENSE](LICENSE) に残している。
