# 许可证说明（GPL Edition）

## 为什么是 GPL-2.0 only

本仓库采用 **GNU General Public License version 2 only**（不使用 "or later"），理由：

- **Linux 内核是 GPL-2.0 only**。Linux 源码树 `COPYING` 文件明确声明：
  `SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note`，"being under the terms of the GNU General Public License version 2 only"。
  （来源：https://github.com/torvalds/linux/blob/master/COPYING，核实于 2026-12-15）
- GPL 的**衍生作品条款**（GPLv2 第 2b 条）要求：包含或源自受 GPL 保护代码的作品，整体必须以同一许可证授权、免费提供给第三方。因此要合法地借鉴 Linux 早期内核代码，本项目必须同样是 GPL-2.0。

## 与 MIT 原版的关系

| 项目 | 路径 | 许可证 | 定位 |
|------|------|--------|------|
| Aster Kernel（原版） | `D:\Projects\aster-kernel` | MIT | 完全从零、不复用任何现有内核代码 |
| Aster Kernel（本仓库） | `D:\Projects\aster-kernel-gpl` | GPL-2.0 only | 允许参考成熟内核（Linux 早期版）实现的演进路线 |

本仓库的初始源码基线**照搬自 MIT 原版**（原代码为本项目原创，作者依 GPLv2 重新授权），两份仓库的内容在演进中会各自独立。

## 合规要点（GPLv2 关键条款，来源 gnu.org GPL-2.0 全文）

1. **第 2(a) 条**：修改过的文件必须带有显著声明，说明你修改了文件及修改日期。
2. **第 2(b) 条**：分发衍生作品时，整体必须按 GPL-2.0 授权给所有第三方。
3. **第 3 条**：分发可执行程序时必须提供完整对应源代码（或至少三年有效的书面报价）。
4. **第 6 条**：不得对接收者施加 GPL 之外的额外限制。
5. **无担保**：程序按 "AS IS" 提供，无任何明示或暗示担保。

## 借鉴 Linux 代码时的实践规范

- 每个借鉴了 Linux 代码的文件，在文件头注明来源（文件路径 / 版本 / 许可证）。
- 保留 Linux 原有的版权声明与 SPDX 标识。
- 记录修改内容与日期（满足第 2(a) 条）。
- 不引入 GPL 不兼容许可证（如 MIT/BSD 代码可以，但注意各自版权声明保留）。

## 标准文件头模板（GNU 官方推荐）

```
<文件名与功能一句话描述>
Copyright (C) <年份> <作者>

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; version 2
of the License.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <https://www.gnu.org/licenses/>.
```

参考来源：
- GPLv2 全文：https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt （核实 2026-12-15）
- Linux COPYING：https://github.com/torvalds/linux/blob/master/COPYING （核实 2026-12-15）
