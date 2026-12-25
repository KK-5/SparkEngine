# 编辑器文件浏览器 TODO

## 当前临时方案

项目目录选择目前通过 `Engine/Code/Editor/Platform/Windows/ChooseDirectory.h` 调用原生
`IFileOpenDialog`（`FOS_PICKFOLDERS`）完成。

这是临时方案：

- 只有 Windows 实现，其他平台没有对应路径；
- 和编辑器 ImGui 风格、主题、导航行为不一致；
- 只能选目录，不能复用编辑器现有的文件/资源浏览逻辑；
- 后续如果要做通用的打开/保存/目录选择，需要为每种模式重复封装原生对话框。

## 后续目标

做一个编辑器自己的文件浏览器，替代 `ChooseDirectory` 的原生对话框：

- 风格、主题和现有编辑器 UI 一致；
- 支持 Windows 盘符/根目录、路径输入、面包屑导航、历史前进后退；
- 支持目录选择、打开文件、保存文件等模式；
- 支持过滤和新建目录，按需支持最近位置/书签；
- 供欢迎界面的项目选择和现有 `FileDialog` 使用；
- 平台相关的根目录枚举放到 Platform 层，浏览器 UI 本身保持平台无关。

完成替代后，可以从 `ChooseDirectory.h` 和 `SparkEditor` 的 CMake 链接选项中移除这次为临时原生
对话框添加的 COM/shell 依赖。
