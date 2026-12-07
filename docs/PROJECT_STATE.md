# 樱花大战 3 ～巴黎在燃烧吗～ · 4K 重制项目 · 状态与踩坑总账

> **每次开工先读这个文件。** 第 4 节是死坑清单，第 5 节是已经钉死、不用再查的技术事实。
> 最后更新：2026-12-07

---

## 0. 一句话现状

免驱动启动器已交付并开源；CCL 压缩确认解不开也不需要解；**2D 渲染管线已解剖完成——引擎把每张 2D 图切成 64×64 贴片，运行期可完整回收并逐像素重建帧（标题画面已 1:1 复原）**。4K 路线定为「呈现层替换（B）」，并向「引擎重建（A）」过渡。

**2026-12-07 01:20 里程碑：B 路线端到端闭环已在实机跑通**——游戏以 2560×1920 后缓冲渲染（几何 ×4），把 waifu2x 4× 重建的整帧切成 256×256 贴片后按内容哈希注入，**实机截帧与离线 waifu2x 结果逐像素完全一致（mean diff = 0.00）**。标题画面已实现真·4 倍细节。

---

## 1. 目标与法律边界

| 项 | 内容 |
|---|---|
| 目标 | 在**无源码**条件下把本作做到 4K |
| 法律 | 用户已与版权方签订购买合同，IP 处于冷藏状态 |
| 已知缺口 | 版权方不交付源码/开发资料（"日版发行版不对外"） |
| 仍需用户确认 | 合同是否含**改编权/重制权**（不只是发行权）、声优表演权、音乐（作曲+唱片）权、中文字库商用授权 |

**未确认前不做的事**：对外发布重制成品、商用分发、替换语音。

---

## 2. 资产盘点（2026-12-07 实测）

根目录 `D:\Sakura3green-test\Sakura3green`，**2575 文件 / 3.12 GB**。

| 扩展名 | 数量 | 体积 | 判读 |
|---|---|---|---|
| `.dat` | 119 | 2066 MB | 混合：`AGR1` 事件 CG（313MB）、`AKAO` 表情、`MOVDATA` 过场（1.68GB）、`meswin_*` 对话框件 |
| `.afs` | 5 | 543 MB | CRI 音频归档 |
| `.bc` | 158 | 121 MB | `MDLI` 角色/场景 3D 模型（**不是 2D 立绘**） |
| `.ESM` | 25 | 111 MB | `GRO1` 脚本包 |
| `.snd` | 73 | 92 MB | 音效 |
| `.GDO` | 33 | 52 MB | `GDIO` 模型包 |
| `.GDT` | 33 | 23 MB | `GDIT` 贴图/模型包 |
| `.CCL` | 32 | 15.5 MB | `BPV1` 背景图集，**32/32 全部 BPV1** |
| `.mbo` `.go2` `.GRT` `.grct` `.cbd` | 600+ | 86 MB | 待判读 |

音频：CRI **ADX**，头 `0x8000`，条目 +0x1E 处 `(c)CRI`，实测单声道 22050Hz 4-bit ADPCM。ffmpeg / vgmstream 直解，零风险。

---

## 3. 技术架构（三层，逐层叠加）

```
第 1 层  启动器      Sakura3Launcher.exe + S3Hook.dll
         目标：免 SafeDiscShim、窗口化、整数缩放、多屏
         状态：已交付，v1.0.0 已发布
                    ↓
第 2 层  抓取器      S3Hook.dll 的 texdump 模块（texdump.enable 开关）
         目标：运行期回收全部纹理 + 绘制调用 + 帧重建
         状态：已跑通，标题画面 1:1 复原
                    ↓
第 3 层  重制器      4× 几何 + HD 贴图包（B 路线）
         目标：2560×1920 渲染
         状态：未开工，钩点已确定
```

关键设计：**不去逆压缩算法**。引擎自己会解 `.CCL`，在 `SetTexture` 处抄它解码后的像素即可。

---

## 4. 踩坑清单（死坑，别再踩）

### 4.1 破解 / 免 CD 阶段

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 1 | 改 exe 名躲不开 SafeDiscShim | Shim 的 SDB `{001827e2-…}` 只匹配 **helper 名**（`~e5.0001`、`~e5d141.tmp`、`~ef7194.tmp`、`~f1d055.tmp`、`~f39a36.tmp`、`~f51e43.tmp`、`~fad052.tmp`），与主 exe 名无关 | 放弃改名，改为自己实现 SecureROM 协议 |
| 2 | MinHook 在 SafeDisc 壳里必死锁 | 壳在 IAT 上做了自校验/重定向 | 不在壳里下钩，改为注入 + 协议层实现 |
| 3 | 只改 IAT 不够 | `~df394b.tmp` 缓存了函数指针 | 加内联钩 |
| 4 | 卸载 Shim 后游戏仍要 CD | 需要完整 SecureROM（3C/3D/3E/3F/40/41/42/43，版本 4.3.86） | 用户态完整实现，6 条命令、失败 0 条 |

### 4.2 启动器 / 窗口化阶段

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 5 | 窗口化后画面被裁 | 游戏 640×480，客户区 1280×960，非客户区占了 16×39 | 截图裁剪用 `(8,31,1280,960)` |
| 6 | 截图截到别的窗口 | 游戏窗口常被遮挡 | 先 `SetWindowPos(hwnd,-1,…,SWP_NOSIZE\|SWP_NOMOVE)` 置顶，截完 `-2` 恢复 |
| 7 | 发键游戏没反应 | 游戏吃 DirectInput | 必须 `SendKeys`，`PostMessage` 无效 |
| 8 | 鼠标被锁在窗口里 | 游戏调 `ClipCursor` | 钩 `ClipCursor` 返回 TRUE 不执行 |

### 4.3 发布阶段（GitHub）

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 9 | Git Data API 返回 409 | 仓库零 commit 时不能直接建 tree/commit | 先用 **Contents API** `PUT /contents/README.md` 造出首个 commit |
| 10 | Contents API 用 POST 报 404 | 方法错了 | 必须 `-X PUT` |
| 11 | 本机没有 git | 环境未装 | 全程 `gh api`（`C:\Program Files\GitHub CLI\gh.exe`，已登录 `Litchi01421`） |

### 4.4 资产分析阶段

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 12 | 以为角色是 2D 立绘，打算"放大 4 倍" | `.GDO` 里是 `MDLI` 3D 卡通渲染模型 | **推翻假设**。角色重制 = 3D 模型重制，工期 +6–10 个月，是全项目最贵的一项 |
| 13 | `.CCL` 直读全是噪声 | 像素是**压缩**存储。256×256 的可用区间只有 23,904 字节，8bpp 要 65,536、4bpp 要 32,768、16bpp 要 131,072——三种直存全放不下 | 用字节预算反推排除直存；逐一渲染排除 RGB565/ARGB1555/大端/8bpp/4bpp/全部 twiddled 序，**确认全是噪声**。结论：不逆压缩，改运行期抓 |
| 14 | 静态找脚本 VM 找不到 | 768 个 switch 跳转表里没锁定哪个吃 `.ESM` | 需要运行期下断点（未做） |

### 4.5 运行期抓取阶段（本次，全是硬坑）

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 15 | **抓纹理 0 个文件，日志里连 "hook is live" 都没有** | `SetTexture` 的 vtable 索引写成了 **62**，真值是 **61**。挂错位置不报错、不崩溃、**静默零命中** | 写 `tools/vtidx.c`，用 `offsetof(IDirect3DDevice8Vtbl, m)/4` 在编译期取真值。**任何 vtable 钩子都必须先这样钉死索引，不许凭记忆推** |
| 16 | 游戏跑到一半 `Reset` 返回 `0x88760868`（D3DERR_DEVICELOST），进程秒退 | 为了不让游戏释放纹理，给**每张**纹理 `AddRef` 保活——包括 `D3DPOOL_DEFAULT` 的。D3D 要求 Reset 前释放全部默认池资源 | 只保活 `D3DPOOL_MANAGED`/`SYSTEMMEM`，跳过 `D3DPOOL_DEFAULT` |
| 17 | 纹理抓到的全是空白 | 纹理**先创建、游戏再自己 Lock 填内容**，创建时抓必然是空的 | 加 `texdump.snap` 标记文件：出现时下一帧把所有已创建纹理整体快照一次 |
| 18 | `DrawPrimitiveUP` 钩子挂上了，但一帧只有 `FRAME_END`、没有任何绘制 | 本作 2D 走 **`SetStreamSource` + `DrawPrimitive`**（顶点缓冲），不走 UP | 两路都钩：`SetStreamSource` 记录 stream0，`DrawPrimitive` 里 `Lock(READONLY)` 读顶点 |
| 19 | 拼出来的帧每格出现**黑色斜三角** | 游戏四边形顶点序是 `TL,BL,TR,BR`（Z 序），我按 `0,2,3` 剖分 | 必须剖成 `(0,1,2)` + `(1,3,2)` |
| 20 | 拼图全黑 | `index.txt` 里的 `t64x64` 是**尺寸 token**，不是文件名；真名是 `t100_64x64_f23.raw` | 用 `前缀+序号+WxH+fmt` 重新拼文件名 |
| 21 | 想重抓一帧，删了 `draws.txt` 却没生效 | DLL 持有的 `FILE*` 仍指向**已删除的 inode**，Windows 上继续写进去，新文件不会出现 | 要么重启进程，要么在 DLL 里写成"每次 arm 重开文件"。当前是重启解决 |

### 4.6 工具链 / 环境坑

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 22 | `[GC]::ShowWindow` 报"System.GC 没有此方法" | PowerShell 里 `GC` = `System.GC` | C# 辅助类改名为 `WinCap`，且每次 `Add-Type` 换类名（`F`/`F2`…）避免重复定义冲突 |
| 23 | 部署 DLL 报"文件被占用" | 游戏进程还在跑 | 先 `Stop-Process`，等 2 秒，再 `Copy-Item` |
| 24 | 注入器报 "dll did not signal readiness within 5 s" | helper 进程（`~e5d141.tmp`）的 DllMain 偶发阻塞 | 偶发，重试即可；别在同一秒清 `%TEMP%\~*` |
| 25 | AI 超分输出是 1773×1330 而不是 2560×1920 | 平台侧限制 | 真 4K 必须本地渲染，AI 只负责生成**贴片级**资产 |
| 26 | 本机没有 `git` / `python` / `ffmpeg` | 环境未装 | 用 `gh api` 代替 git；用 C（i686 mingw）+ PowerShell 代替 python；ffmpeg 需要时再装 |

### 4.7 夜间自动化阶段（2026-12-07 00:00 起）

| # | 现象 | 根因 | 修法 |
|---|---|---|---|
| 27 | 整晚所有 texdump 钩子全哑，`index.txt` 不生成 | 清理时写了 `Remove-Item texdump.*`，把**开关文件 `texdump.enable` 也删了**；开关只在 `InitTexDir()`（进程启动）读一次 | 清理只删 `texdump` 目录和 `texdump.rec/snap`，别用通配符碰 `.enable` |
| 28 | `_snprintf(path, MAX_PATH, "%s\\texdump.enable", path)` 编译告警，行为未定义 | 输出缓冲和参数是同一个 `path` | 用独立 `mk[MAX_PATH]` 接结果，再判存在 |
| 29 | 日志每 2 分钟一条 `texdump: 400 files, 342 flat skipped`，误以为快照在死循环 | 这是 `WriteRaw` 里**每写满 50 张**打一次的累计计数，不是快照 | 看到这条不用管；真快照的日志是 `texdump: snapshot wrote N textures` |
| 30 | 启动器偶尔卡死：stub 与 Sakura3 两个进程都在、都无窗口、CPU≈0 | SafeDisc 偶发死锁（已知 flaky） | 全杀（`Sakura3*`,`~*`）→ 等 4 秒 → 重开。实测有 1 秒进游戏的，也有 160 秒的，都正常 |
| 31 | 以为「抓到一帧 = 一张拼贴画」 | 开场序列**混两种帧**：贴片拼的 CG 静画（39 quad）和单 quad 的视频帧（1 draw） | 判断依据看 `draws.txt` 的 DP 条数；视频帧不要拿来做拼贴验证 |
| 32 | `split.exe` 打印了 `batch 3: 640x480` 但目录里什么都没有 | 输出目录不存在，`fopen` 失败且没报错 | 先 `mkdir` 输出目录再跑 |
| 33 | `compose.exe` 报 `frames seen: 0` | 本作**不调用 `BeginScene`**（d3d8 允许），所以 `FRAME_BEGIN/END` 标记可能整段缺失 | 工具按「整文件当一帧」处理即可；不要依赖 FRAME 标记 |
| 34 | 4× 抓帧里出现「斜向拼贴鬼影」 | 抓到的是**转场瞬间**（wipe/dissolve 进行中），两张 CG 同时在屏 | 隔 5 秒再抓一张；正常帧干净 |
| 35 | 用 Seedream 图像编辑做「4 倍高清化」，结果 logo 位置/横幅比例全变了 | 生成式模型会**重构图**，不是超分 | 贴片替换必须用**保布局的 SR**：`waifu2x-ncnn-vulkan`（`-s 4 -m models-upconv_7_anime_style_art_rgb`）。已下载到 `C:\Users\QC\AppData\Local\Sakura3Build\waifu2x\`，MX450 上 640×480→2560×1920 约 14 秒 |
| 36 | HD 贴片做好了但游戏里没变化 | 运行期按 pointer 缓存了「查过了/没有」，改文件不会重载；`Reset` 才清缓存 | 换包必须重启游戏；缓存清在 `MyReset` |
| 37 | 想把 4× 贴片直接塞回 atlas（整张 1024×512→4096×2048） | 子矩形 UV 会错位 | 不要改 atlas，按 **quad 屏幕矩形** 切「每 quad 一张贴片」，UV 重映射到 0..1 |
| 38 | 「存档菜单破相，只占左上角 640×480，draws.txt 0 行」 | 该场景走 **`DrawIndexedPrimitive`**（索引绘制），三条 `DrawPrimitive*` 钩子全不命中 | 见 5.2e：钩 `SetIndices(85)/DrawIndexed(71)/DrawIndexedUP(73)`，把索引张成线性顶点再走 `Emit2D` |
| 39 | 索引钩上了，画面还是「只有一张 512×480 背景、UI 全无」，怀疑钩子写坏 | SW3 是**变化才重绘**：静止画面每帧只重画 1 个背景 quad；UI 只在状态变化的那一帧画一次。`draws.txt` 抓到 1 draw 是**正常**，不是破相 | 抓 UI 帧必须用 `texdump.hold=N`（见 6.2c），窗口内保留「绘制数最多的一帧」 |
| 40 | 按 Enter 后画面停在「512×480 蓝云」不动，误判死锁 | 那是 **OP 动画电影的第一帧**（蓝云天空）。本作 OP ≈ 2.5 分钟，期间 `emit ok` 只有 ~60/s（1 quad/帧），很像卡死 | 判据：看 `emit ok` 增速。电影在放时 >800/s；真卡死时恒 ≈60/s 且截图 hash 不变 |
| 41 | 部署 HD 包后 OP 电影**不再播放**（停在蓝云），不装包就正常 | `HdLookup` 会对视频纹理做 `HashTexture`（内部 `LockRect`），和视频解码线程抢锁；UV 每帧微抖 → 缓存键一直变 → 每帧都哈希 | 加 `HdRateOk()`：每纹理 400ms 内最多 4 次内容哈希，超了直接跳过（不写缓存）。另：`g_hdcN` 到 16384 后不再哈希 |
| 42 | `Start-Process` 启动后两个进程都在、都无窗口、`Sakura3.exe` CPU≈0 | SafeDisc 偶发死锁 | 判据：游戏进程 CPU 不涨 + 无窗口 → 杀光重开。`tools/game.ps1` 的 `Start-Game -MaxTry` 已内置；实测成功启动 1s~160s 都可能 |
| 43 | CopyFromScreen 截图拿不到画面内容 | OP 期间画面由**视频层**呈现，游戏窗口置顶会把视频层挡掉 | 抓帧用 backbuffer（`grab.once`）才可靠；截图仅用于「看个大概」 |
| 44 | 记录器「抓到的帧」永远是最早那一帧（1 draw） | 旧逻辑：arm 后第一个 `EndScene` 就提交 | 新增 `texdump.hold=N`：连续 N 帧只保留绘制数最多的那帧（`KeepBestFrame()` 把该帧字节搬到文件头） |

---

## 5. 已确认的技术事实（不用再查）

### 5.1 d3d8 vtable 索引（实测，`tools/vtidx.c` 可复现）

| 方法 | 索引 |
|---|---|
| Reset | 14 |
| Present | 15 |
| GetBackBuffer | 16 |
| CreateTexture | 20 |
| CreateImageSurface | 27 |
| CopyRects | 28 |
| BeginScene / EndScene | 34 / 35 |
| Clear | 36 |
| SetViewport / GetViewport | 40 / 41 |
| SetRenderState | 50 |
| GetTexture | 60 |
| **SetTexture** | **61** |
| DrawPrimitive | 70 |
| DrawIndexedPrimitive | 71 |
| DrawPrimitiveUP | 72 |
| GetVertexShader | 77 |
| SetStreamSource | 83 |

### 5.2 渲染管线实测

- 2D 顶点格式：FVF `0x1C4` = `XYZRHW|DIFFUSE|SPECULAR|TEX1`，stride **32**（16+4+4+8）
- 位置偏移 0，UV 偏移 24
- **2D 美术 = 64×64 贴片**（RGB565，`D3DPOOL_MANAGED`，pitch 128）
- UI 元件另有 256×256 / 512×512 `A4R4G4B4`
- 标题画面 = 177 张 64×64 贴片拼成
- 字库 `SKFONT1~4.CG` 是裸点阵，**逐帧现排，不走贴片路径**（所以帧重建里"请按任意键"缺席）

### 5.2b 4× 几何超采样（2026-12-07 夜，已实机跑通）

- `Sakura3.ini` 的 `[render] ss=4` → `SAKURA3_SS` → hook 把 `BackBufferWidth/Height` 改成 `g_bbW*ss`（640×480 → 2560×1920），窗口仍是 1280×960，Present 时 4× 下采样显示（等于 SSAA）。
- 2D 顶点在 `DrawPrimitive` / `DrawPrimitiveUP` 里按 `x*=ss, y*=ss` 重发；**记录绘制时用未缩放的原始顶点**，所以 `compose.exe` 仍按 640×480 重建，不受 ss 影响。
- `SetViewport` 需一起乘 4（钩子 `MySetViewport`），否则内容只画在左上角 1/4。
- 取整帧用 `GetBackBuffer(0) → CreateImageSurface → CopyRects → LockRect → BMP32`，输出 `grab\<tag>_<seq>_2560x1920.bmp`（19.6 MB）。开关文件 `grab.once` / `grab.live`。
- 实测：机器人大战镜头 4× 抓帧干净无接缝；**几何放大本身不增加细节**（贴片仍被双线性拉伸），真正的画质来自「4× 贴片替换」。

### 5.2c HD 贴片包（G2，2026-12-07 夜跑通）

**数据流**：`texdump`（draws.txt + *.raw）→ `compose.exe` 重建 640×480 → `waifu2x-ncnn-vulkan` 4× → `hdpack.exe` 按每个 quad 的屏幕矩形切 4× 贴片 → `hdpack\<key>.raw` → 运行期 `SetTexture` 时按内容哈希换图。

- **key = FNV1a(原始贴片字节) ^ FNV1a(UV 矩形量化)**，与指针无关、跨进程稳定，两个场景的同名贴片自动复用。
- 贴片文件格式：`uint32 w, uint32 h, BGRA 逐行`（`tools\rawhdr2bmp.exe` 可转 BMP 查看）。
- 带 alpha 的原贴片（fmt 21/25/26）会把**原始 alpha 平面按 4× 放大后写进替换贴片**，保证镂空边缘不糊。
- UV 处理：贴着满贴片的 quad 保持原 UV（含半像素偏移）；atlas 子矩形 quad（例如 `u∈[0,0.625]`）自动重映射到 `0..1`。
- **实测一致度：实机 2560×1920 截帧 vs 离线 waifu2x 结果，逐像素 mean diff = 0.00 / worst = 0。**
- **AI 超分只认 waifu2x**：Seedream/图像编辑类模型会**重新构图**（logo 位置、横幅比例都会变），做贴片替换必须用保布局的 SR。

### 5.2d 一键出包

```powershell
# 采一帧 -> 重建 -> waifu2x 4x -> 切贴片 -> 并入主包（-Deploy 直接铺到游戏目录）
powershell -NoProfile -File D:\Sakura3green-test\Sakura3Launcher\tools\hdbuild.ps1 -Name title -Deploy
# 产物：D:\Sakura3green-test\hdwork\<name>\frame.bmp / frame_x4.png / pack\
#       D:\Sakura3green-test\hdwork\hdpack\  （主包，只增不改）
```

### 5.2e 索引绘制路径（2026-12-07 夜，菜单/ADV 必需）

实测：SW3 的**菜单、存档界面、ADV 等场景全部走 `DrawIndexedPrimitive`**，只钩 `DrawPrimitive*` 会漏掉这些场景（表现为「内容只占左上 1/4、其余全黑」）。

| 方法 | vtable 索引 |
|---|---|
| `SetIndices` | 85 |
| `GetIndices` | 86 |
| `DrawIndexedPrimitive` | 71 |
| `DrawIndexedPrimitiveUP` | 73 |

实现要点（`hook.c`）：

1. `MySetIndices` 记录当前 IB 与 `BaseVertexIndex`。
2. `MyDrawIndexed`：`Lock` 索引缓冲区（`startIndex*2`，`ic*2` 字节）→ 按 `D3DFMT_INDEX16` 取索引 → `Lock` VB（偏移 `(base+minIndex)*stride`）→ `GatherIndexed()` 张成线性顶点数组 → `Emit2D()`（×4 + HD 替换）。
3. `MyDrawIndexedUP`：直接从调用者给的索引数组与顶点数组张成，走同一个 `Emit2D`。
4. `GatherIndexed()` 上限 4096 顶点，越界即放弃并回落原始调用（不崩、不改语义）。
5. 张成后 `nv` 一般是 6（TRIANGLELIST 两三角形）而不是 4，所以 **HD 查表（要求 nv==4）在索引路径上不生效**，需要后续补「按四边形合并」逻辑。

### 5.3 容器头

| 魔数 | 扩展名 | 含义 |
|---|---|---|
| `BPV1` | `.CCL` | 背景图集（32/32） |
| `GDIO` | `.GDO` | 模型包 |
| `GDIT` | `.GDT` | 贴图/模型包（33/33 已验） |
| `GRO1` | `.ESM` | 脚本包 |
| `AGR1` | `.DAT` | 事件 CG |
| `AKAO` | `.DAT` | 表情包 |
| `AFS\0` | `.AFS` | 音频归档 |
| `MOVDATA` | `.DAT` | 过场动画 |

### 5.4 进程链与已卸载项

- 进程链：`Sakura3.exe`(stub) → `~e5d141.tmp` → `Sakura3.exe`(真游戏) → `~e5d141.tmp`
- SafeDiscShim 已彻底卸载（安装目录、SDB、AppCompat 条目全清），当前整链**不依赖 Shim**

---

## 6. 工具与一键命令

### 6.1 构建

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File D:\Sakura3green-test\Sakura3Launcher\build.ps1
```

- mingw：`C:\Users\QC\AppData\Local\Sakura3Build\mingw32\mingw32\bin\i686-w64-mingw32-gcc.exe`
- MinHook：`C:\Users\QC\AppData\Local\Sakura3Build\minhook\minhook-master`
- 可用 `-MingwRoot` / `-MinHookRoot` 或 `SAKURA3_MINGW` / `SAKURA3_MINHOOK` 覆盖

### 6.2 抓纹理

```powershell
# 开：在游戏根目录建开关文件
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\texdump.enable -Force
# 抓一帧绘制：建 texdump.rec，下一帧自动抓一帧后删除
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\texdump.rec -Force
# 快照全部已创建纹理：建 texdump.snap
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\texdump.snap -Force
# 抓整帧后缓冲（当前分辨率，ss=4 时就是 2560×1920）：建 grab.once
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\grab.once -Force
```

> **清理时别用 `texdump.*` 通配符**——会把 `texdump.enable` 一起删掉，整个抓取系统就静默关闭了。

### 6.2b 4× 超采样开关

`Sakura3.ini`：

```ini
[render]
ss=4      ; 1=原生 640×480，4=2560×1920（渲染 4× 后下采样到窗口 = SSAA）
```

### 6.2c 抓「UI 全画」帧（hold 模式）

本作静止画面每帧只重画 1 个背景 quad，普通 arm 只能抓到这一帧。要抓「UI 只画一次」的那一帧，用 hold：

```powershell
'90' | Set-Content D:\Sakura3green-test\Sakura3green\texdump.hold -Encoding ASCII   # 连续 90 帧
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\texdump.enable -Force
New-Item -ItemType File -Path D:\Sakura3green-test\Sakura3green\texdump.rec -Force    # 触发
```

窗口结束时 `hook` 会把「绘制数最多的一帧」搬到 `draws.txt` 开头，日志打 `rec: hold done, best=N draws`。

### 6.2d 自动化脚本（`tools\*.ps1`）

| 脚本 | 用途 |
|---|---|
| `game.ps1` | 可 dot-source 的工具库：`Start-Game`/`Kill-Game`/`Wait-Title`/`Shot`/`Send-Key`/`Click-Center`/`Arm-Rec`/`Get-DrawStats`/`Reset-TexDump` |
| `observe.ps1` | 后台起游戏 + 定时截图，落 `dist\obs\*.log` |
| `phase2.ps1` | 启动 → 标题截图 → Enter → 定时采样（用于观察流程走向） |
| `movietest.ps1` | 反复重启直到判定「OP 电影在播」（`emit ok` 增速 > 200/s） |

判据速查：
- `emit ok` ≈ 60/s + 截图 hash 不变 → 静止界面或真卡死
- `emit ok` > 800/s → OP 电影/动画在播
- 截图 hash 每 15s 变一次但 `emit ok` 仍 ≈60/s → 画面有 1 quad 级变化（闪烁光标之类）

### 6.3 重建帧

```powershell
D:\Sakura3green-test\Sakura3Launcher\tools\compose.exe <texdump目录> <out.bmp>
# 只重建最后一次捕获的帧；输出 640×480 24bpp BMP

# 按 CreateTexture 批次拆成多张原图（输出目录要先建好！）
D:\Sakura3green-test\Sakura3Launcher\tools\split.exe <texdump目录> <输出目录>
# 输出 batch_%03d_%dx%d.bmp + manifest.txt
```

### 6.4 其它工具

| 工具 | 用途 |
|---|---|
| `tools\vtidx.c` | 编译即打印 d3d8 vtable 真实索引（**改任何钩子前先跑**） |
| `tools\raw2bmp.exe` | 裸像素 → BMP，参数 `in out w h pitch [fmt]`，fmt 23=RGB565 / 21|22=ARGB / 25=A1R5G5B5 / 26=A4R4G4B4 |
| `tools\ccl.exe` | BPV1 图集解析（`list` / `dump`），**注意：部分文件的记录表偏移与 MAP01 不同，输出会是乱码，别当解码器用** |
| `tools\vtables.c` | PE 跳转表扫描器 |

---

## 7. 代码地图

```
D:\Sakura3green-test\
├─ Sakura3green\                游戏本体（2575 文件 / 3.12 GB）
│  ├─ Sakura3.log               运行日志（[hh:mm:ss.mmm p<pid>]）
│  ├─ texdump\                  抓取输出（*.raw + index.txt + draws.txt）
│  ├─ texdump.enable            抓纹理开关
│  ├─ texdump.snap              全量快照标记（一次性）
│  └─ texdump.rec               抓一帧绘制标记（一次性）
├─ Sakura3Launcher\
│  ├─ src\hook.c                ~1200 行，全部钩子与抓取逻辑
│  ├─ tools\                    vtidx / raw2bmp / ccl / vtables / compose
│  ├─ dist\                     S3Hook.dll、Sakura3Launcher.exe、tex\（抓取样张）
│  └─ build.ps1
├─ SakuraWars3-Launcher\        开源仓库工作副本（无 .git）
├─ Phase0-可行性报告.md         含第八节：2D 渲染管线解剖与帧重建
└─ PROJECT_STATE.md             本文件
```

`src\hook.c` 关键函数：

- `InitTexDir()` — 定位 DLL 目录、建 `texdump`、检测开关
- `DumpTexture(self, tex)` — 单张纹理落盘（含 `D3DPOOL_DEFAULT` 的 `CreateImageSurface`+`CopyRects` 回退）
- `SnapshotAll(self)` — 全量快照
- `RecDrawUp()` / `MyDrawPrimitive()` / `MySetStreamSource()` — 绘制记录
- `MySetTexture()` / `MyCreateTexture()` — 纹理钩子 + 注册表
- `HookDeviceObject()` — 装钩总入口
- `MyReset()` / `ApplyWindowedParams()` — 窗口化

---

## 8. 产物清单

| 路径 | 说明 |
|---|---|
| `D:\Sakura3green-test\Sakura3Launcher\dist\tex\composed.png` | 标题画面 640×480 **逐像素复原**（贴片重建） |
| `…\dist\tex\title_4x_ai.png` | 同图 AI 4×（1773×1330，平台限制） |
| `…\dist\tex\compare_logo.png` | 最近邻 4× vs AI 4× 局部对比 |
| `…\dist\tex\tiles_sheet.png` | 36 张 64×64 贴片拼版（证明贴片化） |
| `…\dist\tex\s0.png` | 手持终端 "Les Chattes Noires" 256×256 A4R4G4B4（带 alpha 的干净资产样本） |
| `D:\Sakura3green-test\Phase0-可行性报告.md` | Phase 0 全量报告 + 第八节管线解剖 |
| `https://github.com/Litchi01421/SakuraWars3-Launcher` | 启动器开源仓库（GPL-3.0，v1.0.0） |

---

## 9. 未解决 / 待验证

1. **脚本 VM 未定位**：768 个跳转表里没确认哪个吃 `.ESM`；需要运行期断点（`ReadFile` → 解码缓冲 → 谁消费）
2. **`MDLI` 模型未解**：只识别容器与文件名表，未解顶点/骨骼/材质；未验证能否导 glTF
3. **`AGR1` / `AKAO` / `SKFONT*.CG` 未解**
4. **字库替换方案未定**：TTF 重排需要文本流 + 排版度量，依赖第 1 项
5. **4× 几何层未实现**：`Reset` 改 2560×1920 + 顶点 ×4 + viewport ×4，钩点已定，代码未写
6. **贴片接缝未验证**：边缘留 8px overlap 超分再裁，效果待测
7. **3D 场景在 4× 下的表现未知**（`XYZ` 顶点走 viewport，可能需要单独处理投影）
8. **版权范围**：改编权/重制权、声优表演权、音乐权、字库商用授权——**用户尚未确认**

---

## 10. 路线：B → A 的门禁与并行轨道

### 10.1 判据

- **B 的产物可以喂给 A**：资产、排布元数据、帧级 ground truth、字体/音频管线——这四样 A 全都要。
- **B 的代码不能升级成 A**：B 是原生钩子层，A 是 Unity 运行时，两套代码库。可复用的是**数据管线**，不是运行时。
- **B 不推进 A 的两块硬骨头**：脚本 VM、`MDLI` 模型。这两条必须**从第一天并行**，不能等 B 完工。

### 10.2 门禁

| Gate | 交付 | 通过标准 |
|---|---|---|
| G0 | 资产导出器（全图级） | 100 张原图导出，与实机逐像素一致 |
| G1 | HD 贴图包 v0 | 标题/存档/对话三界面 4×，无接缝、无错位 |
| G2 | B 发布（HD Mod v1） | 全流程可玩，崩溃率 0 |
| G3 | A 的垂直切片 | 一个场景在 Unity 里跑通：背景 + 角色 + 一句台词 + 一段语音 |

### 10.3 并行轨道（不等 B）

| 轨道 | 起点 | 产出 | 阻塞 A 的程度 |
|---|---|---|---|
| 脚本 VM | 现在 | `.ESM` → 结构化剧本（JSON） | **硬阻塞**，没有它 A 无法重跑剧情 |
| `MDLI` 模型 | G1 之后 | `.bc` → glTF + 骨骼动画 | **硬阻塞**，决定角色能否重制 |
| 字库/排版 | 与 VM 同步 | TTF + 排版度量表 | 中，只影响文字观感 |

### 10.4 成本

| 方案 | 总工期 | 说明 |
|---|---|---|
| 串行（B 全完再 A） | 22–33 个月 | B 4–7 + A 18–26，A 的资产阶段可省 3–4 个月 |
| **并行（推荐）** | **18–24 个月** | B 第 2–3 个月起就把资产管线交给 A，两条硬骨头同时开跑 |

---

## 11. 变更日志

| 日期 | 变更 |
|---|---|
| 2026-12-05 | L2 启动器完成；SafeDiscShim 卸载并 A/B 终验通过 |
| 2026-12-06 | GitHub 仓库 + v1.0.0 发布；Phase 0 四项探测出报告 |
| 2026-12-06 夜 | CCL 判定不可解；改运行期抓取；修 vtable 索引 62→61；修默认池 AddRef 导致的 DEVICELOST；跑通贴片抓取 + 帧重建，标题画面 1:1 复原 |
| 2026-12-07 | 建档（本文件）；确定 B→A 路线与并行轨道 |
| 2026-12-07 01:00+ | 索引绘制路径打通（5.2e）：菜单/存档/ADV 不再「只占左上 1/4」；`texdump.hold` 抓 UI 帧；判明「1 draw/帧」是正常静止帧而非破相；定位 OP 电影=512×480 纹理 quad，HD 包抢锁会让电影停住 → 加 `HdRateOk` 限流；新增 `tools\game.ps1` 等自动化脚本 |



| 2026-12-07 03:30+ | **电影停住问题不成立**：加 1:1 texel 门禁（quad≈纹理尺寸才替换）后，80 贴片包下 OP 电影正常播放（20/s）；此前「HD 包让电影停住」实际是「电影 quad 被替换」→ 门禁已修掉。**新问题**：门禁 + 6 顶点放行后标题画面 0 次替换（`hd swap` 一条都没有），已加 `probe:` 探针日志（tex 尺寸 / quad 尺寸 / 算出的 key / hit）定位 key 为何不命中 |
| 2026-12-07 03:30+ | 踩坑 45：PowerShell `$t.Replace(@'...'@)` 在本文件上是**静默无操作**（here-string 是 LF、hook.c 是 CRLF），改完编译「成功」但二进制里没有新字符串。判据：编译后 `[Text.Encoding]::ASCII.GetString(bytes).Contains('新字符串')` 为 False。改代码一律用行数组插入或 Edit 工具，改完必须验二进制 |
| 2026-12-07 03:30+ | 踩坑 46：Emit2D 的 HD 门禁必须放在 `g_ss` 缩放**之前**用逻辑坐标判断（quad≈纹理像素）；若放在缩放后，ss=4 时所有 quad 都是 4× 纹理尺寸，会全被拒 |

| 2026-12-07 04:00+ | **纹理级 HD 包实机跑通（关键突破）**：`hd swap` 80 条、标题画面逐 tile 命中、OP 电影照常播放（40/s）。定死三个真凶：①`HdRateOk` 的 256 槽表**满后直接拒绝**→启动时上千张贴图把表占满、真正的标题贴图全被永久拉黑（改成 `(tex>>4)&255` 哈希槽、命不中就回收）；②`HashTexture` 把 `D3DFMT_A8R8G8B8` 一律排除（本作贴图正是该格式）→ 改成「只排除自己创建的 HD 贴图」（`g_hdOwned` 注册表）；③`TexWH` 缓存 64 项满后不再写入（改环形）。另：`Logf` 用 `wvsprintfA`，**不支持 %f**，浮点参数会让后续参数整体错位（日志出现 `fxf`、`hit=1078984704` 这类怪值就是这个原因） |
| 2026-12-07 04:00+ | `texpack.ps1` 修 bug：只认 `t<id>_WxH_f<fmt>.raw`，不认快照的 `s<id>_...`（导致 made=0）；改为同时匹配 `[ts]` 前缀。实测 138 张贴图 34s 出包（Lanczos 通路） |
| 2026-12-07 04:00+ | 判据补充：**电影在播 vs 停住**看 `stats: emit ok` 的增速（20~40/s=电影、~4800/s=标题 UI 满速重绘、60/s=1 quad 静止帧）；HD 包是否生效看 `hd swap:` 行 |

## 5.2f 运行时 HD 贴片注入（纹理级 key，最终架构）

**为什么不再逐帧抓图切贴片**：逐帧包只能服务被截过的那一帧，换个场景/分辨率就失效，且要人工参与。改成「纹理级」后，一个 pack 文件服务该纹理在任何场景、任何时刻的全贴片使用。

**key 定义（整条链路只有这一处真相）**

```
h   = FNV1a(raw 字节, pitch * height)         // 原始锁定内存，含 pitch padding
q   = round(u0,v0,u1,v1 * 4096) → 4×int32 → 16 字节
key = FNV1a(q, 16) ^ (h * 16777619) & 0x7fffffff
文件名: hdpack\<key 8 位小写 hex>.raw
文件体: uint32 w, uint32 h, 然后 h 行 × w×4 字节 BGRA（4× 尺寸，保留 alpha）
```

**近全幅 UV 归一化**：`u0<0.02 && v0<0.02 && u1>0.98 && v1>0.98` → 强制成 (0,0,1,1) 再算 q。本作贴图 UV 是 `0.003,0.003 - 1.003,1.003`（半像素外扩防边缘渗色），不归一化会让同一个整贴片在不同调用点算出不同 key。

**门禁（缺一不可，都是踩出来的）**
1. `nv==4`（DrawPrimitiveUP 四边形）**或** `pt==TRIANGLELIST && pc==2 && nv==6`（索引路径张成的两三角形）——早期只放 nv==4，导致菜单/存档/ADV 全部不替换。
2. 1:1 texel:pixel：`|quad - tex| <= 1px`，在 `g_ss` 缩放**之前**用逻辑坐标判断。这条挡掉电影帧（512×480 纹理画 2048×1920）和所有拉伸 quad——**它就是「HD 包让 OP 电影停住」的真凶**。
3. `HashTexture` 只排除自己创建的 HD 贴图（`g_hdOwned` 注册表），**不能**按 `D3DFMT_A8R8G8B8` 排除（本作贴图正是该格式，早期排除导致所有 key 变成同一个常量）。
4. `HdRateOk` 每纹理 400ms 最多 4 次内容哈希；槽表用 `(tex>>4)&255` 哈希槽，**命不中就回收**。早期「表满即拒绝」会让启动时上千张贴图占满 256 槽，真正的贴图全被永久拉黑。
5. VRAM 预算 LRU（`SAKURA3_HDBUDGET`，默认 384MB）：超预算就释放最久未用的 HD 贴图，`tried=0` 以便下次重载。

**出包流程（全自动）**
```
collect.ps1      驱动游戏、每 45s 打一次 texdump.snap、静态画面超 6s 就抓一张 4K backbuffer
   → dumps\run_*\（每轮 kill 后归档，避免 id 撞名）
hdbuild_loop.ps1 每 12min 扫全部 dump，取缺失的 key 用 waifu2x 出图 → hdpack_tex\ → 并包 → hdreload
```
`texpack.ps1` 参数：`-Texdumps <dir[]>` `-Limit` `-SkipAI`（Lanczos）`-Deploy`；按面积从大到小处理，已存在的 key 直接跳过，可反复跑。

**实测数字（2026-12-07 04:00）**
- 标题画面：`hd swap` 80 条，全部 64×64 1:1 命中；OP 电影同时正常播放
- 138 张贴图 AI 出包 248s（约 1.8s/张）；1637 张候选待出包
- 4× 后缓冲 2560×1920；grab.once 出 19.6MB BMP

**已知残留问题**
- 启动 splash（OVERWORKS logo，约 1s 的淡入）上能看到逐 tile 的亮度接缝：淡入可能是**逐帧换贴图**实现的，同一张纹理在不同淡入步的 key 不同，命中到别的步的贴图。属瞬态画面，暂不处理；若以后要治，判据是「该纹理连续两帧内容哈希一致才替换」。
- 电影帧不做 HD（视频纹理每帧变，不可缓存），只吃 4× 几何。

---

## 6. 夜间全自动段（2026-12-07 05:00–06:20）：输入注入打通 + 「假死」真凶定位

### 6.1 【已解决】DirectInput 注入器可用（本轮最大解锁）

**问题**：`keybd_event` / `mouse_event` / `PostMessage(WM_KEYDOWN)` 全部进不了游戏；窗口已是前台、GetForegroundWindow/GetActiveWindow/GetFocus 三项都为 1，游戏内仍无任何反应，连 Alt+F4 都不生效。

**做法**（`hook.c` 内，全部在进程内，绕开 UIPI）：
- `DirectInput8Create` 自己取 `IDirectInputDevice8A`，`MH_CreateHook` 挂 **vt[9] GetDeviceState**（键盘 cbData=256，鼠标 cb=20/24）与 **vt[10] GetDeviceData**（缓冲事件流）。
- 计划文件 `<game>\drive.txt`：`key=1C hold=150 gap=18000` / `loop=1` / `#` 注释。`DriveTick()` 由 GetDeviceState 驱动，按键按下时同时：写 `kb[scancode] |= 0x80`、往事件环 `g_ev[]` 推 `{offset,0x80}`，松开时推 `{offset,0x00}`；`MyGetDevData` 把事件环灌回 `DIDEVICEOBJECTDATA` 数组。
- 另外挂了 `user32!GetKeyboardState` / `GetAsyncKeyState`（按住期间把 `VK_RETURN` 置 0x80 / 返回 0x8001），以及进程内 `PostMessageA(g_hwnd, WM_KEYDOWN/UP)`，四路同时开火。

**踩坑**：`IID_IDirectInput8A` 的 Data4 是 `AA 99 5D 64 ED 36 97 00`（不是从别处抄的 `99 5D ... 35`），写错就 `DirectInput8Create` 返回失败；MinGW 下 `IID_*` / `GUID_SysKeyboard` 是 uuid 库的 extern 符号，直接引用会 `ld` 失败——**本地手写 GUID 结构体**，不引 uuid 库。
**热切换**：`drive.reload` 文件存在 → 重新读 `drive.txt`（不必重启游戏）。

### 6.2 【已解决】「游戏假死、画面冻结、键鼠全不动」的真凶：2D emit 路径被 texdump 开关绑死

**现象**：`texdump.enable` 一删，游戏启动后只画 1~3 帧就再也不画（`stats: emit ok=0` 永久），画面停在最后一帧（标题/首帧云层），任何输入无效；`texdump.enable` 存在则一切正常。
**根因**：`HookDeviceObject` 里 `SetTexture` / `CreateTexture` / `EndScene` / `DrawPrimitiveUP` / `DrawPrimitive` / `SetStreamSource` 这些钩子**只在 `g_texEnabled` 为真时安装**。于是关了 texdump 后，2D 层不再被重新 emit；而 `ss>1` 时 `SetViewport` 钩子已把视口放大 4 倍 → 引擎自己画的 640×480 2D 只落在 2560×1920 左上角（就是那张 320×213 的「小窗视频帧」），主循环还因为呈现路径异常而卡住，看起来像死机。
**修复**：安装条件改成
- `SetTexture` / `CreateTexture`：`g_texEnabled || g_hdOn`
- `EndScene` / `DrawPrimitiveUP` / `DrawPrimitive` / `SetStreamSource`：`g_texEnabled || g_hdOn || g_ss > 1`

**验证**：`texdump.enable` 删除、`hdpack` 存在、`ss=4` → 启动 4s `emit=23060`，20s `emit=47977`，标题→OP 正常推进。

> 教训：`emit ok=0` + 画面冻结 + 输入无效 三者同时出现时，**先怀疑自己的钩子把绘制路径吃掉了**，别去猜游戏卡死；本期在这上面浪费了大量时间（先怀疑 DirectShow、SafeDisc、GPU TDR、UIPI、焦点，全部排除）。

### 6.3 新增诊断工具：进程内线程采样器（`sp:` 日志）

`hook.c` 里 `SpThread` 每秒一次枚举本进程所有线程，`SuspendThread + GetThreadContext` 取 EIP，用**预先缓存的模块表**映射成 `模块+偏移`，输出
`sp: frame=0 mods=80 | tid:ntdll.dll+7a1cc | tid:Sakura3.exe+2712f8 | ...`
用途：游戏卡住时直接看哪个线程在跑什么代码。

**踩坑两条**：
1. 挂 `OpenThread(GetCurrentThreadId())` 拿到的是**注入线程**（远程线程），不是主线程；要用 `DuplicateHandle(GetProcessHandle, GetCurrentThread(), ...)` 在 **Present 线程**里取句柄。
2. 不能在线程被挂起期间调 `CreateToolhelp32Snapshot`（会跟 loader lock 死锁，采样器直接静默卡住）；必须先把模块表缓存好再逐个挂起取 EIP。

### 6.4 当前可用配方（别再乱动）

```
Sakura3.ini : windowed=1 monitor=1 scale=0 ss=4
游戏目录     : hdpack\ 必须在（否则 g_hdOn=0，HD 路径与贴图钩子都不装）
               texdump.enable 现在可删（已修）
               drive.txt 存在则自动按键，drive.reload 触发热重载
```

**启动后判活**：`Get-EmitCount`（解析 `stats: emit ok=N`）。标题满速重绘 ≈ 2000~5000/s；电影 ≈ 48~60/s（1 draw/frame）；**0 = 假死**。
**截屏判据**：窗口截图**能**拿到 2D/backbuffer 内容（含电影 quad），但必须在窗口真正前台时抓，否则拿到的是被遮挡前的旧帧（多次误判都是这个原因）。

---

## 7. 夜间全自动续跑（2026-12-07 06:15 起）：热重载驱动器 + 安全按键策略

### 7.1 热重载打通（`drive.reload` 复活）

上一段把 `DriveTick` 里的 reload 代码删掉后 `drive.reload` 失效。本段改为在 **`MyPresent` 每帧调用 `DriveHotReload()`**（300ms 节流）：

- `DriveLoad()` 开头补 `g_driveN=0; g_driveIdx=0; g_driveLoop=0; g_drivePhase=0;`（原来只会追加，重载会叠加）。
- `DriveHotReload()`：探测 `<game>\drive.reload` → 删文件 → `DriveLoad()` → 日志 `drive: hot reload done steps=N`。
- **顺带把 `PostMessageA(WM_KEYDOWN/UP)` 全部注释掉**：它对游戏无效（游戏只用 DirectInput），但会在意外时机塞入一个 VK_RETURN，怀疑是"Attention/警告框"出现的原因之一。DInput 路径才是权威。
- 采样器改为默认关闭（`g_spLeft=0`），只有存在 `<game>\sp.on` 时才重新武装 30 次（避免日志被 `sp:` 行淹没到 8MB）。

**效果**：换按键计划从"重启游戏 4 分钟"变成"写文件 1 秒"，这是后续所有自动化的基础。

新增工具 `tools\drv.ps1`（`-Plan/-Shot/-Wait/-Boot/-Kill/-Emit`）、`tools\walk.ps1`（智能行走器）。

### 7.2 游戏流程真相：吸引模式循环，不是卡死

一次 200s 的干净观察（`captures\flow2\g01..g20` + `h01..h12`，接触表 `captures\flow2_sheet.png`）：

| 时刻 | 画面 |
|---|---|
| 10s | 序章 ADV：少女在市场摊位前，带对白 |
| 20–100s | **标题画面「请按任意键」**（满速重绘 ≈4800 draws/s） |
| 110s | 巴黎街景（3D 背景） |
| 120s | 绿色 LOGO 转场 |
| 130–200s | **OP 电影整段播放**（人物特写、字幕） |
| 200s+ | 回到标题画面（吸引模式循环） |

结论：**游戏本身完全正常**，之前所谓"卡死"是自己钩子的问题；而"内容只占左上角/右侧黑"是**电影层**（512×480 放大到 1024×960）的正常表现，不是几何错误——标题画面在 `h07` 里是**满幅、居中、正确的 4× 超采样**。

### 7.3 关键风险：电影播放期间注入按键会导致假死

证据链：
- 上一段"Attention / 警告"空白模态框出现前，正好在 OP 电影期间塞了 Down/Down/Up。
- 本段用 `drive.reload` 在电影播放中（采样器看到线程停在 `quartz.dll+4b76d`，即 DirectShow）送进按键 → 日志在 06:20:20 之后完全停止，进程还在、窗口还在 = 假死。

**规则（已写入 walk.ps1）：绝不按 emit 速率盲按。**

| emit 速率（次/秒） | 判定 | 动作 |
|---|---|---|
| ≥ 350 | 静态 2D 画面（标题/菜单/ADV） | 可以按键推进 |
| 120–350 | 过渡 | 不按 |
| < 120 | 电影 / 模态框 / 假死 | 不按，只观察 |

这条策略把"盲按导致假死"变成"只在安全窗口按键"。

### 7.4 三个关键修正（都影响后续自动化）

**① `texdump.enable` 改为运行期可切**
原来只在 `HookDeviceObject` 时读一次。现改为 `MyPresent` 每 30 帧重读 `g_texEnFile`，所以可以在静态画面时才武装 1.5s、抓完就撤。**原因**：开着 texdump 时电影/大幅面贴图每帧都被内容哈希，绘制速率从 ~2000/s 掉到 ~34/s，表现为"画面不动"（很像是又一次假死，实际是哈希把帧率吃干）。

**② `drive.reload` 的文件 I/O 从渲染线程挪到独立线程**
在 Present 里直接 `fopen/DeleteFileA` 在 SafeDisc 壳进程中有死锁风险（上一段那次 06:20:20 的完全静止就发生在热重载的瞬间）。现在 `DriveReloadThread` 每 500ms 轮询 `drive.reload`，解析完置 `g_driveReady`；`DriveTick` 用 `g_driveReady` 门控，渲染线程完全不碰文件。

**③ emit 不是"存活判据"，只是"2D 绘制判据"**
电影、模态框、等待输入的静帧都 **不产生 emit**（实测：OP 播放 200s 期间 `emit ok` 一直是 25325 不动，但 `act: fg=1` 与 30fps 的 Present 一直在跑）。判断"是否卡死/是否在等输入"必须用**窗口截图差分**：
`captures` 每 1.5s 抓 96×72 缩略图，算平均绝对差；`diff<1.2` 连续 3 次（≈4s）即判定"静帧等待输入"，此时才按键。
（踩坑：`CopyFromScreen` 不支持缩放，`size` 参数是"拷贝多大"，不是"缩放到多大"。第一版直接把 (ww,hh) 传给 96×72 的位图，永远只拷左上角 → diff 恒为 0，白按了几十次。）

**④ 反向验证：删掉 `hdpack` 目录 → 游戏卡在蓝云不动**
`captures\nohd\n01..n18`（180s，接触表 `nohd_sheet.png`）全部是同一张 1024 宽的蓝云，游戏完全不走流程。所以 `hdpack\` 存在是**硬前提**（`g_hdOn=0` 时 HD 与贴图钩子都不装，2D 层不再 emit，引擎自己的 640×480 落在 2560×1920 左上角）。这条与 6.2 的结论一致，现在有第二个方向的实证。

**⑤ 多键位注入 + 鼠标点击**
`DriveStep` 现在支持任意 scancode，`g_pulseVk` 由 `MapVirtualKeyA(scancode, MAPVK_VSC_TO_VK)` 得到，`GetKeyboardState` / `GetAsyncKeyState` 按这个 VK 应答（原来写死 VK_RETURN，所以只有 Enter 有效）。`key=100` 是特殊值 = **鼠标左键**，置 `g_btnPulse`，在 `GetDeviceState` 的 DIMOUSESTATE `[12]` 上按。

---

## 8. 夜间段（07:00–08:00）：子代理成果回收 + 交付物 + 输入通路现状

### 8.1 T4 / T5 / T6 三个子代理的结论（已回收，原文见 `work\T4|T5|T6\REPORT.md`）

**T5（影片）—— 完全打通判定层**
- `MOVDATA` 下 **93 个 .dat 全是裸 MPEG-1 Program Stream**：mpeg1video 640×480 yuv420p + MP2 音轨，合计 **44:30.82 / 80,120 帧**，SAR 200:219（即 640×360 有效画面 + 自带黑边）。
- `ADVDATA` 里的 CINEMA / EYECATCH / WIPE / APPEND **不是 MPEG**，是另外的容器。
- 产物：`work\T5\frames\`（样张）、`work\T5\out\OP1_seq\`（61 帧序列）、`work\T5\out\demo\OP1_x4.png`（3840×2160 朴素 4× 基线）、REPORT 含 4K 重建算力估算。
- **影响**：影片侧不需要逆向，标准解码器就能读；4K 化的瓶颈不在解码，在"重建后怎么播"（MPEG-1 装不下 4K，需要另定播放方案或只做外挂 4K 版）。

**T4（BPV1 静态美术）**
- LZSS **极性修正**（bit=1 字面量、bit=0 匹配）后，所有 BPV1 图像块都能精确解压到声明长度（BALLOON 6 块各 16504、PP01 107176、PP04 92672、meswin 164128+192）。
- 纹理对象构造器在 `0x4A70F0`（只设 vtable `0x1ED99C0` + 调 `0x4A6FB0` 做 ABL1 初始化），真正的 D3D 上传在运行期 vtable 方法里 → **静态解不出最终的 GPU 纹理，必须运行期抓**（这条解释了为什么我们一直走运行期 dump 是对的）。
- 瓦片头字段确定：`+0x00 像素偏移 / +0x04 格式标志 / +0x10 宽 / +0x14 高`；meswin 5 个瓦片偏移 0x120/0x8120/0x10120/0x18120/0x20120，末瓦片 +0x8000 正好到 EOF。
- **未解**：按 128×128 行优先渲染仍有横向条纹，64–512 宽度扫描都找不到低梯度行宽 → 疑 swizzled / 块序 / 或根本是 3D 模型 UV 图集。

**T6（文本与字库）**
- 合并出 **5038 条 ESM 台词（318 条唯一）**，术语表 270 条（"北大路花火"命中 24 次）。
- `SKFONT*.CG` = **8bpp 行优先位图**，3039 字形/文件，三档字号 13×26 / 12×24 / 11×22；首 128 槽是符号/ASCII/假名，128–255 是斜体变体；已产出 `font_mapping_skfont*.csv`（TTF 相关性映射）。

### 8.2 输入注入的真实状态（重要，别再重复试）

| 通路 | 状态 |
|---|---|
| `IDirectInputDevice8::GetDeviceState` 写 `kb[scancode]` | 钩子确实被调用（日志有 `drive: step N`），**但游戏逻辑不响应** |
| `GetDeviceData` 事件环灌回 | 已实现，无可见效果 |
| `user32!GetKeyboardState` / `GetAsyncKeyState`（按 scancode 映射 VK） | 已实现，无可见效果 |
| 进程内 `PostMessage(WM_KEYDOWN/UP)` | **已关闭**（无效且疑似污染） |
| 进程外 `keybd_event` / `mouse_event` | 无效 |
| 进程外 `SendInput` 鼠标（`SetCursorPos` + `mouse_event` 左键） | **有可见反应**（点击后画面从 OP 电影切走） |
| 进程内 `key=200`（SetCursorPos 到窗口中心 + DIMOUSESTATE 左键） | 已实现，未单独验证 |

**结论**：键盘通路在这个进程里是死的（DInput 缓冲区写进去了但游戏不采信），鼠标从**进程外 SendInput** 是活的。下一段应该把驱动方式改成"外部 SendInput 点击 + 少量键盘"，而不是继续在 DInput 上打转。

排查过程中产生的**误导**（记录下来避免重犯）：
- 标题画面有**飘落樱花花瓣**，"整屏静止"永远检测不到 → 用整屏差分当"等待输入"判据会一直不触发。要么只比中央区域，要么改成定时按键。
- `emit ok` 在电影/模态框/等待输入时**都不增长**，不能当存活判据（`act: fg=1` 每 200 帧一行才是存活证据）。

### 8.3 本段新增/修改的代码

| 文件 | 变更 |
|---|---|
| `src\hook.c` | `DriveReloadThread`（独立线程轮询 `drive.reload`，渲染线程不碰文件）；`g_driveReady` 门控；`g_texEnFile` + 每 30 帧重读 `texdump.enable`（运行期可切）；`g_pulseVk`（scancode→VK，GetKeyboardState/GetAsyncKeyState 按真 VK 应答）；`key=0x100` 鼠标左键、`key=0x200` 移到窗口中心+左键；`DriveClickCenter()`；采样器默认关（`sp.on` 才武装） |
| `src\launcher.c` | 启动时**自动确保 `<game>\hdpack` 目录存在**（缺目录会 g_hdOn=0 → 2D 层不 emit → 游戏停在蓝云，这是最容易踩的坑） |
| `tools\drv.ps1` | 单次操作入口：`-Plan/-Shot/-Wait/-Boot/-Kill/-Emit` |
| `tools\walk.ps1` | 按 emit 速率驱动的行走器（已被证明判据错误，留作参考） |
| `tools\walk2.ps1` | 截图差分驱动的行走器（含 CopyFromScreen 缩放陷阱的正确写法） |
| `tools\farm.ps1` | 序章/ADV 连续推进 + 定时抓纹理 |
| `tools\ticker.ps1` | 纯定时按键 + 定时 snap |
| `tools\probe2.ps1` | 输入有效性探针（按键前后截图 + 差分） |

### 8.4 本段交付物

- `deliverable\4K-成果预览.html` —— 自包含单文件（图片 base64 内嵌，761KB），含：无 HD / 有 HD 的标题局部对比、影片 4× AI 与双三次对比、实机 2560×1920 标题整帧、游戏整周期接触表、验证口径表、以及**明确的边界说明**（HD 包只覆盖标题 177 张 tile；影片只做到样帧级）。
- `deliverable\op2_compare.png` —— 影片 4× 重建对比（上 AI / 下双三次，1:1 像素）。
- `deliverable\op2_ai4x.png` / `op2_bic4x.png` —— 2560×1920 全帧。

### 8.5 收尾实测：进程外 SendInput 点击之后

对 pid 11816 用 `SetCursorPos(窗口中心)` + `mouse_event(左键按下/抬起)`：画面从 OP 电影（烟雾大厅）**立即切走**，说明鼠标事件确实进了游戏。但随后停在"蓝云"画面，`stats: emit ok` 以 **每帧 +1** 的速度稳定增长（231,982 → 一直在涨）、`fail=0`、`idxEnv` 每帧 +1 —— 即"**一个全屏四边形被反复重画**"，是典型的影片帧停滞 / 单 quad 过渡画面。

两条可用推论：
1. 鼠标外部注入是**目前唯一被证实有效的输入通路**，下一段应基于它做驱动（截图→点坐标→截图），而不是继续折腾 DInput。
2. `fail=0` 说明 emit 路径本身没报错，蓝云不是"绘制失败"，是**游戏逻辑停在那个状态**（影片没推进 / 等一个我们给不出的输入）。

### 8.6 收尾状态（08:05）

- 游戏进程已全部结束；`drive.txt` / `drive.reload` / `texdump.enable` / `sp.on` 已从游戏目录清掉，恢复"双击启动器就能玩"的干净状态。
- 已部署：`Sakura3Launcher.exe` 28,672B、`S3Hook.dll` 81,408B、`hdpack\` 179 个 tile。
- 仓库 `Litchi01421/SakuraWars3-Launcher` 已更新：`src/hook.c`、`src/launcher.c`、`dist/S3Hook.dll`、`dist/Sakura3Launcher.exe`、`tools/{drv,ticker,walk2,farm}.ps1`。

---

## 9. 20:20–21:05 段：影片 4K 流水线 + 输入通路再解剖（工具链 v1.3）

### 9.1 `film4k_batch.ps1` 跑通（含一个致命小 bug）

- 首跑三个 OP 全部 `decode failed`，根因不是解码：脚本只建了 `film4k_work\`，没建 `film4k_work\sd` / `x4`，ffmpeg 报 `Could not open file ...\g00001.png / No such file or directory`，被外层判成解码失败。已在 `New-Item` 里补上两个子目录。
- 吞吐实测：MX450 上 waifu2x `-s 4 -n 1 -m upconv_7_anime_style_art_rgb`，640×480 → 2560×1920 **≈ 0.58 s/帧**（此前按 1.3 s/帧估算，偏保守一倍）。OP1 共 3153 帧 ≈ **31 分钟**；93 个片子 80,120 帧 ≈ **13 小时**，OP 三段 ≈ 1.6 小时。
- 输出：`deliverable\film4k_out\<name>_4k.mp4`，2560×1920 / 30fps / libx264 crf18 / AAC 192k；支持 `deliverable\STOP` 中断、已存在则跳过、日志 `dist\obs\film4k_batch.log`。

### 9.2 出片口径：**不做 SAR 校正**（已定，不再讨论）

53 个片子标称 SAR=200:219（DAR 800:657≈1.218）。但游戏内是把影片贴到 **4:3 的 quad** 上播放的 —— 也就是说**游戏本身就忽略了 SAR 强行拉成 4:3**。要还原"玩家当年屏幕上看到的画面"，4K 输出必须同样忽略 SAR，统一 640×480 → 2560×1920。做 `iw*sar` 校正反而会得到一张和原作观感不同的图。

### 9.3 输入通路：三个新事实（都很关键）

1. **`drive.txt` 在启动时从来没生效过**：`drv.ps1` 的 `-Boot` / `-Plan` 在发送计划后**立刻 `Remove-Item` 掉 `drive.txt` 和 `drive.reload`**。所以此前所有"先写计划再 boot"的测试全是空跑，`DriveLoad()` 打开文件失败→静默 return→一条日志都不打。**正确姿势：先 boot，再写 `drive.txt`，再创建 `drive.reload`**，看到日志 `drive: N steps loaded` 才算武装。
2. **`drive.txt` 是一行一步**，形如 `key=1C hold=3000 gap=200`。把 `hold=` 单独写成一行会被解析成 `key=-1` 的空步（日志里就是 `drive: step 0 key=ffffffff`），空步不会按任何键。
3. **计划原先进度只由 `GetDeviceState` 探针推动**：标题/影片阶段游戏一次都不轮询 DInput → `DriveTick` 永不推进 → `g_pulseVk` 永不武装 → 三条注入通路全部"看着装好了实际没电"。已新增 **`DriveThread`（16ms 独立时钟）** 驱动同一状态机，`GetKeyboardState` / `GetAsyncKeyState` / DInput 三条路在同一时刻都能看到脉冲。日志已能稳定打出 `drive: step N`。

### 9.4 输入仍然无效 —— 已定位到"游戏不读"

在同一会话里逐项排除：

| 手段 | 结果 |
|---|---|
| hook 内 DInput 键盘字节注入（hold 500ms / 3000ms 长按，ticker 驱动） | 标题、OP 电影均无反应 |
| `SendInput` 真键盘事件 + `SetForegroundWindow`（已确认 `GetForegroundWindow()==hwnd`，`match=True`） | 无反应 |
| 进程外 `SendInput` 鼠标（左键 / 右键 / 双击 / 中心点） | 无反应（此前观察到的"画面切走"是影片自然推进） |
| 窗口化 (`windowed=1`) / 全屏 (`windowed=0`) 两种模式 | 均无反应 |
| A + W 双 vtable 钩（新增 `IDirectInput8W` 的 vt[9]/vt[10]） | 日志里 `poll: kbd` **一次都没出现** |

结论：**标题「请按任意键」和影片阶段，游戏根本不调用 DInput 的 `GetDeviceState`/`GetDeviceData`**，也不采信 `GetKeyboardState`/`GetAsyncKeyState` 的覆盖值、不采信窗口消息。而 ADV/游戏内阶段是会读的（06:12、06:35 那几条 `drive: step` 就是那时打出来的）。也就是说：**我们现在缺的不是"注入技术"，是"游戏内状态"**。吸引模式是个自循环，任何输入都进不去。

### 9.5 另一个反复咬人的坑：残留 SafeDisc stub 进程

- `Copy-Item S3Hook.dll` 报"文件被占用"、`drv.ps1 -Boot` 报 `bad window` / `no game`、启动后没有 D3D 钩 —— 全是 `%TEMP%\~e5d141.tmp`（SafeDisc stub，进程名就叫 `~e5d141.tmp`）残留造成的：它持有 `S3Hook.dll` 且会让新的启动链卡死。
- 统一清理：`Get-Process | ? { $_.ProcessName -like '*Sakura*' -or $_.ProcessName -like '~*' } | Stop-Process -Force`，之后再部署/启动。
- 部署后必须**重新 boot** 才生效（dll 已被进程映射）。

### 9.6 新工具

- `tools\sendkey.ps1` —— 真 `SendInput` 键盘（`KEYBDINPUT`，非 `keybd_event`），带 `AttachThreadInput` 强抢前台 + `match=` 自检；支持 ENTER/SPACE/ESC/Z/X/UP/DOWN/LEFT/RIGHT 或任意 `VK` 十六进制。
- `tools\film4k_batch.ps1` —— 影片批量 4K（见 9.1）。
- `tools\clk.ps1` —— 客户区比例坐标点击（`-X/-Y` 0..1）。

### 9.7 下一步（按确定性排序）

1. **影片全量 4K**（确定有产出）：先 OP1/OP2/OP3，再 H 事件过场 55 段；后台跑，`PROJECT_STATE.md` 按小时更新进度。
2. **存档冷启动**（唯一可能绕开"进不去"的路）：`SAVEDATA\SAKURA3A.A01..A07` 是 3,584B 的原始存档；把某一槽复制成"最近的槽 + 改时间戳"，启动后如果游戏自动读档就会直接落到 SLG/ADV 场景 —— 而那个状态是会读 DInput 的，届时 ticker 注入立刻可用。
3. **A 路线（引擎重建）**：`compose.c` 已能从 draws 重建整帧，配合 4× 贴片可直接出"离线 4K 场景重制图"，不依赖游戏在跑。

---

## 10. 21:00–21:50 收尾：输入通路的**真正**根因 + OP1 4K 出片

### 10.1 对第 9 节的重要更正（这才是根因）

9.3 只写到"计划由 `GetDeviceState` 探针推进"这一层，不够。真正让**全部注入手段同时失效**的是 `DriveInstall()` 开头这一行：

```c
DriveLoad();
CreateThread(... DriveReloadThread ...);
if (!g_driveArmed) return;        /* ← 没有 drive.txt 就直接返回 */
```

`drv.ps1 -Boot` 每次启动都会把 `drive.txt` 删掉，所以每次 boot 时 `g_driveArmed==0` → **整个函数在这里 return，user32 的 `GetKeyboardState`/`GetAsyncKeyState` 钩子、DInput 的 A/W vtable 钩子一个都没装**。之后无论用热重载塞多好的计划，都只是往一个没人读的缓冲区里写字节。

改成「钩子无条件安装 + `static int once` 单次守卫 + 计划随时热重载」后，日志立刻出现：

```
drive: kbd GetDeviceState hooked vt=6bd0de80
drive: user32 key state hooks installed
poll: kbd #1 ... poll: kbd #1800
drive: step 0 key=1c hold=1500
```

实测行为：标题「请按任意键」→ Enter → 画面立即切换（1.88 MB 标题帧 → 346 KB 的影片/菜单态）；Esc → 回到暗色 logo 重启。**输入通路确认打通。**

### 10.2 顺带修正的三处

1. `drive.txt` 是**一行一步**：`key=1C hold=1500 gap=100`。`hold=`/`gap=` 单独成行会被解析成 `key=-1` 的空步（日志 `drive: step 0 key=ffffffff`）。
2. 新增 `DriveThread`：16 ms 独立时钟驱动同一状态机 —— 标题/影片阶段游戏不调用 `GetDeviceState` 时，脉冲也能被 `GetKeyboardState`/`GetAsyncKeyState` 看到。
3. A/W 两套 `IDirectInput8` vtable 都挂（`IDirectInput8W = {0xBF798031,...}`）；日志里 A 的 `GetDeviceState` 挂上了，W 的 `MH_CreateHook` 报 create failed（不影响，游戏用的是 A）。

### 10.3 新暴露的问题：1024×768 视口

进入标题之后的画面，内容只占 **1024×768**（右侧 256 px、下方 192 px 全黑），并且 `emit ok` 每帧 +1 → 一个 quad 在反复重画。原因：影片/菜单态游戏把视口切成 1024×768，而超采样是按 640×480 基准写的（顶点统一乘 `ss=4`）。

**修法（下一步，已确定）**：把缩放因子从固定 `g_ss` 改成随视口走 ——

```
sx = 2560.0 / vp.Width      // 1024 → 2.5，640 → 4
sy = 1920.0 / vp.Height
```

落点只有三处：`Emit2D`（hook.c:603-604）、`CopyScaledVerts`（639-640）、`MySetViewport`（1077-1086，把 1024×768 也纳入缩放并记住当前基准）。改完要回归验证 640×480 路径不退化（标题 frame-diff 必须仍是 0）。

### 10.4 OP1 4K 出片（第一段整片成品）

| 项 | 值 |
|---|---|
| 文件 | `deliverable\film4k_out\OP1_4k.mp4` |
| 规格 | 2560×1920 / 30 fps / 1:45.10 / H.264 High 14.5 Mbps / AAC 44.1k stereo 192k |
| 体积 | 184.8 MB |
| 耗时 | 4,436 s（waifu2x 4× 69 min + x264 7 min） |
| 吞吐 | 0.95 帧/秒（MX450，640×480→2560×1920） |
| 接续 | OP2 于 21:45:18 自动开始，OP3 紧随 |

静态大幅面：`deliverable\OP1_4K_still.png`（2560×1920，第 1500 帧面部特写）；实机标题：`deliverable\title_4x_window.png`（1280×987 窗口抓帧）。

### 10.5 交付物清单（本轮新增）

- `deliverable\film4k_out\OP1_4k.mp4`（184.8 MB）
- `deliverable\OP1_4K_still.png`（1.94 MB）
- `deliverable\title_4x_window.png`（2.36 MB）
- `deliverable\4K-成果预览.html` 扩到 8 节 / 2.87 MB（新增第六、七、八节）
- `tools\sendkey.ps1`、`tools\film4k_batch.ps1`
- 仓库 v1.3 已推：`src/hook.c`、`dist/S3Hook.dll`(83,456B)、`tools/{sendkey,clk,film4k,film4k_batch}.ps1`、`docs/PROJECT_STATE.md`
