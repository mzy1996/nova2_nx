# N.O.V.A. 2 HD — Nintendo Switch

**中文 | [English](README.md)**

Gameloft《近地联盟先遣队 2》(N.O.V.A. 2: Near Orbit Vanguard Alliance HD) 的
Nintendo Switch 非官方移植。**直接运行游戏自带的 32 位引擎原生代码** —— 不是模拟器，
也没有 Java 虚拟机。

```
64 位启动器 NRO  ──安装──▶  32 位游戏程序（ExeFS 覆盖）
   (libnx)                    libnx32 + Mesa 32 位 (nouveau)
```

引擎本体 `libnova2.so` 作为 **AArch32 进程**跑在主机自己的 32 位执行环境里，下面垫
libnx32，图形走 Mesa 20.1 的 nouveau 驱动。引擎期望的那一层 Java 由本移植用 C
逐条 JNI 调用应答（`JNI` by name）——这就是它的音频、资源读取、设备查询能通的原因。

## 状态

| | |
|---|---|
| 32 位游戏程序（NSO + NPDM + NSP） | **构建通过**，`tools/check_nso.py`、`tools/check_npdm.py` 全部通过 |
| 64 位启动器 NRO（含 romfs 内嵌 NSP） | **构建通过** |
| 导入绑定（213 个导入符号，95 个 GL 入口） | 213/213 全部绑定，0 缺失 |
| 启动顺序 | 从 `classes.dex` 逐条还原（`GameRenderer.onSurfaceCreated` 的调用顺序） |
| 数据格式（`.gla` 容器） | 已逆向并逐文件校验（14 个归档，618 MiB） |
| **实机运行** | **未验证** —— 本移植在这台机器上只做到「构建 + 静态校验」 |

诚实地说：代码写完了、编译过了、两个产物都过了工件检查，但**没有上过真机**。
`docs/FIRST_TEST.md` 是第一次实机测试的逐项排查表，
`docs/PORT_STATUS.md` 是逐项状态与已知未知。

## 需要你自备

* 你自己的《N.O.V.A. 2 HD》APK，其中 `lib/armeabi-v7a/libnova2.so` 为 **7530708 字节**
  （本移植开发所依据的 HD 版本）。同一引擎的其它版本通常也能启动，`debug.log`
  会记下它是「未被开发针对的版本」。
* 游戏数据：14 个 `.gla` 归档，共 618 MiB（即 OBB 内容）。
* 一台装了 Atmosphère（支持 32 位自制程序）的 Switch，以及能装 forwarder 的
  启动器（sphaira 或等价物）。

**仓库里不含游戏本体，也不含任何游戏资源。**

## SD 卡布局

```
sdmc:/switch/nova2_nx/
├── nova2_nx.nro                     ← 启动器（本仓库产物）
├── 你的-nova2.apk                    ← 任意文件名
└── gameloft/games/GloftN2HP/        ← 数据，文件直接放在这一层
    ├── actors.gla  effects.gla  levels.gla  menus.gla  strings.gla
    ├── sprites.gla  weapons.gla  particlesystems.gla
    └── location_001_DesertPlanet.gla … location_sandbox.gla
```

拷进卡之前先验一下数据：

```sh
python3 tools/check_data.py <你的 GloftN2HP 文件夹>
```

## 构建

需要 devkitPro（devkitA64 + devkitARM）、MSYS2、libnx32 装在 `$(DEVKITPRO)/libnx32`，
以及 `portlibs32/` 里的 Mesa 32 位。

```sh
./build.sh              # 32 位游戏程序 → build/nova2_nx.nsp（含工件检查）
./launcher/build.sh     # 64 位启动器   → launcher/nova2_nx.nro
./package.sh            # 两者 + dist/nova2_nx_sd_v<版本>.zip
```

`build.sh` 结尾会跑 `tools/check_nso.py` 与 `tools/check_npdm.py`：段地址/哈希不对，
或者 NPDM 不是 32 位、不可重定向，构建就当场失败——这些正是主机会静默拒绝的东西。

## 操作

| Switch | 动作 |
|---|---|
| **ZR** | 开火（按住） |
| **ZL** | 机瞄 / 举镜（点一下） |
| **B** | 蹲下（按住） |
| **A** | 近战 |
| **Y** | 换弹 |
| **R** | 手雷 |
| **L** | 换武器 |
| **X** | 情境操作（交互提示） |
| **+** | 暂停 |
| **−** | Android MENU 键 |
| **方向键** | Android 方向键码 |
| **左摇杆** | 移动 |
| **右摇杆** | 视角 |
| **触摸屏** | 菜单与屏幕按钮（掌机模式下直通） |
| **R + L + −** | 存一张截图 `capture-NNN.bmp` |

手柄按键是**以「手指」的形式点游戏自己的屏幕按键**。N.O.V.A. 2 的 HUD 还没在真机
上量过，所以 `buttons.txt` 里的坐标是沿袭同引擎其它移植的占位值：取消注释并把
`NAME x y`（854×480 设计坐标）改成游戏实际画的位置即可。首次启动会在游戏目录里
生成这个文件，每一行都注释掉。

## 片头动画

引擎自己没有视频解码器：Android 上片头是另一个 Activity（`MyVideoView` 播
`GLVideo.mp4`）放的。本移植自带播放器（和 MC2BP_NX 同一套做法：一个 GLES 2
着色器、一个四边形、stb_image 解 JPEG），读的是你用自己那份视频生成的文件：

```sh
python3 tools/make_intro.py Intro.mp4 intro.mjpeg --quality 4
# 把 intro.mjpeg 拷到 sdmc:/switch/nova2_nx/
```

视频**原样使用**：保持它自己的分辨率（2011 年的预告片是 1024x768），不做任何
裁切。那份片源本身就是「16:9 画面套在 4:3 画幅里」，黑边是画面的一部分；播放器
再把这个 4:3 画幅放进 16:9 的窗口里letterbox，这才是忠实的样子。`make_intro.py`
会把 header 里的尺寸改成 JPEG 帧的真实尺寸，所以不会出现表头与帧不符；除非你显式
给 `--width/--height/--crop`，它不会缩放也不会裁。

任意按键或触摸可以跳过；没有这个文件就跳过片头直接进游戏。

92 秒的片头约 130 MB（2770 帧，1024x768，30 fps）加 17 MB 音轨。

## 配置 `config.ini`

```ini
[display]
resolution  = auto      ; 底座 1080 / 掌机 720
frame_rate  = 60        ; 60 或 30
language    = en        ; en fr de es it jp pt zh
render_size = auto      ; 或者 1280x720 / 854x480 / 800x480 / 960x640

[controls]
look_speed  = 1.0
invert_y    = false
touch_screen = true

[debug]
gl_log      = false     ; 极详细的 GL 诊断
```

**语言**：这个引擎带九语言表（`GLGame.<clinit>` 里那张），数据里也带了
`font_chinese_big/sm.bsprite` 与 `font_korean_big.bsprite`——所以《N.O.V.A. 2》和前作
《现代战争》系列不同，**是有中文的**，`language = zh` 即可。

## 引擎与数据的逆向笔记

* `docs/analysis/GLA_FORMAT.md` —— `.gla` 容器格式（16 字节头 + 16 字节定长记录表 +
  混淆文件名区 + 数据区），以及里面四种负载：ZIP（特效工程的 `.dae`/`.bdae`）、
  纹理页（`u16 宽, u16 高, u32 格式`，负载 = `W*H*2/3 + 25`，即 4bpp + 完整 mip 链）、
  `.bsprite` 精灵、以及加密的 levels/strings/particles。
* `docs/analysis/dex_report.md` —— Java 层分析：包信息、26 个 native 声明、
  引擎 JNI 名字表逐条对照 DEX 的结果、以及启动链（含 `SplashActivity`
  与数据存在性检查）。
* `docs/analysis/dex_disasm.txt` —— 引擎驱动的那几个 Java 类的完整反汇编。
* `docs/analysis/native_methods.txt` —— 全部 26 个 native 方法声明。
* `docs/analysis/imports_needed_libnova2.txt` —— 引擎的全部未定义符号。

## 布局

| 路径 | |
|---|---|
| `source/` | 移植本体：启动顺序、JNI 应答、EGL/GL、音频、输入、路径、配置 |
| `source/imports.c` | 导入表（`runtime/tools/gen_imports.py` 生成） |
| `launcher/` | 64 位 NRO：检查数据、选 APK、把 32 位程序装成 ExeFS 覆盖 |
| `runtime/` | 本移植所基于的 android32/dcr32 运行时（vendored） |
| `portlibs32/` | Mesa 20.1 的 32 位库 |
| `tools/` | 构建、打包、校验与素材分析脚本 |
| `docs/` | 状态、首次实机排查、逆向笔记 |

## 致谢

* [android32 / dcr32](https://github.com/aks796/android32) —— 这批 Switch 32 位
  Android 移植共用的运行时，本移植以 `runtime/` 形式内嵌。
* **MC2BP_NX**（《现代战争 2：黑色飞马》）与本项目同属一个引擎世代，它的运行时接入、
  JNI 模型与启动器约定是本移植的参照；**mc1_nx**（《现代战争：沙漠风暴》）提供了
  GL/音频/输入的骨架。
* Mesa (nouveau)、libnx、libnx32、devkitPro。
* `stb_vorbis`、`stb_image`（public domain）。

*N.O.V.A. 2* 及其全部素材版权归 Gameloft 所有。本仓库不含其中任何一部分；
本移植自身的代码为 MIT —— 见 [LICENSE](LICENSE)。
