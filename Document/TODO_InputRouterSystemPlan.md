# InputRouterSystem 实施方案

> 目标：把输入事件的所有权、捕获判断和分发从 `InputSystem`/`GLFWCaptureSystem`
> 移到独立的 `InputRouterSystem`，输入捕获只做“平台事件 → 引擎事件 → 入队”，
> 路由系统统一决定事件交给谁。
>
> 本文是实现前的设计草案，已确认的关键决策会直接写在对应章节。

## 背景与目标

当前的输入链路是：

```
GLFW 回调
  -> GLFWCaptureSystem
     -> 查询 UIBaseSystem::WantCaptureMouse / WantCaptureKeyboard
     -> 按当前状态直接通过 InputEventBus 分流到 EditorUI 或 Editor
```

存在几个问题：

- 捕获层直接依赖 UI，并知道 Editor/Game 的消费地址；
- 捕获时机在 GLFW 回调里，分流和消费同步嵌套在 `PollEvents()` 中；
- 按下/释放没有归属状态，UI 捕获状态在交互途中变化可能导致按键卡住；
- 以后增加 Game/GameUI 或其他输入源时，捕获层会越来越复杂。

目标结构：

```
GLFW 回调
  -> GLFWCaptureSystem：只翻译成引擎事件，放入 WorldContext 的单例组件
  -> InputSystem：每帧 Tick 中驱动 PollEvents，并创建/持有该组件的实体
  -> InputRouterSystem：从 WorldContext 取得组件，按规则路由
        ├─> UI：EditorUI / GameUI
        └─> 场景 / 游戏：Editor / Game
```

队列是一个纯数据结构的 ECS 组件，全局唯一地挂在 `WorldContext` 的一个实体上。
`GLFWCaptureSystem` 和 `InputRouterSystem` 都通过 `WorldExecuteContext` 找到这个
组件，不相互调用，也不持有对方的引用。不做 Service。

`InputRouterSystem` 是独立系统，有自己的按键归属状态；它查询 `UIBaseSystem`
的捕获状态，但不把 UI 捕获判断下放给各个消费方。

## 非目标（本阶段不做）

- 不引入新的 `InputEventBus` 或新总线；
- 不给 `InputEventBus` 增加 `InputRouter` 之类的地址；
- 不做通用数据驱动的规则引擎，规则先用代码实现；
- 不做 `IInputCaptureProvider` 抽象，直接调用
  `UIBaseSystem::WantCaptureMouse/Keyboard`；
- 不做输入事件合并（队列保持无损，合并以后按事件类型单独设计）；
- 不做多线程输入队列，所有捕获、路由、消费都在同一线程；
- 不扩展引擎输入事件类型（完整键盘覆盖、文本输入等留到后续）。

## 总体职责边界

### InputSystem / InputCaptureSystem

只负责：

- 捕获 GLFW 回调；
- 把 GLFW 事件翻译成引擎的 `InputEvent`；
- 通过 `PollEvents()` 驱动 GLFW 事件；
- 把事件放入 WorldContext 中的单例队列组件；
- `InputSystem` 负责在 `InitInternal` 中创建承载这个组件的实体。

不再负责：

- 查询 `UIBaseSystem`；
- 判断 `WantCaptureMouse/Keyboard`；
- 选择 `InputBusId`；
- 直接调用 `InputEventBus`。

`InputSystem::Request()` 中的 `"UISystem"_hs` 可以移除，Input 模块不再依赖 UI 模块。

### InputRouterSystem

负责：

- 通过 `WorldExecuteContext::Current()` 取得全局唯一的输入事件队列组件，从里面取出事件；
- 维护每个目标、每个鼠标按键/键盘按键的 Owned（按下归属）状态；
- 查询 UI 捕获状态；
- 按规则把事件通过现有 `InputEventBus` 分发给
  `EditorUI`、`Editor`、`GameUI`、`Game`；
- 处理窗口关闭/缩放事件的广播；
- 清理失效的按键归属状态。

不负责：

- 平台输入翻译；
- 具体消费逻辑（相机、拾取、ImGui 控件）；
- 输入事件合并；
- 输入绑定/动作映射；
- 线程调度。

### EditorUI / EditorInputSystem

- `EditorUI` 继续把输入事件转换成 ImGui 事件；
- `EditorInputSystem` 继续处理编辑器相机、拾取等，不需要查询
  `WantCaptureMouse/Keyboard`；
- 两者都只监听 `InputEventBus` 上各自的地址。

## 事件队列设计

### 统一事件类型

在 `Feature/Input/InputEvent.h` 中增加：

```cpp
enum class InputEventType
{
    MouseButton,
    MouseCursorPos,
    MouseScroll,
    Keyboard,
    WindowClose,
    WindowResize,
};

struct InputEvent
{
    InputEventType type;
    eastl::variant<
        MouseButtonEvent,
        MouseCursorPosEvent,
        MouseScrollEvent,
        KeyboardEvent,
        WindowCloseEvent,
        WindowResizeEvent> data;
};
```

事件只保存引擎自己的类型，不保存 GLFW 的指针或原始结构。

### 队列组件

队列放在一个纯数据 ECS 组件里，全局唯一，挂在 `WorldContext` 的一个实体上。
不做接口，不做 Service：

```
Engine/Code/RunTime/Feature/Input/
    InputEventQueue.h
```

```cpp
namespace Spark::Input
{
    struct InputEventQueue
    {
        eastl::vector<InputEvent> m_events;
    };
}
```

组件内部直接使用动态分配的 `eastl::vector<InputEvent>`，不需要固定容量。

### 创建与生命周期

由 `InputSystem::InitInternal()` 创建承载实体并添加组件：

```cpp
auto& world = *WorldExecuteContext::Current();
m_eventQueueEntity = world.CreateEntity("InputEventQueue");
world.Add<InputEventQueue>(m_eventQueueEntity);
```

- 实体不挂 `Hierarchy`，因此不属于场景层级；`ClearScene()` 只销毁带
  `Hierarchy` 的实体，这个实体不会被打开/清空场景带走；
- `InputSystem::ShutdownInternal()` 中销毁该实体（或在世界销毁时一并清理）；
- 实体创建时 `WorldExecuteContext` 已由 `SparkEngine::SetUp()` 推入，并且
  GLFW 回调也在同一线程的引擎 Tick 中触发，所以回调里可以通过
  `WorldExecuteContext::Current()` 找到组件；
- 如果查询时上下文为空或组件不存在（例如初始化早期/关闭阶段），直接忽略该
  事件。

### 访问方式

`GLFWCaptureSystem` 的回调：

```cpp
auto* world = WorldExecuteContext::Current();
if (!world)
{
    return;
}
auto view = world->GetView<InputEventQueue>();
if (view.empty())
{
    return;
}
InputEventQueue& queue = world->Get<InputEventQueue>(*view.begin());
queue.m_events.push_back(eastl::move(event));
```

`InputRouterSystem` 在自己的 `OnTick` 中：

```cpp
auto* world = WorldExecuteContext::Current();
if (!world)
{
    return;
}
auto view = world->GetView<InputEventQueue>();
if (view.empty())
{
    return;
}
InputEventQueue& queue = world->Get<InputEventQueue>(*view.begin());

m_events.clear();
m_events.swap(queue.m_events);  // 帧级双缓冲，队列留给下一帧回调写入
// 路由 m_events 中的事件
```

`swap` 之后组件里的容器是空的，但保留容量；路由派发过程中即使某个消费者又
触发了 GLFW 回调（例如窗口缩放）并向组件写入新事件，也不会破坏当前正在遍历
的 `m_events`。下一帧再把新事件换出来。

- 组件全局唯一，靠“世界里只有一个 `InputEventQueue` 组件”这一约定保证；
- `GLFWCaptureSystem` 和 `InputRouterSystem` 都只访问这个组件；
- 任何系统都不持有其他系统引用，也不互相调用接口；
- `InputSystem` 不再需要对外暴露 `TakePendingEvents` 之类的转发方法。

### 队列语义

- 队列保持**无损**，第一版不合并事件；
- 保持事件到达顺序；
- 每帧一次排空；
- 不在 GLFW 回调里派发 EBus；
- 不区分线程，不需要锁或原子操作。

## InputRouterSystem 设计

### 位置与命名

建议放在 UI 模块：

```
Engine/Code/RunTime/Feature/UI/InputRouterSystem.h/.cpp
```

命名空间建议为 `Spark::UI`，类名 `InputRouterSystem`。

原因：

- 它直接依赖 `UIBaseSystem::WantCaptureMouse/Keyboard`，放在 UI 模块不需要
  在 Input 模块反向依赖 UI；
- `SparkUI` 增加对 `SparkInput` 的依赖，依赖方向为
  `SparkUI -> SparkInput`，`SparkInput` 仍然保持独立；
- 如果放在 Input 模块，`SparkInput` 就要依赖 UI，或者需要额外定义捕获状态
  接口，增加不必要的抽象。

已确认：路由系统放在 UI 模块。`SparkUI` 增加对 `SparkInput` 的依赖，
`SparkInput` 不反向依赖 UI。

### 状态

路由系统要保存的是“这次交互已经交给哪些场景目标”的归属状态。使用带位掩码
语义的 `InputOwner` 枚举，不再使用二维 bool 数组：

```cpp
enum class InputOwner : uint8_t
{
    None   = 0,
    Editor = 1u << 0,
    Game   = 1u << 1,
};
```

每个鼠标按键 / 键盘按键各维护一个归属掩码：

```cpp
eastl::array<InputOwner, 3> m_mouseOwner{};
eastl::array<InputOwner, static_cast<size_t>(Key::Count)> m_keyOwner{};
```

使用方式：

- 鼠标/键盘 Press 转发给某目标后，把该目标的位加入对应掩码；
- Release 时检查掩码中是否有该目标，有才转发并清掉该位；
- 鼠标 Move 时，只要该目标仍有任意 `m_mouseOwner` 位，就继续转发；
- 键盘 Repeat 时，检查 `m_keyOwner[key]` 中是否有该目标。

辅助操作建议封装成小函数：

```cpp
bool       HasOwner(InputOwner set, InputOwner target);
InputOwner AddOwner(InputOwner set, InputOwner target);
InputOwner RemoveOwner(InputOwner set, InputOwner target);
```

实现细节：

- `MouseButton` 的 Left/Right/Middle 共 3 个；
- 键盘需要能按 `Key` 枚举索引，可以给 `Key` 增加 `Count` 哨兵，或者使用
  `eastl::fixed_hash_set<Key>`；
- `InputOwner` 通过一个小的映射从 `InputBusId::Editor` / `InputBusId::Game`
  得到；
- `InputOwner` 只表达“这次按下归谁”，不要复用 `InputState`（Press/Release/Repeat）
  或 `InputMode`（修饰键）；
- 状态只在路由系统内部使用；
- `ShutdownInternal` 时清空。

### UI 捕获查询

每次事件到来时直接查询：

```cpp
auto* ui = Service<UI::UIBaseSystem>::Get();
const bool capturedMouse    = ui && ui->WantCaptureMouse();
const bool capturedKeyboard = ui && ui->WantCaptureKeyboard();
```

如果 UI 服务尚未注册（例如引擎初始化早期），按“未捕获”处理。

不缓存捕获状态；`EditorUI::WantCaptureMouse` 里“场景视口不算捕获”的逻辑
继续由 `EditorUI` 自己提供。

### 目标地址

沿用现有的 `InputEventBus` 地址，不增加新地址：

- UI 目标：`InputBusId::EditorUI`、`InputBusId::GameUI`
- 场景/游戏目标：`InputBusId::Editor`、`InputBusId::Game`

目标连接不存在时，`InputEventBus::Event` 本身就是空操作。

### 路由规则

`InputRouterSystem` 每个事件按下面规则处理。UI 目标通常应始终收到完整事件流；
场景/游戏目标按 UI 捕获状态和 Owned 状态决定。

> 本阶段（方案一）UI 目标尚未接入路由：`EditorUI` 仍由 `ImGui_ImplGlfw` 提供
> 输入，router 只把事件转发给 `Editor` / `Game`，避免重复输入。下表 UI 列是
> 后续移除 `ImGui_ImplGlfw` 输入回调后的目标行为。

| 事件 | UI 目标 | 场景 / 游戏目标 |
|---|---|---|
| 鼠标按下（Press/Repeat） | 始终收到 | UI 未捕获鼠标时收到，并在 `m_mouseOwner[button]` 中加入该目标位 |
| 鼠标释放（Release） | 始终收到 | 仅当 `m_mouseOwner[button]` 含该目标位时收到，并清除该位 |
| 鼠标移动 | 始终收到 | UI 未捕获鼠标，或该目标在 `m_mouseOwner` 中仍持有鼠标按键时收到 |
| 鼠标滚轮 | 始终收到 | UI 未捕获鼠标时收到 |
| 键盘按下（Press） | 始终收到 | UI 未捕获键盘时收到，并在 `m_keyOwner[key]` 中加入该目标位 |
| 键盘 Repeat | 始终收到 | 仅当 `m_keyOwner[key]` 含该目标位时收到 |
| 键盘释放（Release） | 始终收到 | 仅当 `m_keyOwner[key]` 含该目标位时收到，并清除该位 |
| 窗口关闭 / 缩放 | `InputEventBus::Broadcast` 给所有监听者，不做捕获过滤 | 同左 |

补充说明：

- **鼠标移动的 Owned 条件**：在场景里按下右键开始拖拽后，光标移动到 UI 上，
  场景侧仍应收到鼠标移动，直到右键释放；否则拖拽会中断，且重新回到场景时
  位置会跳变。
- **键盘 Repeat/Release 的 Owned 条件**：如果按下事件被 UI 捕获，场景目标
  从未收到 Press，就不应该收到 Repeat/Release；如果按下事件已经交给场景，
  即使中途 UI 获得键盘焦点，场景仍然会收到 Repeat/Release，从而能正确清理
  自己的按键状态。
- **鼠标释放的 Owned 条件**：当前实现是无条件把释放同时发给 UI 和 Editor；
  新实现更精确地只发给按下时收到事件的目标。这样 UI 中按下、移出、释放
  不会误触发场景侧的逻辑。
- UI 目标始终收到全部事件，是为了 ImGui 的悬停、焦点、弹窗、点击空白处等
  状态正确；即使 UI 当前没有捕获输入，也不能把事件从 UI 侧截掉。

### 窗口事件

`WindowCloseEvent` / `WindowResizeEvent` 也统一进入队列，由
`InputRouterSystem` 在排空时调用 `InputEventBus::Broadcast`。它们不参与
UI 捕获判断和 Owned 状态。

已确认：窗口事件也走队列，由 `InputRouterSystem` 排空时广播。目前没有窗口
事件监听者，晚一个 Tick 消费影响较小。

### Tick 顺序

当前顺序：

- `UIBaseSystem`：`TICK_FIRST`
- `InputSystem`：`TICK_INPUT`
- `EditorInputSystem`：`TICK_INPUT + 1`

加入路由系统后：

- `InputSystem`：`TICK_INPUT`（`PollEvents` 并入队）
- `InputRouterSystem`：`TICK_INPUT + 1`（排空队列并路由）
- `EditorInputSystem`：改为 `TICK_INPUT + 2`（消费本帧已路由的输入）
- `UIBaseSystem`：维持 `TICK_FIRST`

也就是：

```
UI NewFrame
  -> InputSystem: glfwPollEvents -> 入队
     -> InputRouterSystem: 取队列 -> 路由到 EditorUI / Editor
        -> EditorInputSystem: 用本帧输入更新相机等
           -> 渲染
```

`UI NewFrame()` 仍在输入捕获之前，所以 ImGui 消费输入仍落后一帧，和当前
行为一致；本方案不改变这一点。

已确认：`EditorInputSystem` 的 Tick order 从 `TICK_INPUT + 1` 调整为
`TICK_INPUT + 2`，确保路由先于其 Tick。

## 依赖与总线

- `GLFWCaptureSystem` 不再 `#include` UI，也不再使用 `InputEventBus`；
- `InputSystem::Request()` 移除 `"UISystem"_hs`；
- `InputEventBus` 的地址保持为 `EditorUI`、`Editor`、`GameUI`、`Game`；
- `InputRouterSystem` 是唯一使用 `InputEventBus` 做分发的输入侧系统；
- 原始输入队列不暴露到 EBus，其他系统无法截获或替换路由系统；
- `SparkUI` 新增对 `SparkInput` 的依赖（建议 `PRIVATE`）。

## 代码改动清单

### 新增

- `Engine/Code/RunTime/Feature/UI/InputRouterSystem.h`
- `Engine/Code/RunTime/Feature/UI/InputRouterSystem.cpp`
- 事件类型 `InputEvent` / `InputEventType`（可放在
  `Feature/Input/InputEvent.h`）

- `Feature/Input/InputEventQueue.h`
  - 纯数据 ECS 组件 `InputEventQueue`，内含 `eastl::vector<InputEvent>`
- `Feature/Input/GLFWCaptureSystem.cpp`
  - 删除 UI 捕获判断和 EBus 分流；
  - 所有回调改为翻译后通过队列组件 `Push`；
  - 窗口关闭/缩放也改为入队；
- `Feature/Input/InputSystem.h/.cpp`
  - 在 `InitInternal` 中创建队列实体和 `InputEventQueue` 组件；
  - 在 `ShutdownInternal` 中销毁该实体；
  - 移除 `"UISystem"_hs`；
  - 移除不再需要的 UI/EventBus 依赖和告警逻辑；
- `Feature/UI/CMakelists.txt`
  - 加入 `InputRouterSystem.cpp`
  - 链接 `SparkInput`
- `Engine/Code/RunTime/Engine.h/.cpp`
  - 持有并创建 `InputRouterSystem`
  - 不注入 `InputSystem&`；路由系统通过 `WorldExecuteContext` 取队列组件
- `Engine/Code/Editor/Input/EditorInput.h`
  - Tick order 调整为 `TICK_INPUT + 2`

### 不需要修改

- `EditorUI.h/.cpp`：现有 ImGui 事件转换保持不变；
- `EditorInputSystem` 的输入事件处理逻辑：仍然不判断 UI 捕获；
- `InputEventBus.h`：不增加新地址；
- `InputEvent.h` 中已有的事件结构。
- `SparkImGui` 的初始化逻辑：本阶段保留 `ImGui_ImplGlfw` 作为 UI 输入来源，
  后续再迁移到 router 统一喂输入（见下面共存问题）。

## 与现有 `ImGui_ImplGlfw` 的共存问题

这是本方案里必须先确认的一个前置问题。

**当前已经是两条路径同时向 `ImGuiIO` 送输入：**

1. `SparkImGui::InitInternal` 调用：

   ```cpp
   ImGui_ImplGlfw_InitForOther(window, true);
   ```

   `install_callbacks = true` 会让 ImGui 后端自己安装 GLFW 回调，直接调用
   `io.AddMouseButtonEvent` / `io.AddMousePosEvent` / `io.AddMouseWheelEvent` /
   `io.AddKeyEvent` / `io.AddInputCharacter`，并在回调里链式调用先前注册的
   InputSystem 回调。

2. `EditorUI` 通过 `InputEventBus` 收到引擎事件后，在 `OnMouseButtonEvent`、
   `OnMouseCursorPosEvent`、`OnMouseScrollEvent`、`OnKeyboardEvent` 里调用
   `ImGuiInput::To...` 并直接写入 `ImGuiIO`。

所以现在已经是**双重输入**：GLFW 事件先经 ImGui 后端直达 `ImGuiIO`，同时
InputSystem 捕获的同一事件在路由到 `EditorUI` 时又写入一次。当前表现为：

- 鼠标位置重复写入，值相同，通常无感；
- 鼠标按键/键盘重复 `AddKeyEvent`/`AddMouseButtonEvent`，ImGui 对相同状态
  多数会忽略；
- 鼠标滚轮 `AddMouseWheelEvent` 会累加，处于 UI 捕获状态下可能被放大；
- ImGui 的字符输入、完整键盘映射、焦点/光标进入等仍然只由
  `ImGui_ImplGlfw` 提供。

如果 `InputRouterSystem` 再把引擎事件发给 `EditorUI`，就会形成：

```text
GLFW 事件 -> ImGui_ImplGlfw 回调 -> io.Add...  (路径 1)
GLFW 事件 -> InputSystem 捕获 -> InputRouter -> EditorUI -> io.Add... (路径 2)
```

鼠标滚轮会被累加两次；鼠标移动、按键虽然同值重复提交在 ImGui 里多数会被
忽略，但事件流仍然重复。当前 engine 的键盘事件只覆盖少量按键，也没有字符
输入，如果直接移除 `ImGui_ImplGlfw` 会导致文本框、Enter、Backspace、快捷键
等失效。

因此不能简单地让 router 和 `ImGui_ImplGlfw` 同时给 ImGui 送输入。

可选方案：

1. **分阶段处理（已确认，本阶段采用）**
   - 本阶段 `InputRouterSystem` 只把事件路由给 `Editor` / `Game`（场景和游戏）；
   - `EditorUI` 继续由现有 `ImGui_ImplGlfw` 提供输入，router 暂时不向 UI 地址发事件；
   - 路由系统仍然查询 `WantCaptureMouse/Keyboard` 来决定场景/游戏是否收到事件；
   - 等后续补齐完整键盘事件和字符输入、去掉 `ImGui_ImplGlfw` 的输入回调后，再把
     `EditorUI` 纳入 router 的分发目标。
   - 这样本阶段不会出现输入重复，也不会破坏文本输入和快捷键。

2. **后续阶段目标**
   - 扩展引擎输入事件到完整键盘和文本输入；
   - `SparkImGui` 不再使用 `ImGui_ImplGlfw` 的输入回调（甚至去掉该后端）；
   - 由 router 统一把全部输入发给 `EditorUI`；
   - 届时 `EditorUI` 成为 `ImGuiIO` 的唯一输入来源，`ImGui_ImplGlfw` 仅保留或
     替换平台状态（DisplaySize/DeltaTime/光标/剪贴板）相关功能。

3. **不推荐**：router 向 UI 发事件，同时保留 `ImGui_ImplGlfw` 回调。
   - 会出现滚轮双倍等重复输入问题。

## 未在本阶段实现的内容

- **事件合并**：队列保持无损。未来如果要做，应作为独立的预处理策略，
  按事件类型分别决定：
  - 相邻的 `MouseCursorPos` 可能只保留最后一个，但不能跨过按下/释放；
  - `MouseScroll` 可能合并为总增量，但要考虑消费者是否依赖滚动次数；
  - `MouseButton`、`Keyboard`、窗口事件不能合并；
  - 不同消费者对轨迹、滚动步数的需求可能不同，因此不是统一规则。
- **输入状态快照**：以后可让路由系统维护鼠标位置、鼠标 delta、当前按下的
  按键/鼠标键，供消费者查询，避免每个系统自己维护状态。
- **显式输入占用**：例如编辑器 gizmo 拖拽、文本输入、弹窗独占输入，以后可以
  在 Owned 状态之外提供显式 Capture 接口。
- **窗口失焦清理**：当前没有窗口失焦事件；以后增加时应在路由系统中清空
  Owned 状态，并给对应目标补发释放或取消事件。
- **输入录制/回放**：队列结构准备好后，后续可以记录/回放 `InputEvent`。

## 验证计划

实现后至少验证：

- 编辑器 UI 面板内的点击、拖动、滚轮、键盘输入行为不回退；
- 场景内左键拾取、右键拖拽旋转、WASD/QE 移动正常；
- 在场景按下鼠标键后拖到 UI 上再释放，场景不会卡住按键状态；
- 在场景按下键盘键后 UI 获得焦点，释放后场景按键状态能正确清除；
- 窗口缩放/关闭事件仍能被现有逻辑正确感知；
- 输入事件按到达顺序进入队列并按顺序消费；
- 关闭/重启后队列和 Owned 状态没有残留。

当前没有针对 InputSystem/InputRouterSystem 的自动化测试；如果后续补测试，
可以用合成 `InputEvent` 验证路由规则和 Owned 配对，而不用启动 GLFW。
