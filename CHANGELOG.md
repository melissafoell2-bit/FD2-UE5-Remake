# 更新日志（Changelog）

## 2026-12-02 — 完整 C++20 源码与配置开源

- 公开全部干净的 **`Source/`**（`Fd2Core`、`Fd2Game`、`DragonSwords` 三大模块及自动化测试）、**`Config/`**（双端渲染/打包配置）与 **`DragonSwords.uproject`**（共 540 个源码与配置文件，约 `7.43 MB`）；
- 移除测试脚本中 1 处本地磁盘路径并改为跨平台 `ProjectSavedDir()/Temp`；
- 补充 `README.md` 源码架构与编译说明及 `THIRD_PARTY_NOTICES.md`。

## v217（2026-11-30）— 首个公开开源双端独立发行版

### 发行特性
- **双端 `Shipping` 独立绿色发行版**：分别提供 Windows 64 位（DX12 SM6）与 macOS Apple Silicon（Metal SM6）完整可通关压缩包，彻底清理个人存档、日志与开发调试符号。
- **Oodle Kraken 7 级压包优化**：结合 6 组大型 OpenVDB 体积云降采样、Opus 320 kbps 透明重制 BGM 及 4 像素对齐 BC7 高清立绘/UI，包体显著瘦身并保持 4K 观感。
- **全 30 章与高空召唤体验精修**：
  - 全面排查并修复第 16–30 章召唤师施放高空技能 **炽天使 / 风妖精** 时的天空远景板截断、雾卡镜像、低矮洞顶遮挡与静态机位锁定问题；
  - 修复第 18 章开场剧情桥上角色显示时机及第 19/20 章战斗雾卡运镜穿帮；
  - 修复黑暗骑士攻击动作腰部网格缺失等问题；
  - 双端均通过实机战斗与高空召唤冒烟验证，Windows 附带完整生产版 DLSS / FSR / Streamline / Anti-Lag 2 运行时及 `vc_redist.x64.exe`。
