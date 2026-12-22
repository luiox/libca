# 参与贡献

欢迎通过 Issue 与 Pull Request 参与 libca。动手前请先阅读：

- [CODING_STYLE.md](CODING_STYLE.md)：编码规范（命名、格式、注释、测试），是代码风格争议的唯一依据；
- [AGENTS.md](AGENTS.md)：仓库结构、依赖分层与文档规范。

## 环境准备

- [xmake](https://xmake.io/) ≥ 2.8.3（CI 使用 v3.0.9）；
- C++17 编译器：Windows 支持 MSVC 与 MinGW，Linux 支持 GCC/Clang；Linux 下 xrepo 编译 gtest 需要 `cmake` 与 `ninja-build`；
- 可选：`clang-format`（格式化）、Python 3（文档门禁）、Doxygen 1.18.0（API 文档门禁，版本需与 CI 一致）。

构建选项（根 `xmake.lua`）：

| 选项 | 默认 | 说明 |
|------|------|------|
| `--with_tests` | `n` | 启用 `*_unittest` target 并拉取 gtest |
| `--with_openssl` | `n` | 启用可选 OpenSSL HTTPS/TLS 后端 |
| `--with_spdlog` | `n` | 启用可选 spdlog 日志后端 |
| `--with_zip` | `y` | 启用 zip 模块（拉取 zlib） |
| `--with_iconv` | `y` | POSIX 下启用 iconv 长尾编码兜底 |

## 本地构建与测试

```bash
# Windows（MSVC）
xmake f -p windows -a x64 --with_tests=y -y
# Linux
xmake f -p linux --with_tests=y -y

xmake build -g libca
xmake test -g libca/test
xmake run libca_<模块>_unittest
```

## 文档门禁

设计与 API 文档是 CI 的硬门槛，改动头文件注释或 `doc/` 后需在本地验证：

```bash
python doc/check_refs.py .
python -m pip install "sphinx==9.1.1"
sphinx-build -b html -E -W --keep-going doc doc/_build
doxygen doc/Doxyfile    # Doxygen 需为 1.18.0，WARN_AS_ERROR 生效
```

文档层次（Doxygen `///` 头注、`doc/*.rst` 规格、Markdown 流程文档）与写作约定见 `AGENTS.md` 的「文档规范」。

## 代码格式化

- 格式化工具为 `clang-format`，配置见 `.clang-format`；全仓格式化入口：`bash tools/format.sh`。
- 仓库有按月运行的周期格式化工作流，会以独立 PR 提交全量格式化结果；功能 PR 不要顺手重排无关代码，避免噪音 diff。

## 分支、提交与 PR

- 禁止直接向 `main` 推送；从 `main` 切出分支：`feat/xxx`、`fix/xxx`、`docs/xxx`、`chore/xxx`。
- 提交信息带范围前缀：`[libca]`、`[libca.<模块>]` 或 `[global]`，例如 `[libca.net] 新增 EventPoller`。
- 一个 PR 聚焦一件事，保持提交原子；合入方式以 squash/rebase 为主，合并后远端分支通常被删除。
- 清理本地分支前先用 `gh` 确认合并状态：`gh pr list --head <branch> --state merged`，或 `git diff origin/main <branch>` 核对内容；确认已合入才 `git branch -D <branch>`。

PR 合并前请自查：

- [ ] 代码符合 `CODING_STYLE.md`，未引入无关格式化改动
- [ ] `xmake test -g libca/test` 通过；行为变更/缺陷修复附带单测
- [ ] 改动了 `doc/` 或 `///` 注释时，文档门禁全部通过
- [ ] 公开 API 变更同步更新头文件 Doxygen；新增模块已加入 `libca/xmake.lua`、README 模块表与 `doc/module-map.rst`
- [ ] 不兼容变更已在 `CHANGELOG.md` 的 `[Unreleased]` 补充条目与迁移说明，并同步 README / 设计文档

## 变更记录

- `CHANGELOG.md` 在 `[Unreleased]` 下按影响范围（`libca` / `构建` / `全局`）记录重要行为变化与不兼容变更；不兼容条目须注明迁移方式。
- 当前版本号在根 `xmake.lua`（`set_version`）与 `CHANGELOG.md` 顶部保持一致。

## 代码评审要点

评审不仅看「能不能跑」，按以下维度逐项检查：

1. **规范遵循**：命名、头文件包含、注释二分与 Doxygen 契约是否符合 `CODING_STYLE.md`；
2. **隐式状态与并发**：是否存在未说明的全局可变状态、单例或静态缓存，是否影响可重入性与线程安全；
3. **资源与性能**：是否存在不必要的分配、拷贝或阻塞，热路径是否有明显低效；资源获取与释放是否成对；
4. **API 质量**：职责是否单一、边界是否清晰，参数/返回值/错误语义是否明确，是否容易被误用；
5. **可测试性**：依赖是否可替换，是否缺少必要的测试用例。

可能影响稳定性或安全性的缺陷应优先标注并给出可执行的修改建议。
