## 变更说明

<!-- 说明改了什么、为什么改；不兼容变更请注明影响范围与迁移方式。 -->

## 自查清单

- [ ] 代码符合 `CODING_STYLE.md`，未包含无关格式化改动
- [ ] 本地 `xmake test -g libca/test` 通过（行为变更/缺陷修复附带单测）
- [ ] 改动 `doc/` 或 `///` 注释时，文档门禁全部通过（`check_refs` / Sphinx `-W` / Doxygen）
- [ ] 公开 API 变更同步更新头文件 Doxygen；新增模块已登记 `libca/xmake.lua`、README 与 `doc/module-map.rst`
- [ ] 不兼容变更已在 `CHANGELOG.md` 的 `[Unreleased]` 增加条目与迁移说明
