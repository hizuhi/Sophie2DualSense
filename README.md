# Sophie 2 DualSense

> **《苏菲的炼金工坊2 ～不可思议梦的炼金术士～》PS5 DualSense / DualSense Edge 事件驱动触觉与自适应扳机适配**  
> **Event-driven PS5 DualSense HD Haptics, Adaptive Triggers & Dynamic Lightbar Mod for *Atelier Sophie 2: The Alchemist of the Mysterious Dream* (PC / Steam)**

[![License: MIT](https://img.shields.io/badge/License-MIT-gold.svg)](LICENSE)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-blue.svg)](#)
[![Controller: PS5 DualSense](https://img.shields.io/badge/Controller-PS5%20DualSense%20%2F%20Edge-56CCF2.svg)](#)

---

## 核心特性 · Highlights

不同于直接采集系统混音的音频转震动工具，**Sophie 2 DualSense** 通过轻量级 `XINPUT1_3.dll` 代理直接捕获游戏引擎内部事件，**天然与 BGM 及角色语音物理隔离（零误触）**，将 650+ 具名游戏事件、镜头震动与实时场景状态精准映射为 PS5 独占级触觉体验：

- **真 4 声道 48kHz WASAPI HD 触觉 + 手柄内置扬声器（USB 有线）**：Ch 2/3 内置 32 复音程序化 HD 触觉合成器直驱 DualSense 左右握把音圈；**Ch 0/1 内置 PS5 风格手柄扬声器微音效合成**（炼金玻璃音/大成功和弦、破盾玻璃碎裂、暴击/格挡金属音、采水晶、开宝箱、钓鱼咬钩、切换天气风铃等，可在面板独立开关与调音量），蓝牙无线自动无缝回退至 `0x31 + CRC32` 双马达震动。
- **全场景自适应扳机（L2 / R2 · 严格贴合游戏官方/Steam Input 键位）**：
  - **原野探索** (`FMStateNormal`)：默认双边零阻力（奔跑为 `R1`，彻底告别左右不对称）；可在面板按需开启**左右对称的镜头变焦阻尼**（`L2` 拉远 / `R2` 拉近）
  - **拍照模式** (`FMStatePhotoMode`)：`L2 / R2` 左右对称平滑相机变焦环阻尼（`FeedbackRamp 0x21`）+ 冰白灯条
  - **炼金调合** (`GameModeMix`)：`L2 / R2` 左右对称轻脆微动段落（`SectionClick 0x02`），契合角色切换/查看特性/触媒翻转，并顺带给 `R2` 随意投料防误触门槛
  - **战斗双重触发** (`GameModeBattle`)：`R2` 彻底关闭；`L2` 为 **Dual Trigger 必杀技保险扳机**，当 DG 量表达到 100%（`SE_BSY_008_DGMAX`）时自动上膛强化段落感并闪耀品红金光（面板亦支持「仅 DG 满 100% 上膛」模式）
  - **大采集小游戏** (`Slingshot` / `Fishing` / `Hammer` / `Sickle`)：默认关闭假 R2 阻力，聚焦握把 HD 触觉与扬声器音效；若玩家在 Steam Input 自定义将采集映射至 R2，亦可在面板手动开启专属扳机特效
- **650+ 具名事件手工编排触觉**：
  - **炼金调合 (`SE_MIX_*`)**：放置面板咔哒、旋转微触、连结加成左右扫掠晶振、效果升级、大锅搅拌冒泡、协力技能、炼金大成功爆发
  - **战斗打击与大招 (`SE_BAL_*` / `SE_BEN_*` / `SE_BSY_*` / `SE_BSP_*` / `SE_BCH_*`)**：轻/中/重/暴击双段冲击、盾牌格挡/援护防御、**护盾破碎 `Aura Break` 玻璃碎裂+冲击波**、火/冰/雷/风/治愈差异元素纹理、双人联手、全角色双重触发大招、击掌 High Five
  - **探索与全地形立体声脚步 (`SE_FOT_*` / `SE_MOV_*` / `SE_HIT_*`)**：草地、石板、水洼、雪地、冰面、木板、沙地、金属差异微触且左右握把交替；挥杖/镰刀/斧/锤/岩石/水晶/宝箱材质差异反馈
  - **梦境天气 & 动态灯条 (`Lightbar RGB`)**：晴天暖金、阴天柔蓝、雨天蔚蓝（配微雨滴触觉）、雷暴紫闪、雪地冰青、炼金琥珀、战斗绯红，破盾/暴击/元素魔法瞬时闪光
  - **镜头震动 (`CameraQuakeManager`)** 与 **原生 `XInputSetState` 升级接管**
- **配套可视化调参 & 实时事件监控面板 (`Sophie2DualSenseStudio.exe`)**：
  - 实时查看捕获的游戏事件流（`SE_ID`、事件名、分类、预设与强度）
  - 毫秒级热调全局与 8 大分类开关/滑块、单事件专属覆写、内置 38 项 HD 触觉试震台与扳机手感试拉
  - **Steam 输入自动 HID 桥接**：即便在 Steam 开启了 Steam Input 导致游戏进程内物理 HID 被屏蔽，保持面板后台运行即可自动桥接自适应扳机与灯条，与游戏内 4 声道 HD 触觉完美协同
- **零侵入、零冲突**：不修改 `Atelier_Sophie_2.exe`，不触碰存档，不占用 `dxgi.dll` / `version.dll`，与 **OptiScaler / ReShade** 完全兼容。

---

## 架构概览 · Architecture

```mermaid
flowchart LR
    Game["Atelier_Sophie_2.exe"] -->|"PlaySe2D / 3D / Ex + EXSoundEffect + KTGL SoundDevice"| Hooks["game_hooks.cpp"]
    Game -->|"CameraQuake + GameMode / Minigame VTables"| Hooks
    Game -->|"XInputSetState"| Proxy["xinput_proxy.cpp (XINPUT1_3.dll)"]
    Hooks --> Engine["HapticsEngine (engine.cpp)"]
    Proxy --> Engine
    Engine -->|"48kHz 4ch Float32 (Ch 2/3)"| WASAPI["WASAPI HD Haptics Synth"]
    Engine -->|"USB 0x02 / BT 0x31+CRC32"| HID["DualSense HID Driver"]
    Engine <-->|"Named Pipe (\\.\pipe\Sophie2DualSense)"| Studio["Sophie2DualSenseStudio.exe (.NET 10 WPF)"]
    Studio -.->|"Steam Input HID Bridge (when game HID cloaked)"| HID2["External DualSense HID Relay"]
```

---

## 快速安装 · Quick Install

1. 前往本仓库右侧 **[Releases](../../releases)** 下载最新的 `Sophie2DualSense-v1.2.0-win-x64.zip`。
2. 解压到《苏菲的炼金工坊2》游戏根目录（与 `Atelier_Sophie_2.exe` 同级），确保目录结构如下：
   ```text
   Atelier Sophie 2/
   ├── Atelier_Sophie_2.exe
   ├── XINPUT1_3.dll
   └── Sophie2DualSense/
       ├── Sophie2DualSenseCore.dll
       ├── Sophie2DualSenseStudio.exe
       ├── Sophie2DualSenseStudio.dll
       ├── Sophie2DualSenseStudio.deps.json
       └── Sophie2DualSenseStudio.runtimeconfig.json
   ```
3. **通过 Steam 正常启动游戏**即可自动生效！
4. 如需实时调参、试震、监控事件流或在开启 Steam 输入时桥接自适应扳机与灯条，运行 `Sophie2DualSense\Sophie2DualSenseStudio.exe`（需已安装 [.NET 10 Desktop Runtime x64](https://dotnet.microsoft.com/download/dotnet/10.0)）。

### 使用提示 · Tips
- **USB 有线满血 HD 触觉**：请在 Windows 声音设置中确保 `扬声器 (DualSense Wireless Controller)` 处于**已启用**状态（无需设为默认播放设备，你的主音箱/耳机仍保持默认即可）。
- **Steam 输入**：
  - 开启 Steam 输入时：游戏内 4 声道 HD 触觉直接生效；后台打开 `Sophie2DualSenseStudio.exe` 即可自动桥接自适应扳机与灯条（顶部显示 `面板桥接`）。
  - 关闭 Steam 输入时（Steam 右键游戏 → 属性 → 控制器 → 禁用 Steam 输入）：无需开面板，游戏内即可直连全部 HD 触觉 + 自适应扳机 + 灯条。
- **卸载**：直接删除游戏根目录的 `XINPUT1_3.dll` 与 `Sophie2DualSense` 文件夹即可。

---

## 从源码编译 · Build from Source

依赖环境：
- **MinGW-w64 (GCC x86_64 POSIX/UCRT)**（例如 `scoop install mingw`）
- **.NET 10 SDK**（用于构建 `Sophie2DualSenseStudio.exe`）

在仓库根目录执行：
```powershell
# 编译到 dist/ 目录（加 -Strip 可裁剪符号用于发行打包）
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Strip

# 或直接编译并输出到你的游戏目录
powershell -ExecutionPolicy Bypass -File .\build.ps1 -GameDir "C:\Program Files (x86)\Steam\steamapps\common\Atelier Sophie 2" -OutDir "C:\Program Files (x86)\Steam\steamapps\common\Atelier Sophie 2"
```

---

## 免责声明 · Disclaimer

- 本项目为社区开源爱好者制作的辅助外设适配插件，与 KOEI TECMO GAMES / GUST / Sony Interactive Entertainment 无任何官方关联。
- 本插件仅面向正版 Steam 游戏，不修改游戏磁盘可执行文件，不包含任何游戏版权资产、音频文件或 DRM 绕过代码。
- Hook 偏移针对 Steam 版 `Atelier_Sophie_2.exe` 验证，并带入口字节签名校验；若未来游戏更新导致签名不匹配，插件将自动跳过对应钩子以避免崩溃。

## License

[MIT License](LICENSE)
