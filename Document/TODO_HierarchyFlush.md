# 层级改动是指令，接入只发生在一处

> **半途而废比现状更差。** 正常修改只有 `PendingHierarchy → Flush` 这一条通路；直接写
> `Hierarchy` 必须作为明确的、自负正确性的例外，不能变成第二条日常入口。

## 命题

**`Hierarchy` 是提交态，修改意图只写 `PendingHierarchy`；正常接入/摘出只发生在 flush 一处，
实体销毁是唯一不经过 flush 的生命周期兜底。**

---

## 病根

今天接入（`AddEntityInternal`）有 **4 个调用点**，摘出（`RemoveEntityInternal`）有 **3 个**：
`SetParent` 两个重载、`OnComponentConstruct`、`OnComponentsConstruct`、`OnComponentUpdated`、
`OnComponentWillUpdate`、`OnComponentDestory`。改一处要同时想到七处。

`Valid` 还混着两个不同的问题：

- **这份描述指向的东西存在吗**——真正的校验。
- **它还没被接进去吧**——`HierarchyManager.cpp:444-456` 的假设。

第二类假设让「一批已经自洽的组件」必然校验失败，所以 merge 那条路只能靠 `Has<MergedFrom>` 绕开它。

同一份 `Hierarchy` 里又同时装着提交态和意图：写组件立刻改掉了实体自己的 `parent`，但邻居的
`firstChild` / `nextSibling` 要等接链才改；查询一半读组件字段、一半读链表缓存，未 flush 时就会看到
两个方向的答案。

---

## 机制

### 1. 两个组件

**`Hierarchy` 是提交态。** 查询、`TransformSystem`、场景写入都只读它；正常路径下只由 flush 修改。
唯一例外是调用方明确保证整棵树已经自洽时直接写它（见契约③）。

**`PendingHierarchy` 是意图。** 一个实体最多一份，写它只改意图，不改树；flush 成功后删除它。
它不是场景数据：`ComponentFlags::None`、不反射、不标 `Persistent`，不会被场景写入带到文件里。

```cpp
struct PendingHierarchy
{
    enum class Operation : uint8_t { Place, Remove };

    Operation operation{Operation::Place};
    Entity    parent{NullEntity};
    Entity    prevSibling{NullEntity};
    uint64_t  sequence{0};   //!< manager 分配，决定 flush 顺序
};
```

- `Place`：保证实体在层级中，挂在 `(parent, prevSibling)` 的位置。没有 `Hierarchy` 就创建，有就
  移动；**孩子跟着实体走**。
- `Remove`：把实体从树中摘出，孩子提升到实体原来的位置，然后删除实体的 `Hierarchy`。
- 同一实体反复修改只覆盖这一份组件，保留最后一次意图。**不需要 `previous`**：旧状态还完整地放在
  提交态的 `Hierarchy` 里，flush 时读得到。
- 同一实体的多个修改不需要合并规则：只有一份 `PendingHierarchy`，最后一次写入就是最终意图。
- **不需要 `firstChild` / `nextSibling`。** 父子边由孩子自己的 `PendingHierarchy` 表达，父节点
  不声明孩子；`nextSibling` 是 `prevSibling` 的派生缓存。头插用 `prevSibling == NullEntity` 表达；
  追加时调用方把最后一个孩子作为 `prevSibling` 传入（需要更顺手的话可以后续加显式追加接口）。
- **不需要 `previous`。** 提交态 `Hierarchy` 里还留着旧位置；`Remove` 也不需要锚点，孩子提升到
  实体原来的父节点。
- `Remove` 与「挂到根上」靠 `Operation` 区分——`Place` + `parent == NullEntity` 是成为根，不能
  用 `parent == NullEntity` 兼职表示删除。
- `sequence` 不是作者填写的：manager 持有一个单调递增计数器（`uint64_t`），只监听
  **world** 上 `PendingHierarchy` 的 `Create` / `Updated` 组件事件，在事件里给该组件写入新的
  `sequence`。`StagingContext` 没有事件派发，也不产生 `PendingHierarchy`，因此没有 staging 的
  序号分配。
  **每次写入（包括覆盖已有 pending）都刷新序号**，所以 flush 顺序就是最后一次写入意图的顺序。
  批量 `Add` 的 `OnComponentsConstruct` 默认按 span 顺序逐个触发 Construct，序号也按 span 顺序
  分配。`PendingHierarchy` 必须通过 `WorldContext` 的组件写 API（`Add`/`AddOrReplace`/`Replace`）
  写入；直接写 storage 不会触发事件，序号会停在 0，flush 应把它当作未初始化错误处理。
- flush 时收集当前 world 的全部 `PendingHierarchy`，按 `sequence` 升序排序后执行
  （直接排序 storage，**不按 view 的遍历顺序**）。正常情况下 `sequence` 唯一；`sequence == 0`
  视为未初始化，整批失败。
- 计数器每个 manager 一份即可：多世界之间即使序号交错也不影响各自的相对顺序。

### 2. flush 是显式操作

- 写 `PendingHierarchy` 不改变树，也不触发接链。
- 调用方完成一批写入后，在当前 world 上下文显式调用 `Flush`。**staging 不使用
  `PendingHierarchy`，也不提供 `Flush(storage)`**：它不是活的世界，没有观察者，只是 Merge 的
  来源，`Spark::SetParent(storage, ...)` 直接维护它的 `Hierarchy` 快照（见机制 5）。
- flush 是**整批原子**的：先按 `sequence` 对这批评令做一次只读校验、生成计划，只有全部指令都通过
  才把计划应用到 `Hierarchy`。校验阶段不写 `Hierarchy`、不写 root tag。
- 校验必须按 `sequence` 模拟整批的效果（前一条 `Place` 可能创建 `Hierarchy`，`Remove` 会摘掉并
  提升孩子），不能只拿当前提交态判断每条指令，否则无法处理「父节点和后继节点由同一批 pending 创建」
  这类引用。
- 任何一条校验失败：丢弃该上下文这一批**全部** `PendingHierarchy`，`Hierarchy` 和 root tag 保持
  原样，不做清理、回滚或补偿。失败单位是整批，不是单条。
- 校验通过后应用全部计划，再删除全部 `PendingHierarchy`。
- `Place` 发现提交态已经在目标位置时，不修改树，只删除指令；`Remove` 对没有 `Hierarchy` 的实体
  也是空操作。
- root tag 由 flush 维护：挂到父节点下就摘掉根标记，成为根就加上；删除实体/提升孩子同样处理。
- 正常编辑路径下，flush 是 manager 修改 `Hierarchy` 的唯一入口；唯一的生命周期兜底是实体销毁
  （见下）。组件事件 handler 只负责登记意图/分配顺序，不参与接入或摘出。

### 3. 查询自然只看到已提交状态

`PendingHierarchy` 不是 `Hierarchy`，层级读取只读提交态。未 flush 的修改不会出现在任何读取者
眼里：`TransformSystem`、编辑器和测试直接遍历 `HierarchyRootTag` / `firstChild` / `nextSibling`
看到的都是上一棵已提交的树。旧查询接口已删除。

**因此不需要“查询前必须 flush”的约定或断言**；查询和直接读组件天然就是一致的。flush 之后，新树
才整体生效。

### 4. 实体销毁的三条路径

manager 侧只有一份摘出 + 提升孩子的共享原语，`Flush` 和实体销毁兜底调用它；区别只在触发时机和由谁负责。直接
`Remove<Hierarchy>` 不经过 manager。

1. **`Remove<Hierarchy>` 直接删组件。** 调用方自己保证邻接、孩子和 root tag 都已安全更新。manager
   不监听 `Hierarchy` 的组件销毁事件，所以完全不介入。适用于明确知道自己改什么的调用方。
2. **先加 `PendingHierarchy{Remove}` 再 `Flush`，之后安全销毁实体。** 最常用的路径，可以批量合并成
   一次 flush。flush 用统一摘出原语删除 `Hierarchy` 和 `PendingHierarchy`，此后实体已不在树里。
   对本来就没有 `Hierarchy` 的实体加 `Remove` 是无害空操作，所以不必先查 `Has<Hierarchy>`。
3. **直接 `DestoryEntity`，manager 销毁事件兜底。** manager 在 `EntityEventBus::OnEntityDestory`
   里发现实体仍有提交态 `Hierarchy`，立即用同一份摘出原语摘掉并提升孩子。用于不想访问
   `Hierarchy` 的系统；这类系统销毁的实体通常本来就不带 `Hierarchy`。

第 3 条必须在组件销毁和实体真正销毁**之前**执行——`WorldContext::DestoryEntity` 现在正是先发
`OnEntityDestory`、再删组件、最后 `m_registry.destroy`。不能用排队事件，也不能挪到组件销毁之后。
它只处理提交态 `Hierarchy`；该实体自己的 `PendingHierarchy` 随实体一起消失，其他实体的 pending
若引用了它，flush 校验失败，整批 `PendingHierarchy` 被丢弃且 `Hierarchy` 不变。

### 5. 场景 Merge / 导入

场景 Merge / 导入属于契约③的直接修改例外：**导入方自己负责保证最终 `Hierarchy` 结构和 root tag**，
manager 不监听 `Hierarchy` 的构造/更新事件，也不替它补 tag 或校验。

- 通用的 `Merge` 只做组件复制和实体引用翻译，不理解 Hierarchy 语义；负责维护的是调用它的导入入口
  （`MergeScene`、`SpawnModel` 等）。
- **staging 不是活的世界，没有事件监听者，也不使用 `PendingHierarchy`。** 它只是 Merge 的来源：
  `Spark::SetParent(storage, ...)` 直接维护 staging 里的 `Hierarchy` 快照，产物是一份自洽的提交态数据；
  staging 里的 `Hierarchy` 必须已经自洽：`parent` 与 `firstChild` / 兄弟链表双向一致、兄弟顺序
  正确。Merge 翻译引用时会把指向批次外实体的引用置空，保证留在世界里的边两端都在批次内。
- `HierarchyRootTag` 不在场景文件里，manager 也不会替导入补；导入方必须在 Merge 后显式调用
  `SyncRootTags` 给批次里的根实体加上 tag、保证子节点没有 tag（`MergeScene`、`SpawnModel` 已接入）。
  后续再通过 `PendingHierarchy` + Flush 移动这些实体。
- 如果需要从外部数据导入（文件、网络、脚本），导入方负责校验；校验失败就不写入世界，不能把一份
  不自洽的 `Hierarchy` 交给查询和 `TransformSystem`。`SceneSerializer` 在进入 Merge 前校验 staging
  中的父子/兄弟双向一致、无环且所有节点都能从根到达；失败时场景保持原样。
- 因为 manager 不再监听 `Hierarchy` 的构造/更新事件，批次内暂时缺 tag 或边未补齐的中间状态不会被
  误当成一次正常修改处理。

---

## 三条必须写死的契约

**① flush 按 `PendingHierarchy` 的 sequence 顺序执行，`prevSibling == NullEntity` 固定为头插。**
sequence 是 manager 分配的、最后一次写入该 pending 的序号，flush 显式按它排序，不能依赖 entt
storage 的反向遍历顺序。

同一父节点下连续两次默认 `Place`（`prevSibling == NullEntity`）写入 A、B，按标记顺序执行、各自头插，结果仍是
**B 在前**（调用顺序的反序）。这是既定语义：延迟 flush 不改变头插法。`SpawnModel` 的图元排列会受此
影响；需要固定兄弟顺序的调用方必须显式给出 `prevSibling`。**这是主动选择，不是副作用。**

**② world 的修改只有显式 `Flush` 后才生效；flush 要么整批成功，要么整批丢弃。**
写 `PendingHierarchy` 只登记意图；flush 返回前，任何查询看到的都是旧树。`Flush` 不得在组件事件处理
过程中调用，调用方在完成修改后的适当时机调用。staging 不在这个世界编辑机制内（见契约③和机制 5）。
pending 可以跨帧保留——树始终是提交态，机制上不强制帧末清理；契约只要求在任何读者（tick、查询、
保存）之前 flush。校验失败时删除该 world 这一批全部 `PendingHierarchy`，不修改 `Hierarchy`。

**③ 直接修改 `Hierarchy` 是例外，由修改者保证正确。**
正常路径不直接写 `Hierarchy`。若调用方直接 `Add` / `Replace` / `Remove` `Hierarchy`（例如场景批量
导入），它必须在返回前自行保证整棵树自洽：`parent` 与 `firstChild` / 兄弟链表双向一致、兄弟顺序
正确、root tag 正确。manager 不会事后修复，也不会对这类修改做校验。直接修改不能与同一实体的
`PendingHierarchy` 并存。

---

## 收益

- 意图和提交态分成两个组件，查询天然只读提交态，不再出现半棵树。
- flush 具备失败原子性：校验失败不触碰 `Hierarchy`，不会留下半截结构。
- 不需要 `previous`、最早 kind 和合并规则；最后一次意图覆盖旧意图即可。
- 组件事件不再参与接链/摘链，接入只发生在 flush 一处。
- `Valid` 不再需要判断「还没接进去」：flush 只校验意图的引用和目标。
- 直接 `Add<Hierarchy>` 从第二条正常通路变成明确的自负正确性例外。

---

## 撤回的一个想法

曾考虑把 `Hierarchy` 的字段拆成「作者写的 `parent` / `prevSibling`」和「flush 算的 `firstChild` /
`nextSibling`」。不做——字段拆不开也限制不了作者。

现在拆的不是字段，是组件：`Hierarchy` 只留提交态，意图住在 `PendingHierarchy`。这样既能查询隔离，
也不需要作者理解哪些字段是派生的。

---

## 落地结果

删除：`IHierarchy` / `HierarchyManager` 的查询与修改接口（`Add` / `Remove` 一族、`SetParent` 两个
重载、`Patch`、`GetXxx` 等）、`Hierarchy` 的四个事件 handler、`RegisterEventOnEntityRemove<Hierarchy>()`、
旧的 `Valid` 及内部接入/摘出辅助函数。

新增：`PendingHierarchy`（`Place` / `Remove` 工厂）、`Flush` 事务、`sequence` 分配、`Spark::SetParent`
（staging / 明确的直接修改工具）、`SyncRootTags`（导入收尾）、实体销毁兜底。

调整：world 侧编辑直接写 `PendingHierarchy` 后 Flush；导入入口在 Merge 后显式同步 root tag；
`TransformSystem` / `Inspector` 直接遍历提交态链表。

测试：`HierarchyManagerTest` 覆盖序列、移动、删除提升、整批失败、非法 prev、成环、销毁兜底；
`MergeSceneTest` 覆盖 Merge 与导入 root tag。

## 实现约定

- `bool Flush()`：整批成功返回 true；失败记录日志、整批丢弃 `PendingHierarchy` 并返回 false。
- world 侧不再提供 `SetParent(entity, ...)` 包装；调用方直接写 `PendingHierarchy::Place` / `Remove`。
  `Spark::SetParent(storage, ...)` 仅供 staging / 明确自负正确性的直接修改使用，不维护 root tag。
- flush 的校验项：`sequence != 0`、`Place` 的 parent / prevSibling 在模拟后存在于层级
  中、prevSibling 的父节点等于 parent、无自引用/成环；`Remove` 对没有 `Hierarchy` 的实体是合法
  空操作。任一不满足整批失败。
- manager 不再订阅 `Hierarchy` 的组件事件；只订阅
  `EntityEventBus::OnEntityDestory`（销毁兜底）和 world 上 `PendingHierarchy` 的 Create / Updated
  （分配 sequence）。
- flush 内部直接写 `Hierarchy` storage、直接删 `PendingHierarchy`，不派发组件事件。

## 接口形态

- `IHierarchy` 只保留 `Flush()`；查询和修改 API 已删除，读取直接访问提交态组件。
- `Hierarchy` 本身不再声明组件事件；`PendingHierarchy` 只声明 Create / Updated。
