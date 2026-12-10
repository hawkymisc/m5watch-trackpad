# m5watch-trackpad

[English](README.md) | [日本語](README.ja.md) | **简体中文**

把 M5Stack StopWatch（C152）变成 Mac 鼠标的固件。通过蓝牙（BLE）连接，`usb` 版本还可以用 USB 线作为有线鼠标使用。长按屏幕时，会一直按住 Claude Code 的语音输入键（Space）。完整规格见 [SPEC.md](SPEC.md)（日语）。

## 操作

| 操作 | 效果 |
|---|---|
| 在屏幕中央滑动 | 移动光标（滑得越快，移动越远） |
| 轻点屏幕 | 左键单击 |
| 左按键 / 右按键 | 左键单击 / 右键单击（按住左键并在屏幕上滑动即为拖拽） |
| 沿外圈环形区域画圈 | 滚动（顺时针 = 向下） |
| 长按外圈后直接松开 | 切换触控板 ⇄ 轨迹球（轻弹后会靠惯性滑行） |
| 长按外圈的 3 点或 9 点位置，再上下滑动 | 分 5 档调节惯性的摩擦（向上 = 更轻，向下 = 更重） |
| 长按中央 | 按住期间一直按着 Space（Claude Code 语音输入） |

屏幕以霓虹光效绘制，使用时不显示文字：模式用图形表示，摩擦用羽毛和砝码表示，连接和电量用边缘的标记和圆弧表示。10 秒无触摸后，会交替用英语和日语显示操作提示。

## 编译与烧录

```sh
~/.platformio/penv/bin/pio run -e ble                       # 仅 BLE（首次请用这个）
~/.platformio/penv/bin/pio run -e ble -t upload --upload-port /dev/cu.usbmodemXXXX
~/.platformio/penv/bin/pio run -e usb -t upload --upload-port /dev/cu.usbmodemXXXX   # BLE + USB 有线
```

主机测试：

```sh
c++ -std=c++17 -Wall -Wextra -Iinclude test/pointer_engine_test.cpp -o /tmp/pet && /tmp/pet
c++ -std=c++17 -Wall -Wextra -Iinclude test/hid_reports_test.cpp -o /tmp/hrt && /tmp/hrt
c++ -std=c++17 -Wall -Wextra -Iinclude test/held_state_test.cpp -o /tmp/hst && /tmp/hst
c++ -std=c++17 -Wall -Wextra -Iinclude test/neon_style_test.cpp -o /tmp/nst && /tmp/nst
```

烧录后，串口会输出 `STOPWATCH_MOUSE_READY`。

## Mac 端设置

1. 在 系统设置 → 蓝牙 中连接 `StopWatch Mouse`（Just Works，无需配对码）。
2. 在 Claude Code（终端）中执行 `/voice`，以 hold 模式开启语音输入。麦克风使用 Mac「声音 → 输入」中选择的设备。
3. 在终端中打开 Claude Code，长按屏幕中央 → 说话 → 松开手指即完成转写。

`usb` 版本通过 USB 连接时，优先使用 USB，不再通过 BLE 发送（避免同一台 Mac 收到两份输入）。拔掉 USB 后会回到 BLE。

## 恢复原厂固件

- **首次烧录前，请自行备份整个原厂闪存（16 MB）。** 本仓库不包含原厂固件。`backups/` 已被 Git 忽略。
  ```sh
  mkdir -p backups
  python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> read_flash 0 0x1000000 backups/c152-before-trackpad.bin
  ```
  恢复方法：
  `python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> write_flash 0 backups/c152-before-trackpad.bin`
- 如果没有备份就烧录了，请按 M5Stack 官方恢复步骤（见下）恢复原厂固件。
- 如果 USB 端口消失，长按红色按键进入下载模式。M5Stack 官方恢复步骤：<https://docs.m5stack.com/en/guide/restore_factory/stopwatch>

## 来源

电源轨的初始化、`scripts/patch_m5gfx_board_retry.py` 和 BLE 配对设置来自 [buddy-watch](https://github.com/hawkymisc/buddy-watch)（MIT）。其版权声明保留在 [LICENSE](LICENSE) 中。
