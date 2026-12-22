# AGENTS.md

本仓库是一个库项目（xmake 构建）：

- `libca/`：C++17 桌面端基础设施（Rust 语义对齐的现代 C++ 标准库补充）
- 嵌入式 MCU 组件（`em_` 系列，原 `libca.em/`）已拆分至独立仓库 <https://github.com/luiox/libca-em>，其编码规则与源码包接入契约见该仓库

## 规范入口

- 编码规范（命名、格式、注释、测试）：[CODING_STYLE.md](CODING_STYLE.md)，唯一权威，与 `.clang-format` 冲突时以它为准
- 贡献流程（构建、测试、文档门禁、分支与 PR）：[CONTRIBUTING.md](CONTRIBUTING.md)
- 冲突时的优先级：**用户指令 > CODING_STYLE.md / CONTRIBUTING.md > `doc/`**

## 仓库结构

- libca 模块布局：`libca/<mod>/src/libca/<mod>/*.hpp|cpp` + `unittest/*_test.cpp`（Google Test）；设计规格集中在仓库级 `doc/`（`<mod>-design.rst` 篇 + `module-map` 模块地图），模块内不再放设计文档
- 头文件包含：C++ 项目头一律引号形式 `#include "libca/<mod>/xxx.hpp"`（尖括号仅系统/第三方头）

## C++ 依赖分层（libca）

单向依赖，禁止向上依赖、禁止同层循环：

```
L0  core              ← 地基，不依赖任何 libca 模块
L1  str, collection   ← 仅依赖 core
L2  fs, time, crypto  ← 依赖 L0/L1
L3  业务 / 上层
```

改 L0 会连锁影响下游，需谨慎。模块清单见 `README.md` 的模块和 `doc/libca功能索引.md`。

## 模块接入构建

- 新增 libca 模块：建 `libca/<mod>/` 后必须加入 `libca/xmake.lua`（`includes("<mod>")`），否则不参与构建

## 测试约定

- libca (C++)：Google Test，写在 `libca/<mod>/unittest/*_test.cpp`，target 名 `libca_<mod>_unittest`。**只有 `--with_tests=y` 才会生成这些 target**（默认关，避免作为 submodule 时强拉 gtest）

## 命令速查

| 操作 | 命令 |
|------|------|
| 配置（默认） | `xmake f -y` |
| 配置（带 C++ 测试） | `xmake f -y --with_tests=y` |
| 构建 | `xmake` |
| C++ 全量测试 | `xmake test -g libca/test` |
| 单个 C++ 测试 | `xmake run libca_<模块>_unittest` |
| 文档引用门禁 | `python doc/check_refs.py .` |

## Git 与 PR 工作流

- 禁止直接推 `main`；功能分支用 `feat/xxx`、`fix/xxx`、`docs/xxx`、`chore/xxx`，提交信息带范围前缀（`[libca]` / `[libca.<模块>]` / `[global]`）；完整约定见 `CONTRIBUTING.md`
- 合入 main 多为 squash/rebase：合并后远端分支通常被删除，本地分支的提交 hash 不会出现在 main（`git cherry`/patch-id 对不上是正常的，不代表未合并）
- 清理本地分支前先用 `gh` 确认：`gh pr list --head <branch> --state merged` 或 `gh pr view <PR>`。PR 已合并、或远端分支仍存在（可恢复）才删除：`git branch -D <branch>`
- 判断 squash 后是否真的合入，看内容：对应类/文件是否在 main、`git diff origin/main <branch>` 是否为空或只增不减

## 文档维护

- 头文件 Doxygen 注释是 API 使用方式的唯一事实来源；`doc/` 只记录设计与取舍，不维护接口清单
- 不兼容变更需在 README / CHANGELOG / 模块文档中通知下游
- 代码/测试/构建脚本引用设计规格时用 `doc:<label>`，先写进对应 `<mod>-design.rst` 再从代码引用

## 文档规范

三层按**权威来源**分工，扩展名即角色：

| 载体 | 层 | 写什么 | 谁能引用它 |
|---|---|---|---|
| `///` Doxygen | 微观 | 单个符号的契约：参数、返回、失败模式、不变量；单模块的背景/定位（`@defgroup` 组注） | 随代码移动 |
| `doc/*.rst` | 宏观 | 跨模块设计、模块思想、类型组织与重要取舍 | 代码/测试/构建脚本 |
| `*.md` | 人 + AI 方向 | README、AGENTS、CONTRIBUTING、CODING_STYLE、路线图、方案规划等流程文档 | 只有人和 AI 读 |

理由：markdown 撑不住代码耦合的规格，无 label、无校验引用面，代码改动后引用静默腐烂。RST 白送可校验的引用面，规范才谈得上执行。

硬规则（`doc/check_refs.py` + Sphinx `-W` 在 CI 挡）：

1. 代码/测试/构建脚本只可引用 `doc/*.rst`，路径必须存在；出现 `.md` 设计引用即失败（流程文档白名单除外）。
2. 引用定位用 label，形式 `doc:<label>`；被引用的位置必须有 `.. _<label>:` 声明（不必每节都放），命名 `<doc-slug>[-<section-slug>]`。跨文档的 `§N` 一律换 `:ref:`，编号会随插入章节漂移。
3. RST 里``X`` 头注指向微观层：`X` 必须是某个 `@defgroup` 组名或头文件名。
4. RST 站点以 `sphinx-build -b html -E -W --keep-going doc doc/_build` 构建，警告即失败；本地验证先 `pip install "sphinx==9.1.1"`（与 CI 钉同版）。
5. 微观层以 `doxygen doc/Doxyfile` 构建，`WARN_AS_ERROR` 生效；`///` 注释是 API 契约的唯一来源，与代码同仓同改。

RST 写作约定（中文正文的坑）：表格一律 `.. list-table::`（禁 grid table，全角字形会破坏边框校验）；行内代码紧邻中文时在闭定界符后补转义空格（docutils 要求 end-string 后接空白或 ASCII 标点）；标题层级 `=` / `-` / `^`；跨仓出处带仓名标记（libjbc / libjzip / mjbase），带标记视为 prose 不校验存在性。

存量设计 md 已完成 rst 转写并集中落位 `doc/`（`module-map` 模块地图 + `<mod>-design.rst` ×21，挂 toctree，规格篇无编号标题、无版本块，小节带 label）；路线图/方案规划类内容留 md。代码头注以 `doc:<label>` 指向规格层（`check_refs.py` 校验可解析），新裁决先写进对应 `<mod>-design.rst` 再从代码引用。
