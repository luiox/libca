# 编码规范

本文件是 `libca/` 下 C++17 代码的编码规范。与 `.clang-format` 冲突时以本文为准；构建、测试与提交流程见 [CONTRIBUTING.md](CONTRIBUTING.md)。

嵌入式 `em_` 系列组件已拆分至独立仓库 [libca-em](https://github.com/luiox/libca-em)，其 C99 规范不适用于本仓。

## 语言与错误模型

- 语言基线 C++17（`set_languages("cxx17")`），头文件 `.hpp`、实现 `.cpp`。
- 仅依赖标准库与显式声明的可选组件（OpenSSL / spdlog / zlib 由 xmake 选项门控），不得引入未登记依赖。
- 常规错误用 `Result<T, E>` 返回值表达，异常不作为常规控制流；确需抛异常的边界（如构造函数、下标访问）须在 Doxygen 注释中写明。

## 目录与文件

- 模块布局：`libca/<mod>/src/libca/<mod>/*.hpp|cpp`，单测在 `libca/<mod>/unittest/*_test.cpp`；新增模块必须登记到 `libca/xmake.lua`（`includes("<mod>")`）。
- 文件命名：`snake_case`。
- 头文件保护统一使用 `#pragma once`。
- 头文件包含：
  - 项目头文件一律引号形式并写全路径：`#include "libca/<mod>/xxx.hpp"`；
  - 系统与第三方头用尖括号：`#include <string>`；
  - 禁止跨层向上包含，依赖分层见 `AGENTS.md`。

## 命名

| 对象 | 约定 | 示例 |
|------|------|------|
| 命名空间 | `ca` / `ca::<mod>` | `namespace ca::net` |
| 类型（class/struct/enum） | `CamelCase` | `EventPoller`、`PollInterest` |
| 函数、变量 | `snake_case` | `set_nonblocking`、`byte_length` |
| 常量 | `UPPER_SNAKE` | `CA_COMPILE_LOG_LEVEL` |
| 全局变量 | `g_` 前缀 | `g_registry` |
| 文件 | `snake_case` | `event_poller.hpp` |

## 代码风格

- 缩进 4 空格，禁用 tab；K&R 花括号（`BreakBeforeBraces: Attach`）；单行最长 120 列。
- 其余细节以 `.clang-format` 为准；格式化入口为 `bash tools/format.sh`。
- 源码文件统一 UTF-8；MSVC 构建由根 `xmake.lua` 注入 `/utf-8`。

## 注释规范

**加一原则**：文档注释标记 = 该语言行注释最小单位的重复，如 C++ 行注释 `//` 的文档注释为 `///`。

- 注释用中文书写，英文技术术语保留原文不翻译。
- **二元切分原则**：注释只分两类，不得混用。
  1. **API 注释**：头文件中所有公开声明（类、结构体、枚举、函数、方法、公开常量、公开宏）使用 `///` Doxygen 行注释，按需带 `@brief`、`@param`、`@return`、`@note` 等标签。
  2. **非 API 注释**：文件说明、章节分隔、实现细节、测试说明、内部函数说明及函数体内逻辑注释，一律用 `//` 或 `/* */`，禁止使用 `///`。
- 头文件中的公开 API 注释是 API 使用方式的唯一事实来源；`.cpp` 中已由头文件声明的公开 API，禁止在定义处重复复制 Doxygen 注释。
- 设计动机、跨模块裁决写进 `doc/<mod>-design.rst`（文档规范见 `AGENTS.md`），代码注释以 `doc:<label>` 引用规格，不在注释里维护设计长文。

## 单元测试

- 框架为 Google Test，位于 `libca/<mod>/unittest/*_test.cpp`，target 名 `libca_<mod>_unittest`。
- 测试 target 仅在 `--with_tests=y` 时生成（默认关，避免作为 submodule 时强拉 gtest）。
- 行为变更与缺陷修复应附带或更新对应单测；新增公开 API 应有测试覆盖。
