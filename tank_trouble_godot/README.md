# Tank Trouble C++ · 坦克动荡 (Godot 4 GDExtension `.so`)

一款 **100% 纯 C++ 编写（零 GDScript `.gd` 文件）**、通过 **Godot 4 GDExtension 动态库 (`.so`)** 驱动的经典《坦克动荡》(Tank Trouble) 完整复刻版，支持 **Android arm64 (`aarch64` APK + 触屏双模式摇杆)** 与 **Linux x86_64** 原生运行。

---

## ✨ 核心特性

- **100% 纯 C++ `.so` 动态链接库**：
  - 工程内没有任何 `.gd` 脚本文件，主场景 `project/scenes/main.tscn` 直接挂载 C++ 注册节点 `TankTroubleGame`（继承 `godot::Node2D`）。
  - 同时构建 `libtank_trouble.android.template_{debug,release}.arm64.so` 与 `libtank_trouble.linux.template_{debug,release}.x86_64.so`。
- **原汁原味《坦克动荡 1 & 2》核心玩法**：
  - **环形连通迷宫生成**：随机 DFS 生成树 + 26% 内墙打通策略，既有狭窄走廊反弹陷阱，又有战术迂回空间；每回合自动切换迷宫尺寸。
  - **连续扫掠跳弹物理**：普通炮弹同屏最多 5 发、最多反弹 7 次；贴墙开火会立刻反弹回自身，死后残余跳弹仍可同归于尽（1.25 秒经典悬念结算窗口，同归于尽判平局不加分）。
  - **10 种经典武器与战术道具箱**：
    1. **加特林机枪**（六个小圆球）：24 发高速连射弹幕
    2. **散弹火炮**（扇形霰弹）：单次齐射 7 枚跳弹弹丸
    3. **折射激光炮**（闪电 S）：瞬时命中 + 实时虚线瞄准反射预览，锁敌自动高亮
    4. **烟花破片弹**（六芒星）：飞行途中再次按下开火键可**手动空中引爆**，向四周迸射 12 枚致命跳弹破片
    5. **追踪导弹**（尖刺）：动态锁定最近目标 + BFS 绕墙寻路，尾烟颜色实时匹配被追踪坦克的颜色
    6. **WiFi 遥控导弹**（WiFi 图标）：发射后坦克原地驻车，方向键/摇杆直接实时操控导弹拐弯追杀
    7. **隐形地雷**（黑块）：车尾布设最多 3 枚地雷，0.75 秒装填后进入半隐身状态，靠近或被子弹击中会连锁引爆并飞溅破片
    8. **三道杠穿墙死光**（Death Ray）：0.52 秒蓄力后射出贯穿整张迷宫所有墙壁的超宽毁灭光束
    9. **能量护盾**（青色光环）：抵挡一次致命伤害（含自己的跳弹）
    10. **超载引擎**（双箭头加速）：移速与转向大幅提升，高速状态下可直接**撞爆**未加速的敌方坦克
- **聪明狡猾的莱卡 (Laika) AI**：
  - 支持 3 档难度（Relaxed / Classic Laika / Ace Trickshot）。
  - 内置来袭弹道紧急闪避、地雷规避、道具箱抢夺、BFS 迷宫寻路以及 **1~3 次墙壁反弹几何试射解算**（隔墙死角偷袭，且自动过滤会反弹打死自己的危险角度）。
- **全平台操控（Android 多点触控 + 桌面键鼠同屏）**：
  - **Android 触屏模式**：自动识别触屏设备，单人模式左半屏浮动摇杆 + 右半屏开火键；双人同屏模式自动切换为**左右分屏四指多点触控**（P1 左下摇杆+左上开火，P2 右下摇杆+右上开火）！
  - **桌面同屏多人**：P1 `WASD + Space/Q`，P2 `方向键 + M/Enter`，P3 `鼠标瞄准移动 + 左键开火/右键倒车`。
- **v2 在线 / 局域网多人对战**：UDP 主机房间、27183 局域网广播发现、点按房间加入、直接输入或粘贴 IP:端口；主机支持 2–4 位玩家、可选莱卡 AI 补位，权威状态约 30Hz 同步并显示 RTT。跨公网直连需要网络允许 UDP 入站（例如路由器端口转发）；当前没有中继服务或自动 NAT 穿透。
- **密码锁定辅助控制中心**：`小凯很简单ks` 解锁；支持系统输入法、剪贴板与触屏字符键盘。含弹道 / 子弹 / 地雷 ESP、无敌、无限弹药、极速连射、超级跳弹、吸附、子弹时间、自动近防、即时装备 / 空投 / 清险等开关。
- **三档超级自动战斗机器人**：省电轻算、均衡高帧、旗舰神算三档，支持多次反弹瞄准、未来弹幕规避、碎片弹空爆与遥控导弹操控；面板显示实时遥测并绘制进攻 / 闪避规划线。
- **纯 C++ 程序化音频合成器 (`SynthAudio`)**：
  - 通过 `AudioStreamGenerator` 在 C++ 中实时混音合成主炮、重炮、激光、蓄力、跳弹清脆碰撞、护盾破碎与爆炸音效，无需任何外部音频资源。

---

## 🚀 GitHub Actions 全自动构建与全量依赖缓存

工作流文件：[`.github/workflows/godot-tank-trouble.yml`](../.github/workflows/godot-tank-trouble.yml)

每次提交或手动触发 `workflow_dispatch` 时，GitHub Actions 会自动完成：
1. **五重持久化缓存（免重复下载/免重复全量编译）**：
   - `pip` 缓存（`SCons` + `Ninja`）
   - `godot-cpp` 源码仓库缓存（`godot-4.3-stable`）
   - **Android NDK `23.2.8568313` 缓存**
   - **SCons 编译产物与 `CacheDir` 缓存**（绑定 `build_profile.json` 哈希，二次构建仅需几秒）
   - **Godot 4.3 Headless 编辑器与官方导出模板 (`.tpz`) 缓存**
2. 编译 **Linux `x86_64` `.so`** 与 **Android `arm64` (`aarch64`) `.so`**（Debug + Release 共 4 个动态库）。
3. 运行 C++ 单元测试与 `.so` 符号表校验。
4. 直接使用 Godot 4.3 Headless 导出签名好的 **`tank_trouble_arm64.apk`**（可直接安装到 Android 手机/平板）以及 Linux 可执行包，并上传到 Actions Artifacts：`tank-trouble-godot-cpp-android-arm64-and-linux`。

---

## 🛠️ 本地手动编译（可选）

```bash
cd tank_trouble_godot

# Linux x86_64 .so
scons platform=linux arch=x86_64 target=template_release -j$(nproc)

# Android arm64 .so (需指定 ANDROID_NDK_ROOT)
ANDROID_NDK_ROOT=/path/to/android-ndk-r23c \
  scons platform=android arch=arm64 target=template_release ANDROID_HOME= -j$(nproc)
```
