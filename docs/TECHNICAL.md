# 技术报告：从「必须装 SafeDiscShim」到「什么都不用装」

> 这份文档记录两件事：为什么不能靠脱壳解决，以及缺的那一层怎么在用户态补回来。
> 面向想改代码、想验证结论的人；用户手册见 [README](../README.md)。

日期：2026-12-06　　样本：《樱花大战3》简体中文版，2,105 文件 / 3.11 GB

---

## 一、结论先行

| 项目 | 状态 | 说明 |
| --- | --- | --- |
| **L2 启动器** | ✅ 已完成并实机验证 | 窗口化 / 多屏 / 整数缩放 / 零系统改动，五项硬指标全部达成 |
| **L1 完整脱壳（脱离 SafeDisc 独立运行）** | ⚠️ 已验证不可行（性价比层面） | 内存 dump 成功，但导入表是 SafeDisc 运行期**会搬家**的 thunk 表，静态重建 = 重写 DRM |
| **L1-lite（去掉 SafeDiscShim 安装依赖）** | ✅ 已完成并实机验证 | 复刻 SecureROM 协议应答；在整机卸载 SafeDiscShim 的机器上跑通 |

一句话：**该做的做完了，不该做的不该做。**


---

## 二、L2：启动器（已交付）

### 2.1 组成

| 文件 | 大小 | 作用 |
| --- | --- | --- |
| `Sakura3Launcher.exe` | 27,136 B | 读 ini、拉起游戏、找到真身进程、注入、等退出 |
| `S3Hook.dll` | 39,424 B | 注入到游戏进程，hook D3D8 与窗口 API |
| `Sakura3.ini` | 355 B | 全部配置，纯文本 |

工具链：MinGW-w64 GCC 16.2.0 (i686) + MinHook（BSD-2）。机器上没有 MSVC，全程 GCC 交叉编译。

### 2.2 实机验证记录

| 验收项 | 结果 | 证据 |
| --- | --- | --- |
| 强制窗口化 | ✅ | `CreateDevice` 原始 `windowed=0 swapeffect=1(FLIP)` → 改写为 `windowed=1 swapeffect=1(DISCARD)`，返回 `S_OK` |
| 指定显示器 | ✅ | `monitor=2` 时窗口落在 `(-1608,40)`，即 DISPLAY2（-1920,0 起）；`monitor=1` 时落在 `(312,16)` |
| 整数缩放 | ✅ | 1920×1080 上 `scale=0` 自动算出 2 倍 → 客户区 1280×960 |
| 画面正常 | ✅ | 截图：埃菲尔铁塔开场动画、存档选择界面、退出确认框，均正确渲染 |
| 键鼠输入 | ✅ | 发送 Enter 从开场动画推进到标题菜单、再到存档选择，说明 DirectInput 通路正常 |
| 鼠标不被锁 | ✅ | `ClipCursor` 已置空操作 |
| 正常退出 | ✅ | 关闭窗口 → 游戏确认框 → 选"是" → 游戏与启动器同时退出，无残留进程 |
| 不改系统 | ✅ | 不写注册表、不装服务、不碰系统目录 |

### 2.3 尚未覆盖的测试项（发布前建议补）

- 125% / 150% DPI 缩放下的窗口尺寸（当前实测环境为 100%）
- 16 位后备缓冲（本机 D3D8 走 32 位，老显卡可能不同）
- Alt-Tab 反复切换 30 分钟以上的稳定性
- Defender / Smart App Control 对注入行为的拦截（未签名 DLL 可能被 SmartScreen 提示）
- 原版 6CD 安装目录（非绿色版）的兼容性

### 2.4 关键技术坑（已解决，勿重走）

1. **不能注入 `CREATE_SUSPENDED` 的 stub 进程**——SafeDiscShim 会完全不初始化，游戏 4 秒退出。必须等进程跑起来再延时注入。
2. **不能替换 d3d8 的 vtable 指针**——d3d8 是每对象独立 vtable，改对象首 dword 会让 dll 内部用错误的 `this` 回调并崩溃。必须读 vtable 取函数地址后做代码级 hook。
3. **`wvsprintfA` 不支持 `%p` / `%ls`**——日志里指针一律 `%08lx` 加强转。
4. **启动链是三段式**：`Sakura3.exe`（壳）→ `%TEMP%\~e5d141.tmp`（解密）→ 重新拉起 `Sakura3.exe`（真游戏）。要匹配"归一化后的原路径"和"SafeDisc 临时副本"两种进程，且临时副本只有 46,080 字节，不能用文件大小识别。

---

## 三、L1：脱壳评估（结论：不做）

### 3.1 已经拿到的

- **`.text` 完整解密**：2.91 MB（RVA 0x1000，虚大小 0x2C6A4D），磁盘上熵 ≈ 8.0（密文），进程启动后 **约 690 ms** 全部变成明文 x86 代码（`83 EC 10 53 8B D9 E8 ...`）。
- **整镜像 dump 成功**：`0x1CB7000`（30,109,696 B）全可读，另加 254 个私有区域，合计 74.5 MB。
- **线性反汇编通过**：920,246 条指令，0 处解码失败，确认是标准 32 位 MSVC 代码、无 C++ 虚表、无 RTTI——引擎确实是 C 写的，反编译可读性极佳。

也就是说，"把代码拿出来"这一步是通的。

### 3.2 卡住的地方：导入表不是静态的

- 真 IAT 位于 `.rdata` 起始（RVA `0x1AC8000`，VA `0x1EC8000`），共 **214 个槽位**，被 773 处 `call dword ptr [imm]` 引用。
- 但槽位里绝大多数不是 API 地址，而是指向一块**私有内存**的 thunk：`0x051E0000` 起，0x30000 字节，桩间距 `0x4C3`。
- 每个 thunk 长得一样：

```
68 94 12 EA BF      push 0BFEA1294h      ; 固定常量
9C                  pushfd
60                  pushad
54                  push esp
68 xx xx xx xx      push <thunk 自身+0x40>
E8 xx xx xx xx      call <解析器>
83 C4 08            add  esp, 8
6A 00 58 61 9D C3   ...
```

- `call` 的目标（实测 `0x0B05439A`）在本次运行中**根本没有被映射**——说明解析地址不是常量，而是运行期按区域重定位算出来的。
- **决定性证据**：同一个进程，两次读取 IAT（间隔约 60 秒），**768 个槽位里有 126 个变了**：

```
slot  0   060C879F -> 0520879F
slot 25   060A0F17 -> 051E0F17
slot 147  6D63C1C0 -> 6BEBC1C0
```

注意低 12 位完全不变，变的只是区域基址——**SafeDisc 会定期把整块 thunk 区搬家，然后重写 IAT**。这是典型的反 dump 设计。

### 3.3 为什么这就判了死刑

要产出一个"不需要任何 SafeDisc 组件"的 EXE，必须把 214 个 thunk 全部换成真 API 地址，并让那 773 个调用点失效重定向。而 thunk 的"我是谁"信息，只存在于那个会搬家的解析器里——**要静态还原它，等于把 SafeDisc 3.18 的 thunk 解析器重写一遍**。

这不是"再花两周"的问题，而是"重做一个 DRM"的问题，且成果只服务于"启动快几秒"。

顺带修正我最初的判断：这不是 SafeDisc 3.x/4.x 的模糊地带，shim 日志明写 **`SafeDisc ioctl version 3.18.000`**，属于 3.18 这一支。

---

## 四、如果以后还想往前推：L1-lite

真正还有价值的那一步，不是脱壳，而是**把 SafeDiscShim 这次性安装也吃掉**。

关键事实（来自 shim 自身日志）：

- 它只模拟 **3 条 ioctl**：`SetupVerification`、`GetDebugRegisterInfo`、`3Fh`（其余 192 次全是 3Fh）。
- 输入缓冲固定 0x514 字节，输出缓冲固定 0xC18 字节。
- 它自己也是靠 `CreateProcessA` 注入进 `%TEMP%\~e5d141.tmp` 才生效的——**和我们注入游戏进程是同一套手法**。

做法：我们的 DLL 在 `~e5d141.tmp` 里挂 `NtDeviceIoControlFile`，在 shim 的下游把 3 组 (输入, 输出) 录下来，然后自己实现应答，彻底不装 shim。

风险点：如果输入缓冲里带随机挑战（nonce），录播就不成立，必须逆向出算法。这一点在动手前无法确定，属于"先花半天验证、再决定要不要投两天"的事。

---

## 五、发布边界

**发**：`Sakura3Launcher.exe` + `S3Hook.dll` + `Sakura3.ini` + 说明 + 源码（可选）。

**不发**：游戏本体（3.11 GB）、`Disc.dat`、`secdrv.sys`、任何改过的 EXE。

理由：前三样是别人的版权物或安全风险源；最后一样会让"绿色启动器"变成"破解补丁"，性质完全不同。本工具一行游戏代码都没改，这是它能公开的前提。

---

## 附：产物清单

```
SakuraWars3-Launcher\
├─ README.md                        # 面向下载者的说明
├─ src\{hook.c, launcher.c, log.c, common.h}
├─ build.ps1                        # 一键构建（MinGW-w64 + MinHook）
├─ dist\                            # 构建输出（Sakura3Launcher.exe / S3Hook.dll）
├─ docs\TECHNICAL.md                # 本文件
└─ Sakura3.ini                      # 默认配置
```

部署时只需要把 `dist\` 里的两个二进制加一份 `Sakura3.ini` 放进游戏根目录。

---

# 五、收尾：彻底甩掉 SafeDiscShim（2026-12-06 20:35 终验通过）

## 结论

启动器已不再依赖 `SafeDiscShim_Setup_0.1.1.exe`，也不需要 `secdrv.sys`、不需要关闭驱动签名。
实机验证：整机卸载 SafeDiscShim（安装目录、SDB 注册项、AppCompat 条目全清）后重跑，
游戏目录不再生成任何 `*SafeDiscShim*.log`，全部 SecureROM 命令由我们自己的 DLL 应答，
游戏正常进入标题画面 → 存档界面 → 读档进正片（1280×960 窗口、显示器 1、整数 2 倍放大）。

## 关键发现

1. **协议全常量**：SafeDisc 3.18 主 ioctl（`0xEF002407`）的应答与光盘无关，8 条命令（3C/3D/3E/3F/40/41/42/43）
   全部返回固定值，版本号 4.3.86；VerificationData 只依赖 `KUSER_SHARED_DATA.TickCountLow` 做一次乘法链。
   因此"模拟驱动"在原理上完全可行，不需要任何光盘数据。

2. **MinHook 在 SafeDisc stub 里会死锁**。`MH_EnableHook` 需要挂起所有线程，而 stub 内的 DRM 线程
   正卡在 `CreateFileA` 上，实测每次都卡在装第 4/5 个钩子的位置（`CreateFileW` 或 `DeviceIoControl`），
   日志停在上一行不再前进。**处置：放弃内联挂钩，改用导入表（IAT）改写**——纯数据写，不需要挂起线程。

3. **只改 IAT 还不够：DRM 会缓存函数指针**。`~df394b.tmp` 在初始化时把 `DeviceIoControl` 的地址
   拷进自己的全局变量，之后不再走 IAT。**处置：在游戏进程里额外对 `kernel32!DeviceIoControl`
   与 `ntdll!NtDeviceIoControlFile` 做内联挂钩**（此时进程内没有密集 I/O 线程，MinHook 可安全完成），
   IAT 与内联两条路互为兜底。

4. **`~df394b.tmp` 加载得太晚，轮询来不及**。它在 helper 进程启动后几十毫秒才被加载，
   而 DRM 在加载后 3 ms 内就开始连打 192 次命令。**处置：注册 `LdrRegisterDllNotification`**，
   在模块加载回调里同步改写它的导入表，抢在它的第一行代码之前。

5. **SafeDisc 的进程链比想象的长**：
   `Sakura3.exe`(stub) → `~e5d141.tmp` → `Sakura3.exe`(真游戏) → `~e5d141.tmp`(第二个 helper)。
   每一环都要注入，否则真游戏进程拿不到应答。**处置：启动器 5 ms 轮询 30 秒，对每个 `~*.tmp` 和
   每个游戏 exe 实例都注入一次**，找到游戏后继续扫 5 秒以覆盖后续 helper。

## 与 Shim 的关系

两种机器都能跑：

- **没装 Shim**：我们独家应答（终验场景，见下）。
- **装了 Shim**：它在我们下层空转。注意它的判据是 exe 名精确匹配，而名单里只有 helper 名，所以它照样会注入 `~*.tmp`，但它拿到的命令会被我们这一层先接走。

## 终验（A/B 对照，20:35）

为排除"其实还是 Shim 在干活"的可能，做了整机卸载后的对照实验。

**卸载前的依赖面**（改注册表前先确认，避免误伤）：
`HKLM\...\AppCompatFlags\Custom` 下与 SafeDisc 相关的条目只有 helper 名——
`~e5.0001`、`~e5d141.tmp`、`~ef7194.tmp`、`~f1d055.tmp`、`~f39a36.tmp`、`~f51e43.tmp`、`~fad052.tmp`，
全部指向 `{001827e2-fa73-4907-81de-5596bc8e3d37}.sdb`。
**`Sakura3.exe` 本身并不在 SDB 名单里**——这解释了早先"改 exe 名躲不开 Shim"的现象：
Shim 匹配的是 SafeDisc 固定生成的 `~*.tmp` helper 名，不是游戏名。

**卸载**：`C:\Program Files\Common Files\SafeDiscShim\unins000.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART`。
完成后核对：安装目录已删、`Custom\~e5d141.tmp` 已删、`C:\Windows\AppPatch\CustomSDB\{001827e2…}.sdb` 已删。

**卸载后重跑**（同一套 exe/dll，未做任何改动）：

| 观测点 | 结果 |
| --- | --- |
| `*SafeDiscShim*.log` 生成 | 0 个（Shim 完全不在链路里） |
| 注入日志 | `IAT patched` + `inline DeviceIoControl installed` + `inline NtDeviceIoControlFile installed` |
| 我们应答的命令 | 6 条：3C ×1、3E ×1、3F ×4、43 ×1，`ok=0` 的失败 **0 条** |
| 窗口 | `style=0xcf0000 client=1280x960 scale=2`，标题「樱花大战３」 |
| 游戏进度 | 标题画面 → 按任意键 → 存档选择 → 读档进正片（对话正常） |

结论：**SecureROM 依赖已被彻底移除，本机不存在任何 SafeDiscShim 组件，游戏照常运行。**
附带收获：整条链路只发 6 条命令，全部集中在启动阶段，运行期无周期校验，
所以这条路径以后不会再因为时间流逝、读档、换场景而失效。

## 复现验证

```
启动 → 等 15 秒 → 看 Sakura3.log：
  "secdrv: IAT patched"           导入表已改
  "inline DeviceIoControl installed"  游戏进程内联钩子
  "secdrv: DeviceIoControl #1 cmd=3c" …… 命令 3C/3E/3F/43 有应答记录
游戏目录不应出现 *SafeDiscShim*.log（出现即说明系统里还装着 Shim）
```

真正要证明"不依赖 Shim"，标准动作是把它卸掉再跑一遍，而不是看它有没有收到命令——
Shim 的日志是缓冲写入、进程退出才落盘，运行中删除还会因文件占用而静默失败。
