<div align="center">

<img src="screenshots/01_title.jpg" alt="《炎龙骑士团2》UE5 3D 开源重制版 — Dragon Swords" width="100%" />

# 《炎龙骑士团2》UE5 3D 开源重制版（Dragon Swords）

**开源免费 · 致敬经典 · 完整 30 章可通关 · Windows / macOS 双端独立发行**

[![Engine](https://img.shields.io/badge/Engine-Unreal%20Engine%205.8-0E1128?style=flat-square&logo=unrealengine)](https://www.unrealengine.com/)
[![Release](https://img.shields.io/badge/Release-v217-2ea44f?style=flat-square)](https://github.com/melissafoell2-bit/FD2-UE5-Remake/releases/tag/v217)
[![Platforms](https://img.shields.io/badge/Platform-Windows%20DX12%20%7C%20macOS%20Apple%20Silicon-0078D6?style=flat-square)](#下载地址v217-开源免费独立版)
[![License](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](LICENSE)
[![Non-Commercial](https://img.shields.io/badge/%E9%9D%9E%E5%95%86%E4%B8%9A%E5%85%8D%E8%B4%B9%E5%8F%91%E8%A1%8C-Free%20%26%20Open--Source-orange?style=flat-square)](#开源与免责声明)

</div>

---

## 游戏简介
本人纯ai vibe

三十年前，《炎龙骑士团2：黄金城之谜》凭借硬核的战棋策略、气势恢宏的回合攻防演出与跌宕起伏的奇幻史诗，成为无数中文玩家的童年记忆。

**《炎龙骑士团2》UE5 3D 重制版（Dragon Swords）** 基于 **Unreal Engine 5.8** 全面重构视听体验，同时在底层严格保留原版核心规则逻辑，力求做到 **“原汁原味的硬核战棋策略，次世代的 3D 战场演出”**：

- **完整 30 章可通关**：涵盖序章、全部 30 章战棋关卡、城镇备战（酒馆 / 教堂 / 武器店 / 道具店）、隐藏宝箱、转职与召唤师路线，以及完整通关结局。
- **3D Q 版战棋 + 实时 3D 攻防演出**：立体战棋大地图无缝切入 3D 实时近战与魔法演播，包含连击、反击、闪避、真实衣发物理，以及全章节独立重制的 3D 战斗场景（中世纪城镇、雪原、月夜密林、地底熔岩、古代浮空机械要塞、云端天空之城等）。
- **次世代法术与高空召唤特效**：基于 Houdini OpenVDB 体积云与 UE5 Lumen / Niagara 重制火龙吐息、烈炎术、光雷奥义，以及召唤师专属的 **炽天使、风妖精** 等高空多视角运镜召唤演出。
- **高清重制立绘与现代画质支持**：角色立绘与 UI 全面高清重绘、音乐重制无缝循环；原生支持 **4K Retina**、Windows **NVIDIA DLSS / 帧生成 / Reflex**、**AMD FSR / 帧生成 / Anti-Lag 2** 以及 macOS **MetalFX**。
- **绿色独立包 · 零商业捆绑**：无联网验证、无广告、无内置个人存档，解压即可从头开荒游玩。

---

## 下载地址（v217 开源免费独立版）

> 因双端完整包各约 **36 GB**（超过 GitHub 2 GB 附件上限），成品压缩包托管于夸克网盘，建议下载后核对下方 **SHA-256** 确保文件完整无损。

| 平台 | 文件名 | 压缩包大小 | 夸克网盘下载链接 | 夸克 App 口令 |
| :--- | :--- | :--- | :--- | :--- |
| **Windows 64 位**（DX12 SM6） | `DragonSwords-v217-Win64.zip` | `36.29 GB`（`33.79 GiB`） | [点击前往夸克网盘下载](https://pan.quark.cn/s/d43b8497710c) | `/~33983cfXrL~:/` |
| **macOS Apple Silicon**（M1+） | `DragonSwords-v217-Mac-arm64.zip` | `36.39 GB`（`33.89 GiB`） | [点击前往夸克网盘下载](https://pan.quark.cn/s/fb6e5757fd08) | `/~65003cfXb7~:/` |

### 文件 SHA-256 校验码（详见 [`SHA256SUMS.txt`](SHA256SUMS.txt)）

```text
addeb4944ab9944bb6e3bcc0263a51b3729d0624f4cdcd0d044d081c4e07d170  DragonSwords-v217-Win64.zip
aad61eaee4efaca3d729e6a698393b598dffd066cf293a64ab0c16214bcc5c06  DragonSwords-v217-Mac-arm64.zip
```

---

## 快速安装与首次运行说明

### Windows（64 位）

1. 将 `DragonSwords-v217-Win64.zip` 解压到本地 SSD（建议使用较短路径，例如 `D:\Games\DragonSwords-v217-Win64`）。
2. 进入 `DragonSwords` 文件夹，双击 **`DragonSwords.exe`** 即可启动游戏。
3. 若首次启动提示缺少 Visual C++ 运行库，请先运行包内自带的安装程序：
   ```text
   DragonSwords\Engine\Extras\Redist\en-us\vc_redist.x64.exe
   ```
4. **存档位置**：首次保存后会自动生成在 `DragonSwords\DragonSwords\Saved\Saves\`，后续更新版本时备份该目录即可保留全部进度。

### macOS（Apple Silicon）

1. 双击解压 `DragonSwords-v217-Mac-arm64.zip`，得到 `DragonSwords.app`（可拖入“应用程序”文件夹）。

> [!IMPORTANT]
> **macOS 首次打开提示“无法打开”或“已损坏”怎么办？**
>
> 由于本项目为开源免费版，未购买 Apple 付费商业开发者公证签名，从网盘下载解压后会被 macOS Gatekeeper 默认拦截。只需**任选其一操作一次**即可永久正常运行：
>
> - **方法 1（推荐）**：打开“终端（Terminal）”，输入以下命令（将 `DragonSwords.app` 拖进终端自动补全路径）：
>   ```bash
>   xattr -cr /你的解压路径/DragonSwords.app
>   ```
>   执行后直接双击打开即可。
> - **方法 2**：首次双击被拦截后，打开 **系统设置 → 隐私与安全性**，滑到底部点击 **“仍要打开”**。

2. **存档位置**：自动保存于用户目录的 `Library/Application Support`（或对应系统容器）下，替换新版 `.app` 不会丢失进度。

---

## 硬件配置要求

### Windows（64 位 · DirectX 12 SM6）

| 项目 | 最低配置（1080p，建议开启 DLSS / FSR） | 推荐配置（2K / 4K 高画质） |
| :--- | :--- | :--- |
| **操作系统** | Windows 10（64 位 22H2+）/ Windows 11（64 位） | Windows 11（64 位） |
| **处理器** | Intel Core i5-10400 / AMD Ryzen 5 3600（6 核） | Intel Core i7-12700 / AMD Ryzen 7 5800X 及以上 |
| **内存** | 16 GB RAM | 32 GB RAM |
| **显卡** | 支持 DirectX 12（SM6.6）且显存 **8 GB 及以上**<br>（如 RTX 2060 Super / RTX 3060 / RX 6600 XT） | RTX 4070 / RX 7800 XT 及以上（12–16 GB 显存） |
| **存储空间** | **40 GB 以上可用 SSD 空间**（解压后约 `36.8 GB`） | NVMe SSD，40 GB 以上可用空间 |

> [!NOTE]
> 游戏基于 UE 5.8 Nanite / Virtual Shadow Maps / Lumen / OpenVDB 体积云构建，**必须使用支持 DirectX 12 Shader Model 6 的独立显卡**（不支持老旧核显）。内置 NVIDIA DLSS / Reflex / 帧生成与 AMD FSR / Anti-Lag 2，启动时自动识别显卡。

### macOS（Apple Silicon 专用 · Metal SM6）

| 项目 | 最低配置 | 推荐配置（Retina 4K + MetalFX） |
| :--- | :--- | :--- |
| **芯片机型** | **Apple Silicon M1 及以上**（不支持 Intel Mac） | Apple M2 Pro / M3 Pro / M4 / M5 系列 |
| **系统版本** | **macOS 14.0（Sonoma）及以上** | macOS 15 及以上 |
| **统一内存** | **16 GB 及以上** | 24 GB / 32 GB 及以上 |
| **存储空间** | **40 GB 以上可用 SSD 空间**（解压后约 `37.1 GB`） | 40 GB 以上可用 SSD 空间 |

---

## 实机高清截图展示

<table>
  <tr>
    <td width="50%">
      <img src="screenshots/02_town_preparation.jpg" alt="3D 城镇备战" />
      <p align="center"><b>3D 城镇备战场景</b>（酒馆 / 教堂 / 商店 / 铁匠铺）</p>
    </td>
    <td width="50%">
      <img src="screenshots/03_story_dialogue.jpg" alt="高清立绘与剧情演出" />
      <p align="center"><b>高清重绘立绘与悬崖吊桥剧情演出</b></p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="screenshots/04_tactical_map.jpg" alt="3D Q版大地图战棋" />
      <p align="center"><b>3D Q 版大地图战棋布阵</b></p>
    </td>
    <td width="50%">
      <img src="screenshots/05_map_spell_firedragon.jpg" alt="大地图范围魔法演出" />
      <p align="center"><b>大地图范围魔法火龙扫场</b></p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="screenshots/06_battle_melee_sol.jpg" alt="索尔 3D 实时攻防" />
      <p align="center"><b>索尔 3D 实时攻防战斗与高清 HUD</b></p>
    </td>
    <td width="50%">
      <img src="screenshots/07_battle_moonlit_forest.jpg" alt="第19章月夜密林对决" />
      <p align="center"><b>第 19 章月夜密林与远景瀑布对决</b></p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="screenshots/08_battle_spell_thunder.jpg" alt="强力光雷奥义" />
      <p align="center"><b>索尔光雷奥义高能击中瞬间</b></p>
    </td>
    <td width="50%">
      <img src="screenshots/09_battle_spell_firedragon.jpg" alt="OpenVDB 体积云火龙吐息" />
      <p align="center"><b>Houdini OpenVDB 体积火龙吐息特效</b></p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="screenshots/10_summon_seraph_snowfield.jpg" alt="召唤师炽天使降临雪原" />
      <p align="center"><b>召唤师 · 炽天使降临雪原（高空仰拍法阵）</b></p>
    </td>
    <td width="50%">
      <img src="screenshots/11_summon_seraph_skyfortress.jpg" alt="炽天使天空机械要塞" />
      <p align="center"><b>炽天使降临古代浮空机械要塞</b></p>
    </td>
  </tr>
  <tr>
    <td colspan="2" align="center">
      <img src="screenshots/12_summon_fairy_skycity.jpg" alt="召唤师风妖精天空之城" width="75%" />
      <p align="center"><b>召唤师 · 风妖精降临云端天空之城</b></p>
    </td>
  </tr>
</table>

---

## 源码结构与编译说明（Source Code）

本仓库已完整开源项目的 **C++20 源码（`Source/`）、引擎配置文件（`Config/`）与工程定义（`DragonSwords.uproject`）**，共 540 个源码与配置文件：

```text
FD2-UE5-Remake/
├── DragonSwords.uproject     # Unreal Engine 5.8 工程文件（跨平台干净配置，无闭源插件硬依赖）
├── Config/                   # 通用与双端渲染/音频/打包配置（Default* / MacEngine / WindowsEngine）
└── Source/
    ├── Fd2Core/              # 纯 C++20 核心战棋规则引擎（状态机、战斗数值、存档与规则逻辑）
    ├── Fd2Game/              # 规则层与 UE5 桥接（城镇/剧情/大地图/存档池/音频桥接）
    ├── DragonSwords/         # UE5 3D 演出层（战斗导演、战棋表现、Houdini OpenVDB/Niagara 法术、
    │                         #   OggOpus/FLAC BGM 解码、BC7 UI 容器、MetalFX/超分桥接与自动化回归测试）
    ├── DragonSwords.Target.cs
    └── DragonSwordsEditor.Target.cs
```

### 开发者编译环境
- **引擎版本**：Epic 官方 Installed **Unreal Engine 5.8**（C++20）
- **Windows**：Visual Studio 2022（MSVC 14.44+）+ Windows 10/11 SDK
- **macOS**：Xcode 16+（Apple Silicon arm64，原生链接 Metal / MetalFX）
- **音频解码**：`DragonMusic` 直接静态链接 UE 5.8 内置的官方 Xiph.org `libOpus`（BSD 3-Clause），开箱即可编译
- **资源说明**：受 Git 仓库体积限制，90+ GB 的 3D 场景/模型/VDB 体积云/动画与音频 `.uasset` 美术资产未上传至 Git，完整可玩资源已包含在上方夸克网盘发行的双端独立压缩包中；Windows 版可选的 NVIDIA DLSS / Streamline 与 AMD FSR / Anti-Lag 2 插件需由开发者自行从各自官网下载官方 SDK 放入 `Plugins/` 后启用。

---

## 问题反馈与交流

试玩过程中如果遇到任何穿帮、卡顿、剧情触发或显卡兼容问题，欢迎直接在本仓库提交 **[Issues](https://github.com/melissafoell2-bit/FD2-UE5-Remake/issues/new/choose)**，尽量附上：
- 平台（Windows / macOS）与显卡 / 内存型号
- 所在章节、触发招式或操作步骤
- 问题截图

---

## 开源与免责声明

- 本项目为致敬 1995 年经典战棋名作《炎龙骑士团2：黄金城之谜》的**个人与社区开源免费重制项目**，完全免费分享给大家游玩与交流，**严禁用于任何形式的商业销售、付费打包或倒卖**。
- 原作相关角色设定、剧情与知识产权归原版权方所有。
- 本仓库内的原创 C++ 源码、配置文件与文档采用 [MIT License](LICENSE) 开源；第三方引擎与开源库许可说明见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。
