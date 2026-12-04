<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 David Behnke -->

# Crucible

[English](README.md) · **简体中文**

**KF8S 为六款 DMR 电台制作的实验性固件。** Crucible 是 [RadioFoundry](https://github.com/radiofoundry/radiofoundry)
的下游版本：同一套 MIT 许可的核心，只保留我们使用的电台，并按我们的偏好调整。

> [!IMPORTANT]
> **Crucible 不是 RadioFoundry。** RadioFoundry 项目不制作、不审核、也不支持 Crucible。运行 Crucible 的电台出了问题，
> 请不要找 RadioFoundry，请找我们：[获取帮助](#获取帮助)。

## Crucible 是什么

- **子集。** 只支持下面列出的六款电台，其中一款为实验性。RadioFoundry 支持的其他电台在这里不构建、不测试。
- **有主见。** 开启我们需要的功能，部分默认设置不同，改动先在我们的电台上运行。差异见[更新日志](docs/kf8sfork/CHANGELOG.md)。
- **下游。** 我们定期合并 RadioFoundry 的主分支。每个版本都注明包含的 RadioFoundry 提交。
- **实验性。** 版本只在我们的电台上测试过，没有覆盖所有硬件版本。请保留备份。

## 电台

| 电台 |
|---|
| Baofeng DM-32UV |
| Baofeng DM-1701、Retevis RT84 |
| TYT MD-UV380、MD-UV390、Retevis RT3S |
| TYT MD-9600、Retevis RT90（车载） |
| Radioddity DB25-D PRO、Kydera CDR-300UV（车载） |
| Baofeng DM-36（实验性） |

> [!WARNING]
> **Baofeng DM-36：实验性。** 每个版本都包含它，但它有已知问题：仍需 RadioFoundry 方面的后续工作，扬声器有明显的底噪。
> 只有在你接受这些问题时才在它上面安装 Crucible。烧录工具、代码插件编辑器和发布说明都以同样方式标注它。

各电台的详细状态见[英文 README](README.md#radios)。

## 安装与升级

只有在你接受带有个人取向、有时未经测试的功能时才使用 Crucible。Crucible 会合并 RadioFoundry 的更改；如果自己的功能与
RadioFoundry 冲突，或 RadioFoundry 做得更好，Crucible 会移除自己的功能。

在电脑上用 Chrome 或 Edge 打开 **[Crucible 刷机工具](https://tinker.wc8mi.net/crucible/)**。

- **安装**：用于运行厂家原版固件的电台。安装程序逐步引导：所需物品、出现问题时怎么办、用 CPS 保存信道、进入升级模式、安装和检查。
  语音编解码器来自厂家固件文件，或从电台读取；文件只留在你的电脑上。
- **升级**：用于已运行 RadioFoundry 或 Crucible 的电台：连接电台，选择版本，升级。它保留语音编解码器、信道和设置，也可以先做备份。

你也可以先从 [radiofoundry.org](https://radiofoundry.org/flash/index.html) 安装 RadioFoundry，再升级到 Crucible。

要回到 RadioFoundry，请重新安装 RadioFoundry 并重置设置：Crucible 有几项自己的设置，RadioFoundry 以后可能把同一位置用于别的用途
（[ADR 003](docs/crucible/adr/003-digital-agc.md)、[ADR 004](docs/crucible/adr/004-nxdn-radio-default.md)）。

版本发布在[发布页面](https://github.com/wc8mi/crucible/releases)。每个 zip 包含所有电台的固件、清单和许可声明。

## 获取帮助

- **Crucible 的问题：** 在这里[提交 issue](https://github.com/wc8mi/crucible/issues)，写明电台型号和
  **设置 > 高级 > 关于** 中显示的版本。
- **功能怎么用：** 共享功能见 RadioFoundry 的[用户手册](https://github.com/radiofoundry/radiofoundry/tree/main/docs/user)。
  Crucible 的不同之处见我们的[使用指南](docs/kf8sfork/README.md)。

## 贡献

**请向 [RadioFoundry](https://github.com/radiofoundry/radiofoundry) 贡献，而不是 Crucible。** 对任何电台有用的修复或功能都应提交到上游，
这样所有人都能用上，也会记在你的名下。Crucible 会在下次合并时带上它。请先阅读他们的[贡献指南](https://github.com/radiofoundry/radiofoundry/blob/main/docs/dev/contributing.md)。

Crucible 不接受外部拉取请求。欢迎报告 Crucible 本身的问题。如果 RadioFoundry 也有这个问题，请向 RadioFoundry 报告。

## 许可与致谢

GPL-3.0-or-later（[LICENSE](LICENSE)）。Crucible 基于 RadioFoundry，版权归 The RadioFoundry Authors 所有（[AUTHORS](AUTHORS)、
[CONTRIBUTORS](CONTRIBUTORS)），其文件仍采用 MIT 许可（[LICENSE-MIT](LICENSE-MIT)）。来自其他项目的代码保留其作者的声明，见 [CREDITS.md](CREDITS.md)。Crucible 的改动版权归 David Behnke 所有。按照 [FORKING.md](FORKING.md)，许可声明随每个文件、
固件和版本保留。第三方许可见 [LICENSES/](LICENSES/)。
