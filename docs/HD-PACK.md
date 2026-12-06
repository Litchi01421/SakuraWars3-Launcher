# HD 贴片包规范（HD Pack）

本文是 `S3Hook.dll` 运行时替换管线与出包工具的**唯一接口约定**。任何第三方出包工具只要按本文算出 key、写出 raw，就能被运行时直接命中。

## 1. 运行时做了什么

| 阶段 | 行为 |
|---|---|
| 几何 | 所有 2D 绘制顶点 `x,y` 乘 `[render] ss`（默认 4），后缓冲变成 2560×1920；UI/文字边缘因此天然 4× 抗锯齿 |
| 纹理 | 对满足门禁的 quad，把绑定的原纹理换成 `hdpack\<key>.raw` 里的 4× 贴图，UV 归一到 [0,1] |
| 兜底 | 任何一条门禁不满足 → 保持原纹理，只吃几何超采样，**不会出错、不会掉帧** |

## 2. key 的计算（必须逐位一致）

```
h   = FNV1a(锁定的纹理像素字节, pitch * height)
q   = [round(u0*4096), round(v0*4096), round(u1*4096), round(v1*4096)]   // 4 × int32，小端 16 字节
key = FNV1a(q, 16) ^ (h * 16777619) & 0x7fffffff
```

* `FNV1a`：初值 `2166136261`，每字节 `hash ^= b; hash *= 16777619`（32 位无符号）
* `h` 的输入是**纹理锁定后的原始内存**，包含行间 padding（`pitch * height` 而不是 `width*4*height`），格式是游戏自己的格式（本作 2D 贴片是 `R5G6B5`，pitch=width×2）
* UV 是**逻辑全幅**：运行时会把 `u0<0.02 && v0<0.02 && u1>0.98 && v1>0.98` 一律归一成 `(0,0,1,1)`，所以出包时整贴片一律按 `(0,0,1,1)` 算
* 文件名就是 key 的 8 位小写十六进制，例如 `5d4e9d69.raw`

## 3. 文件体

```
uint32 width      // 4 × 原宽
uint32 height     // 4 × 原高
然后 height 行 × width×4 字节，BGRA 顺序，行间无 padding
```

`D3DX` 无关、平台无关，纯裸数据。加载端用 `D3DFMT_A8R8G8B8` + `D3DPOOL_MANAGED` 建纹理，所以**alpha 必须保留**：原本透明的地方要跟着透明，否则边缘会出现方框。

## 4. 运行时门禁（哪些 quad 会被替换）

1. 顶点数 `nv==4`（`DrawPrimitiveUP` 四边形）或 `nv==6 & TRIANGLELIST & pc==2`（索引路径张成的两三角形）
2. 1:1 texel:pixel —— `|quad 尺寸 - 纹理尺寸| ≤ 1px`（逻辑坐标，缩放前）。这条挡掉电影帧和所有拉伸 quad
3. 纹理内容哈希可读（`D3DPOOL_DEFAULT` 的不可锁纹理直接跳过）
4. 同一纹理 400ms 内最多 4 次内容哈希（防止视频纹理每帧被锁）
5. HD 贴图总量受 `SAKURA3_HDBUDGET`（MB，默认 384）限制，超了按 LRU 释放

## 5. 出包流程

```
游戏运行 → texdump（锁到的原始纹理 + index.txt）
        → texkey.exe（算 key）
        → raw2bmp32.exe（raw → 32bpp BMP，保留 alpha）
        → waifu2x-ncnn-vulkan -s 4 -n 1 -m models-upconv_7_anime_style_art_rgb
        → bmp2hd.exe（BMP → key.raw）
        → hdpack\  （运行时可热加载：写一个 hdreload 空文件即可清缓存）
```

`tools/texpack.ps1` 把上面五步串起来：

```powershell
# 从若干 texdump 目录出包，缺什么补什么，可反复跑
powershell -File texpack.ps1 -Texdumps "D:\dump1","D:\dump2" -Master "D:\hdpack" -Deploy
# -SkipAI 走 Lanczos（不占 GPU，用于跑通链路）
# -Limit 90 每轮最多出 90 张（夜里分批跑）
```

## 6. 已知边界

* **视频/过场**不做贴图替换（每帧内容变，缓存无意义），只吃 4× 几何；要真高清得走逐帧视频超分（另一条线）
* **淡入淡出的 splash** 上偶尔能看到逐 tile 亮度接缝：这类画面可能逐帧换贴图，导致 key 命中到别的淡入步。属瞬态画面
* 同一张纹理在不同**调色板**下内容相同、key 相同 → 一套 HD 贴图服务所有调色板实例，这是想要的行为
* 包越大内存越高：384MB 预算约等于 1500 张 64×64 的 4× 贴图，或 24 张 512×512 的 4× 贴图
