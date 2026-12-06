# 樱花大战3 · Windows 11 窗口化启动器 🌸

> **不装内核驱动、不装 SafeDiscShim、不关驱动签名、不改一个字节的游戏文件。**
> 一个 28 KB 的启动器 + 一个 48 KB 的注入 DLL，把 2002 年的《樱花大战3》塞进一个能随便缩放、能扔到副屏、能随手 Alt-Tab 的窗口里。

![樱花大战3 标题画面](docs/images/title.jpg)

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?style=flat-square&logo=windows)
![C](https://img.shields.io/badge/C-MinGW--w64%20GCC-00599C?style=flat-square&logo=c)
![Size](https://img.shields.io/badge/binary-28%20KB%20%2B%2048%20KB-22d3ee?style=flat-square)
![Deps](https://img.shields.io/badge/dependencies-none-44cc11?style=flat-square)
![License](https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square)

---

## 这是什么？

《樱花大战3 ～巴黎在燃烧吗～》简体中文 PC 版（2001，OVERWORKS / SEGA，国内代理发行）用的是 **SafeDisc 3.18** 光盘加密。这套 DRM 依赖一个微软早已从 Windows 移除的内核驱动 `secdrv.sys`，所以原版在今天的新系统上**双击就报错，连画面都出不来**。

这个项目在原版游戏**一个字节都不改**的前提下，把缺掉的那一层在用户态补回来，顺带把 640×480 独占全屏的老窗口换成现代窗口。

放进游戏目录，双击，就这些：

```
Sakura3Launcher.exe     28 KB   启动器
S3Hook.dll              48 KB   注入模块（SecureROM 应答 + 显示层）
Sakura3.ini                      配置
```

**四件事同时成立**：

- 🚫 **不需要 `SafeDiscShim`**，也不需要 `secdrv.sys`，更不需要关闭驱动签名强制
- 🪟 **窗口化**，可以拖到任意一块显示器，可以 Alt-Tab，退出不会黑屏
- 🔍 **整数倍放大**：1×/2×/3×/4×，2× = 1280×960，3× = 1920×1440，像素级清晰
- 🖱️ **解除鼠标锁定**，鼠标不会被 `ClipCursor` 关在窗口里

**没有做的事，也说在前面**：没有真 16:9 宽屏（素材就是 4:3）、没有高清 UI（位图放大就是放大）、没有解锁 60fps（引擎逻辑和帧同步绑死）、不修游戏本身的 bug。

---

## 和 SW3-NOCD 的区别

社区里另一个能跑起来的方案是 [SoukinOKATU/SW3-NOCD](https://github.com/SoukinOKATU/SW3-NOCD)：仓库里放一个改过的 `Sakura3.exe` 和一份 `secdrv.sys`，README 要求先装 [SafeDiscShim](https://github.com/RibShark/SafeDiscShim)，装完还不行就把 `secdrv.sys` 塞进 `C:\Windows\System32\drivers`。

两条路的**目标不一样**：那个是"让游戏能启动"，这个是"让游戏能启动，并且像个现代程序"。

| | **SW3-NOCD** | **本项目** |
|---|---|---|
| 交付物 | 改过的 `Sakura3.exe` + `secdrv.sys` | `Sakura3Launcher.exe` + `S3Hook.dll` + `Sakura3.ini` |
| 是否改动游戏文件 | **是**，整个可执行文件被替换 | **否**，原版加壳 EXE 原样运行 |
| 前置依赖 | 必须先装 SafeDiscShim；部分机器还要放驱动、关签名 | **无**，零安装 |
| 系统改动 | 装第三方 Shim（写 `HKLM\...\AppCompatFlags\Custom`）；往 `System32\drivers` 写文件；可能关驱动签名强制 | **零**，只在游戏目录放三个文件 |
| 免 CD 原理 | 用已脱壳/修补的 EXE 顶替原版，让校验根本不被执行 | 保留原版 EXE，在进程内按 SafeDisc 3.18 的协议**直接应答** SecureROM 请求 |
| 窗口化 / 多屏 / 缩放 | 无 | 有（`monitor=` / `scale=` / `borderless=`） |
| 分发内容 | 包含修改过的商业可执行文件与微软驱动文件 | 只含自研代码，**不含任何游戏文件、不含任何驱动** |
| 适用版本 | 简中版（SafeDisc） | 简中版（SafeDisc 3.18），同一批；日文 SecuROM / 繁体 StarForce **不适用** |
| 维护方式 | 依赖第三方 Shim 的 SDB 名单（helper 进程名固定，改名躲不开） | 自包含，无外部依赖，改一行配置就能换行为 |
| 杀软 | 改过的 EXE 高度容易被静态误报 | 注入行为仍可能被启发式标记（诚实说明，见 FAQ） |

**几个值得展开的点：**

1. **它换 EXE，我们不动 EXE。** 换 EXE 意味着你手上那份原版被覆盖掉了，出问题没法回退，也没法验证"改的到底是哪几个字节"。这里的做法是让原版继续跑，只是把它的 ioctl 请求接过来自己回答——所以**卸载 = 删掉三个文件，游戏回到原样**。

2. **它必须装东西，我们不用。** SafeDiscShim 本身是个好项目（本项目的协议常量正是参考它的 GPL 源码实现的），但它要写 HKLM 的 AppCompat SDB，还要管理员权限；SDB 只认固定的 exe 名，改游戏名反而躲不开。这里的实现是在进程内完成应答，**不碰注册表、不碰系统目录**。

3. **`secdrv.sys` 是多余的一步。** 那个驱动在 Win10 之后签名链已经断了，塞进 `System32\drivers` 要么不加载，要么要求你关掉驱动签名强制（等于给整机降一道安全门）。本项目**完全不调用它**；系统里有没有都不影响。

4. **只有免 CD 的话，那个方案更省事。** 如果你只想要"双击能玩"、不在乎全屏和分辨率，SW3-NOCD 的步骤更短。要窗口、要多屏、要干净卸载，选这个。

---

## 截图

### 标题画面（1280×960，2 倍整数放大，主屏）

![标题](docs/images/title.jpg)

### 存档界面

![存档](docs/images/save.jpg)

### 正片（读档进入，对话正常）

![正片](docs/images/ingame.jpg)

---

## 快速开始

### 直接下载

到 [Releases](../../releases) 下 `SakuraWars3-Launcher-v1.0.0.zip`，解压到游戏根目录（和 `Sakura3.exe` 同级），双击 `Sakura3Launcher.exe`。

> 前面 2–6 秒是 SafeDisc 自解密，**双击没反应不是卡死**，等窗口自己出来。

退出：点窗口右上角 × → 游戏问"确定结束？" → 选"是"。启动器会跟着退出，不留后台进程。

### 从源码构建

只需要 **i686（32 位）MinGW-w64 GCC** 和 **[MinHook](https://github.com/TsudaKageyu/minhook)** 源码，不需要 Visual Studio：

```powershell
git clone https://github.com/Litchi01421/SakuraWars3-Launcher.git
cd SakuraWars3-Launcher

# MinHook 与 MinGW 放在哪都行，用参数或环境变量告诉构建脚本
.\build.ps1 -MingwRoot "C:\mingw32" -MinHookRoot "C:\minhook-master"
```

也可以用环境变量：

```powershell
$env:SAKURA3_MINGW   = "C:\mingw32"          # 递归查找 i686-w64-mingw32-gcc.exe
$env:SAKURA3_MINHOOK = "C:\minhook-master"   # 含 include\MinHook.h
.\build.ps1
```

产物落在 `dist\`：`S3Hook.dll`、`Sakura3Launcher.exe`、`Sakura3.ini`。

**为什么必须 32 位**：游戏是 2001 年的 32 位 PE，DLL 位数必须匹配，64 位编译器编出来的东西一行都注不进去。

---

## 配置 `Sakura3.ini`

```ini
[display]
windowed=1      ; 1=强制窗口化，0=交给游戏自己决定（全屏）
monitor=1       ; 1=主屏，2=副屏，3=第三块屏……
scale=0         ; 0=自动（取能放下的最大整数倍），1/2/3/4=固定倍数
borderless=0    ; 1=无边框（没有标题栏，Alt+Tab 仍可用）

[game]
path=.          ; 游戏目录，一般不用改
exe=Sakura3.exe ; 可选，强制指定游戏可执行文件名

[debug]
log=1           ; 1=在游戏目录生成 Sakura3.log（排查问题用）
```

| 键 | 取值 | 说明 |
|---|---|---|
| `windowed` | 0 / 1 | 强制窗口化。0 时保持游戏原本的独占全屏行为 |
| `monitor` | 1..N | 按 Windows 显示器序号。副屏一般是 2 |
| `scale` | 0..4 | 0 = 自动算；固定值超出工作区会退回能放下的最大值 |
| `borderless` | 0 / 1 | 无边框模式下仍保留 Alt+Tab / 任务栏条目 |
| `path` | 路径 | 相对路径相对于启动器所在目录 |
| `log` | 0 / 1 | 关掉可以少一点磁盘 I/O，排查时再打开 |

改完直接再双击即可，不用重启系统。

**关于 `scale`**：游戏画面是 640×480 的 2D 素材，**只有整数倍放大才是清晰的像素级放大**（2 倍 = 1280×960，3 倍 = 1920×1440）。非整数倍会出现模糊和像素错位，所以这里不提供 1.5 倍这种选项。
`scale=0` 时按当前显示器工作区自动算：1080p 上给 2 倍，1440p 上给 3 倍。

---

## 4× 超采样与 HD 贴片（v1.1）

v1.0 只做窗口化与整数缩放；v1.1 起，`S3Hook.dll` 在**不改任何游戏文件**的前提下做两件事：

1. **几何 4× 超采样**：所有 2D 绘制顶点乘 `[render] ss`（默认 4），后缓冲 2560×1920 再交给系统缩放。UI、文字、teg 边框的边缘因此是真实 4 倍采样出来的，不是拉伸。
2. **HD 贴图替换**：把游戏自己解出来的 2D 贴片按内容哈希认出来，换成 waifu2x 重建的 4× 版本。贴片以裸文件放在 `hdpack\`，一个文件服务该贴图在**任何场景**的全幅使用。

```ini
[render]
ss=4                 ; 1=原生 640x480, 4=2560x1920
; hdbudget=384      ; HD 贴图显存预算 (MB)，默认 384
```

完整规范（key 算法、文件格式、门禁、出包工具链）见 [`docs/HD-PACK.md`](docs/HD-PACK.md)。

**这套东西的边界，先说清楚**：

* 视频/过场不做贴图替换，只吃 4× 几何 —— 它的纹理每帧都在变，缓存没有意义
* HD 包不含任何游戏原始资源，只有「从你自己的游戏里解出来、再放大」的贴片，因此**不能分发**
* 没命中 HD 包的贴图不会出错，只退回 4× 几何
## 常见问题

**双击 `Sakura3Launcher.exe` 没反应？**
先等 6 秒——前面是 SafeDisc 自解密。还是没窗口，看游戏目录的 `Sakura3.log`，正常应该能看到 `found game process`、`secdrv: DeviceIoControl #n`、`layout: ...` 三类记录。

**窗口出来了但全黑 / 白屏？**
多半是 D3D8 → D3D9 转换层的问题。日志里找 `Present #n`，如果一直不增长说明设备没建起来；试 `windowed=1` + `scale=1` 排除缩放因素。

**Windows Defender / 杀软报警？**
这个工具的行为是"把 DLL 注入到游戏进程并挂钩 API"，这在行为启发式里天然敏感。需要说明的是：**它不联网、不读浏览器数据、不写系统目录、不碰注册表**，你可以自己读 `src\` 里全部代码（一共四份文件）。如果介意，把游戏目录加入排除项即可。

**日文版 / 繁体中文版能用吗？**
**不能。** 这个项目只针对简中版的 **SafeDisc 3.18**。日文原版用 SecuROM、繁体版用 StarForce，是另外两套完全不同的 DRM，这里的应答表对它们无效。

**会不会影响我的存档？**
不会。存档读写路径没被拦截。实测卸载 SafeDiscShim 后直接读旧档进正片正常。

**CPU 占用一直 30% 以上？**
老引擎自己的忙等（主循环空转），不是 DRM 在重试。卸载 Shim 前后一致，与本项目无关，也不影响可玩性。

**怎么彻底卸载？**
删掉 `Sakura3Launcher.exe`、`S3Hook.dll`、`Sakura3.ini`（以及 `Sakura3.log`）即可。游戏本体一个字节都没被改过，删完就是原版。

---

## 它是怎么做到的

### 一句话版

启动器拉起 `Sakura3.exe` → SafeDisc 壳派生几个 helper 进程 → 启动器把 `S3Hook.dll` 注入到这条链上的每一个进程 → DLL 在加载器通知里改掉导入表，把 `\\.\SecDrv` 的打开换成一个本地句柄，并在游戏进程里内联挂钩 `DeviceIoControl` / `NtDeviceIoControlFile`，按 SafeDisc 3.18 的固定协议直接应答 → 同一份 DLL 再挂 `Direct3DCreate8`，改掉 `CreateDevice` 的参数、接管 `Present`。

全程用户态，不改注册表，不写系统目录，不碰游戏文件。

### SecureROM 应答表

主 ioctl 是 `0xEF002407`（备用 `0xCA002813` 直接失败）。输入缓冲 0x514，输出 0x610（调用方常传 0xC18）。**应答全部是常量，不读光盘、不读注册表、不联网**：

| 命令 | 前置条件 | 应答 |
|---|---|---|
| `0x3C` | — | `ExtraData[0] = 0x400` |
| `0x3D` | — | `0x2C8` |
| `0x3E` | — | `0x5278d11b` |
| `0x3F` | `outLen == 0xC18` 且 `extra[0] <= 0x60` | `0` |
| `0x40` | `extra[0]`、`extra[1]` 非 0 | `extra[1] <= 0x80 ? 0x56791283 : 0x587C1284` |
| `0x41` | `extra[0] & 0xff` 非 0 | 只设 `ExtraDataSize = 4` |
| `0x42` | — | 失败 |
| `0x43` | `extra[0] == 0x98A64100`、`extra[1] <= 7`、`extra[1] != 4` | `0` |

版本号固定返回 **4.3.86**。校验数据 `VerificationData` 只依赖 `KUSER_SHARED_DATA.TickCountLow`（`0x7ffe0320`）走一条乘法链：

```
vd[0] = *(volatile DWORD*)0x7ffe0320
cur   = 0xf367ac7f
for i = 3..1:  cur = 0x361962e9 - 0xd5acb1b * cur;  vd[i] = cur
vd[0] ^= cur
```

**这就是关键**：整套"正版验证"不含任何光盘数据，所以用户态模拟在原理上完全可行，不需要镜像、不需要光驱、不需要驱动。

### 进程链

```
Sakura3.exe (stub)
  └─ ~e5d141.tmp          壳的解密器，会把命令打到驱动
       └─ Sakura3.exe     真游戏（被重新拉起）
            └─ ~e5d141.tmp 第二个 helper
另有 Cleanup.exe 环节
```

每一环都要注入，否则真游戏进程拿不到应答。启动器 **5 ms 轮询 30 秒**，对每个 `~*.tmp`、每个游戏 exe 实例各注入一次；找到游戏后**继续扫 5 秒**覆盖后续 helper。

### 三个坑（这段是踩出来的）

**坑一：MinHook 在 SafeDisc 壳里必然死锁。**
`MH_EnableHook` 需要挂起进程内全部线程，而壳里的 DRM 线程正卡在 `CreateFileA` 上等应答——挂起它，应答永远不来；等应答，钩子永远装不上。实测每次都停在装第 4/5 个钩子的位置，日志停在上一行不再前进。
**处置**：SecDrv 相关钩子全部放弃 MinHook，改为**改写导入表（IAT）**——纯数据写，不需要挂起任何线程。

**坑二：只改 IAT 还不够，DRM 会缓存函数指针。**
`~df394b.tmp`（SafeDisc 的解密模块）在初始化时把 `DeviceIoControl` 的地址抄进自己的全局变量，之后不再走 IAT。
**处置**：在游戏进程里额外对 `kernel32!DeviceIoControl` 与 `ntdll!NtDeviceIoControlFile` 做**内联挂钩**，IAT 与内联两条路互为兜底。

**坑三：`~df394b.tmp` 加载得太晚，轮询来不及。**
它加载后 **3 ms 内**就开始连打 192 条命令，20 ms 轮询根本抢不到。
**处置**：注册 `LdrRegisterDllNotification`，在**模块加载回调里同步改写它的导入表**，抢在它第一行代码之前。回调里只对通知给的 `DllBase` 补 IAT，不做模块枚举，避免 loader lock 重入。

### 显示层

- 挂 `Direct3DCreate8` → 拿到 `IDirect3D8` 后改它的 `CreateDevice` 虚表项
- 在 `CreateDevice` 里把 `Windowed` 改成 TRUE、`SwapEffect` 改成 `D3DSWAPEFFECT_DISCARD`、`BackBufferCount` 提到 2
- `Present` 里做窗口布局：选显示器 → 算整数倍 → `SetWindowPos` → 每帧检查尺寸变化
- `ChangeDisplaySettingsA/W` 变空操作（不然切窗口化时游戏会把桌面分辨率改掉）
- `ClipCursor` 变空操作（解除鼠标锁定）

---

## 验证记录

全部在 **Windows 11 24H2 / 1920×1080 主屏 + 双副屏** 实机上跑：

| 项目 | 结果 |
|---|---|
| 原版 SafeDisc 3.18 加壳 EXE，未修改 | 通过 |
| 机器上**完全没有** SafeDiscShim（安装目录 / SDB / AppCompat 条目全清） | 通过 |
| 机器上**没有** `secdrv.sys` | 通过 |
| 未关闭驱动签名强制 | 通过 |
| 一次启动全过程 SecureROM 命令数 | **6 条**（3C ×1、3E ×1、3F ×4、43 ×1），失败 **0 条** |
| 运行期是否周期性校验 | **否**，全部集中在启动阶段 |
| 标题画面 → 存档界面 → 读档进正片 | 通过 |
| 1280×960 / 2 倍整数放大 / 主屏 | 通过 |
| 窗口化后 Alt-Tab、退出不黑屏 | 通过 |
| 正常退出（游戏内"结束"确认框） | 通过 |

> 顺带记录一个现象：SafeDiscShim 的 AppCompat SDB 名单里**只有 helper 名**（`~e5.0001`、`~e5d141.tmp`、`~ef7194.tmp`、`~f1d055.tmp`、`~f39a36.tmp`、`~f51e43.tmp`、`~fad052.tmp`），**`Sakura3.exe` 本身不在名单里**。所以"把游戏 exe 改名躲开 Shim"这条路是无效的——它匹配的是 helper，不是游戏名。

---

## 目录结构

```
SakuraWars3-Launcher/
├─ src/
│  ├─ launcher.c            # 进程发现 + 注入 + 生命周期
│  ├─ hook.c                # SecureROM 应答 + d3d8 窗口化（主体）
│  ├─ log.c                 # 原子追加写日志
│  └─ common.h              # 共用声明
├─ dist/                    # 预编译产物（Release 用）
│  ├─ Sakura3Launcher.exe
│  └─ S3Hook.dll
├─ docs/
│  ├─ TECHNICAL.md          # 技术报告：L1 脱壳判定 + L2 实现 + 脱离 Shim 的完整过程
│  └─ images/               # README 用截图
├─ build.ps1                # 一行构建（MinGW-w64 GCC + MinHook）
├─ Sakura3.ini              # 默认配置
└─ LICENSE                  # GPL-3.0
```

---

## 兼容性

| 版本 | 加密 | 支持 |
|---|---|---|
| 樱花大战3 简体中文版 | SafeDisc 3.18 | ✅ 本项目目标 |
| サクラ大戦3 日本語版 | SecuROM | ❌ 协议不同 |
| 櫻花大戰3 繁體中文版 | StarForce | ❌ 协议不同 |

系统：Windows 10 / 11（x86 与 x64 均可，游戏本身是 32 位）。不依赖 .NET、不依赖 VC 运行库、静态链接。

---

## 已知限制

- **没有真宽屏**：场景和人物立绘都是 640×480 预渲染素材，拉成 16:9 只会把人压扁。窗口保持 4:3 是正确的。
- **没有高清 UI**：UI 是位图，放大就是放大，不会变清晰。
- **不解锁 60fps**：引擎逻辑与帧同步绑定，硬改会出各种时序 bug。
- **不修游戏本身的 bug**，也不加新功能。它只是个把老游戏装进现代窗口的壳。
- **不做通用免 CD**：只针对这一个游戏的这一套 DRM，不能拿去跑别的 SafeDisc 游戏。
- 极老的显卡驱动上 D3D8 → D3D9 转换层可能仍走软件渲染。

---

## 更新日志

**v1.0.0（2026-12-06）**
- 首个公开版本
- SecureROM 用户态应答（3C/3D/3E/3F/40/41/42/43，版本 4.3.86）
- 导入表改写 + 加载器通知 + 内联挂钩三级兜底
- 进程链全覆盖注入（stub / helper / 真游戏 / Cleanup）
- D3D8 窗口化、多显示器、1–4 倍整数放大、无边框
- 解除 `ClipCursor` 鼠标锁定
- 在完全卸载 SafeDiscShim 的机器上实测通过

---

## 致谢

- **[RibShark/SafeDiscShim](https://github.com/RibShark/SafeDiscShim)** — 本项目的 SecureROM 协议常量与判定条件参考了它的实现（GPL-3.0）。没有它先把协议摊开，这里不可能在用户态完成应答。
- **[TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook)** — API 内联挂钩。
- **[SoukinOKATU/SW3-NOCD](https://github.com/SoukinOKATU/SW3-NOCD)** — 社区里最早的简中版免 CD 尝试，证明了这条路走得通。

## License

[GPL-3.0](LICENSE)。

本仓库**不包含**游戏本体、游戏资源、`secdrv.sys` 或任何修改过的游戏可执行文件。仅适用于你**已经合法持有**的《樱花大战3》副本。
