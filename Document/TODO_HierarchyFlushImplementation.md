# Hierarchy Flush 实施记录

设计见 [TODO_HierarchyFlush.md](TODO_HierarchyFlush.md)。本文件记录最终落地形态和验证结果。

## 完成状态

正常 world 层级编辑统一为：

```text
写 PendingHierarchy → 调用 IHierarchy::Flush()
```

`Hierarchy` 是提交态，`PendingHierarchy` 是意图。Manager 只监听：

- `PendingHierarchy` 的 `Create` / `Updated`：分配 `sequence`；
- `EntityEventBus::OnEntityDestory`：直接销毁实体时，把提交态 `Hierarchy` 从树中摘出并提升孩子。

## 主要落点

- `HierarchyComponent.h`
  - `Hierarchy`：提交态链表和 `entityRefs`，不再声明组件事件。
  - `PendingHierarchy`：`Place` / `Remove` 操作、`parent`、`prevSibling`、`sequence`。
  - `HierarchyRootTag`：标记提交态根节点。
- `IHierarchy.h`
  - 只保留 `bool Flush()`。
- `HierarchyUtility.h/.cpp`
  - 共享的 `HierarchyInternal::DetachNodeImpl` / `AttachNodeImpl` / `GetNode`。
  - 自由函数 `Spark::SetParent(storage, ...)`：直接维护 staging 或明确自负正确性的 `Hierarchy`，不维护 root tag。
  - `SyncRootTags`：经过 Merge / 导入后，按最终 `parent` 同步 root tag。
- `HierarchyManager.h/.cpp`
  - `Flush`：按 `sequence` 排序，用临时 `HierarchyDraft` / `HierarchyDraftRemoved` 模拟整批，成功后提交并清理；失败时整批丢弃且不改动提交态。
  - `OnEntityDestory`：直接销毁实体时的提交态摘出兜底。
  - 不再订阅 `Hierarchy` 的构造 / 更新 / 销毁组件事件。
- 导入入口
  - `SceneSerializer` 在 `StageScene` 阶段校验外部 `Hierarchy`：父子/兄弟双向一致、无环、所有节点都能从根到达；失败的场景不会进入 Merge，也不会清掉当前场景。
  - `SceneSerializer::MergeScene`、`SpawnModel` 使用 `MergeRecords::Keep`，合并后调用 `SyncRootTags`，再 `ClearMergeRecords`。
  - root tag 由导入方显式负责，manager 不自动补。
- 读取方
  - `TransformSystem` 直接遍历 `HierarchyRootTag`。
  - 编辑器 Inspector 直接遍历 `HierarchyRootTag` / `firstChild` / `nextSibling`，不再经过 `IHierarchy` 查询接口。

## 行为约束

- `Flush` 是整批事务：任何一条校验失败都丢弃该 world 全部 `PendingHierarchy`，`Hierarchy` 与 root tag 不变。
- `sequence` 由 manager 在当前 world 的 `PendingHierarchy` 组件事件中分配；最后一次写入获得最新序号。
- `prevSibling == NullEntity` 表示头插；`pending` 可以跨帧，但读者执行前必须 flush。
- 三条销毁路径：
  1. 直接 `Remove<Hierarchy>`：调用方负责保证树和 root tag 正确，manager 不介入。
  2. `PendingHierarchy::Remove()` + `Flush`，然后销毁实体。
  3. 直接 `DestoryEntity`：由 `OnEntityDestory` 摘出提交态节点并提升孩子；root 的孩子补 root tag。
- staging 不使用 `PendingHierarchy`，也不提供 `Flush(storage)`；`Spark::SetParent` 直接维护 staging 快照。
- Merge / 导入是直接写 `Hierarchy` 的明确例外：导入方保证快照自洽并显式同步 root tag。

## 验证

```bash
# 全量构建
cmake --build build --config Debug

# 全量测试（在 workspace 可写临时目录的前提下）
ctest --test-dir build -C Debug --output-on-failure
```

最终结果：

- 全量构建通过（Debug）。
- `ctest`：5/5 通过（`SparkCoreTest`、`SparkAssetTest`、`SparkMaterialTest`、`SparkRenderTest`、`SparkSceneTest`）。

## 最终检查

- [x] 正常 world 接入/摘出只发生在 `Flush` 与 `OnEntityDestory` 兜底两处，共用结构原语。
- [x] 组件事件只给 `PendingHierarchy` 分配 `sequence`，不维护链表。
- [x] 查询/读取只读提交态 `Hierarchy`，pending 不影响读取。
- [x] flush 失败整批丢弃 pending，`Hierarchy` 与 root tag 不变。
- [x] `IHierarchy` / `HierarchyManager` 的查询与修改包装接口已删除。
- [x] `Hierarchy` 不再广播组件事件；manager 无 `Has<MergedFrom>` 残留。
- [x] 导入入口显式调用 `SyncRootTags`，不再依赖 manager 补 tag。
- [x] 外部场景导入在 Merge 前校验 `Hierarchy` 结构，非法文件不会污染当前场景。
