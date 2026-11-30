# 虚拟声部（Virtual Voice）重新可闻后的播放相位实现语义技术报告

- 分析对象：SoLoud 音频引擎（本工作区 `0392-soloud-8-76f39a38`）
- 分支 / 基线提交：`task/392`，HEAD = `e82fd32`（"Flush to zero (FTZ) for ARM"）
- 报告范围：活动声部配额（active voice quota）下，虚拟声部被静音推进、暂停、淘汰三种状态的追踪方式；重新进入混音后首段 PCM 的时间位置；以及再次可闻时播放相位的续接语义
- 所有结论均可追溯到仓库内源码，引用格式为 `相对路径:行号`

---

## 1. 术语与两级声部层级

SoLoud 把"已经 `play()` 出来、句柄仍然有效"的声部与"本混音周期真正参与 PCM 生成"的声部分成两级管理：

| 层级 | 容量 | 数据结构 | 含义 |
|---|---|---|---|
| 虚拟声部（逻辑声部） | 硬上限 `VOICE_COUNT = 1024`（`include/soloud.h:89`） | `Soloud::mVoice[VOICE_COUNT]`，元素为 `AudioSourceInstance*`（`include/soloud.h:522`） | 所有存活声部，不论是否发声；`getVoiceCount()` 统计的就是这一层（`src/core/soloud_core_getters.cpp:94`） |
| 活动声部（混音配额） | 运行期可调，默认 `mMaxActiveVoices = 16`（`src/core/soloud.cpp:167`） | `Soloud::mActiveVoice[VOICE_COUNT]` + `mActiveVoiceCount`（`include/soloud.h:587-589`） | 每个混音周期被选中、真正分配重采样缓冲区并参与混音的声部；`getActiveVoiceCount()` 返回该计数（`src/core/soloud_core_getters.cpp:84`） |

关键事实：**活动声部数永远 ≤ 虚拟声部数**。一个声部可以一直存活在 `mVoice[]` 中，却在若干混音周期里不占用活动配额。配额通过 `setMaxActiveVoiceCount()` 调整，并同步重建重采样缓冲池（`src/core/soloud_core_setters.cpp:73-92`）。头文件注释明确指出："Busses and tickable inaudibles also count against this."（`include/soloud.h:505`）——总线与"必须计时"的静音声部同样消耗配额。

### 1.1 与相位相关的实例状态字段

每个 `AudioSourceInstance` 持有完整的播放游标（`include/soloud_audiosource.h:130-189`）：

| 字段 | 作用 | 相位语义 |
|---|---|---|
| `mSrcOffset` | 子采样播放头，20.12 定点（定点宏 `FIXPOINT_FRAC_BITS = 20`，`src/core/soloud.cpp:939`） | 重采样器的整数 + 分数相位，每输出一个采样前进 `step_fixed` |
| `mLeftoverSamples` | 上一混音周期未消费完的输出采样数 | 跨缓冲周期的输出侧余量 |
| `mResampleData[2]` | 重采样 ping-pong 缓冲对（各 `SAMPLE_GRANULARITY = 512` 采样，`include/soloud.h:86`） | 线性/CatmullRom 插值需要的"上一块"历史样本 |
| `mStreamTime` | 该流已经过的秒数（时钟） | 驱动推子（fader）调度 |
| `mStreamPosition` | 该流的内容播放位置（秒，按播放速率折算） | `getStreamPosition()` 的返回值（`src/core/soloud_core_getters.cpp:239-251`） |
| `mDelaySamples` | 起始/距离延迟剩余采样数 | 出声前的空白偏移 |
| `mCurrentChannelVolume[]` | 当前每声道实际音量（上一周期终值） | 音量斜坡起点，用于防点击 |

源侧游标（如 Wav 的 `WavInstance::mOffset`，`src/audiosource/wav/soloud_wav.cpp:44-62`）位于具体音源实例内部，由 `getAudio()` 推进，独立于重采样缓冲池存在。

---

## 2. 活动声部配额下的三种静音状态

### 2.1 状态标志位

`AudioSourceInstance::FLAGS`（`include/soloud_audiosource.h:105-125`）：

```cpp
PAUSED         = 4    // 显式暂停
INAUDIBLE      = 32   // 当前不可闻（音量低于阈值或被配额挤出）
INAUDIBLE_KILL = 64   // 不可闻时淘汰（销毁）
INAUDIBLE_TICK = 128  // 不可闻时仍要计时推进（默认关闭，即默认"暂停冻结"）
```

行为策略由 `setInaudibleBehavior(aMustTick, aKill)` 配置（音源级 `src/core/soloud_audiosource.cpp:332-343`；活动声部级 `src/core/soloud_core_setters.cpp:166-179`）。`AudioSource` 构造时 `mFlags = 0`（`src/core/soloud_audiosource.cpp:191`），因此**默认策略是两个标志都不带——不可闻即冻结暂停，恢复可闻后续播**。

在配额框架下，一个未被选中参与混音的存活声部对应三种互斥结局：

| 本报告用语 | 触发条件 | 标志组合 | 混音期处理 |
|---|---|---|---|
| **静音推进（tick）** | 不可闻且配置 `INAUDIBLE_TICK` | `INAUDIBLE \| INAUDIBLE_TICK` | 留在活动数组，走最小工作量的 tick 分支 |
| **暂停（freeze/pause）** | 不可闻、未配置 TICK 与 KILL（默认） | `INAUDIBLE`（无 TICK/KILL） | 移出活动数组，冻结一切源读取与重采样 |
| **淘汰（kill）** | 不可闻且配置 `INAUDIBLE_KILL`；或 1024 槽位耗尽 | `INAUDIBLE \| INAUDIBLE_KILL` → `stopVoice_internal()` | 实例被 `delete`，句柄失效，无恢复可言 |

### 2.2 不可闻判定与三态落点

`INAUDIBLE` 标志当前**只在 3D 音频路径置位**（全仓库仅 `src/core/soloud_core_3d.cpp` 写入）：

- 新建 `play3d()` / `play3dClocked()` 时，初始总音量 `< 0.01f` 即标记不可闻（`soloud_core_3d.cpp:414-427`、`489-502`）；
- 每帧 `update3dAudio()` 用 `< 0.001f` 阈值重新评估，低于阈值置 `INAUDIBLE`，高于阈值清 `INAUDIBLE`（`soloud_core_3d.cpp:344-357`）；
- 置位同时若带 `INAUDIBLE_KILL` 立即调用 `stopVoice_internal()`（淘汰态）。

### 2.3 配额选择算法 `calcActiveVoices_internal()`

每个混音周期在 `mix_internal()` 中，只要 `mActiveVoiceDirty` 为真就重算活动表（`src/core/soloud.cpp:2193-2194`）。算法（`src/core/soloud.cpp:1966-2053`）：

1. **候选收集 + must-live 前置**（`soloud.cpp:1978-1991`）：遍历所有存活声部，满足
   `!(flags & (INAUDIBLE | PAUSED)) || (flags & INAUDIBLE_TICK)`
   者进入候选。其中带 `INAUDIBLE_TICK` 的声部被交换到数组前部（`mustlive` 区间），保证优先占用配额——这正是文档所述"all voices flagged as must tick are selected first"（`docsrc/voicemanagement.mmd:33-36`）。总线实例构造时默认带 `PROTECTED | INAUDIBLE_TICK`（`src/core/soloud_bus.cpp:34`）。
2. **早退**：候选数 `candidates <= mMaxActiveVoices` 时全部保留，直接重映射缓冲后返回（`soloud.cpp:1994-2000`）。
3. **按响度部分快速排序**：候选超出配额时，对 `mustlive` 之后的声部按 `mOverallVolume` 做迭代式部分快排，截出最响的前 `mMaxActiveVoices` 个（`soloud.cpp:2002-2050`）。
4. 代码在 `soloud.cpp:2051` 留有 TODO："should the rest of the voices be flagged INAUDIBLE?"——即**被配额挤出的声部并不会被补上 `INAUDIBLE` 标志**，它们只是不在 `mActiveVoice[]` 前 `mActiveVoiceCount` 项中。这是配额挤出与 3D 静音两条路径的重要语义差异（见 §6.1）。

### 2.4 三种状态在混音期的实际处理

`mixBus_internal()` 对每个活动声部按标志二分（`src/core/soloud.cpp:1615-1911`）：

- **可闻分支**（`soloud.cpp:1618-1801`）：条件为非 `PAUSED` 且非 `INAUDIBLE`。完整执行延迟扣减 → ping-pong 换缓冲 → `getAudio()` 取源数据 → 流式滤波器 → 重采样器（point/linear/catmullrom）→ `panAndExpand()` 声像/声道展开与音量斜坡 → 结束自动停。
- **静音推进（tick）分支**（`soloud.cpp:1803-1910`）：条件为非 `PAUSED` 且 `INAUDIBLE && INAUDIBLE_TICK`。执行同源数据读取与**完全相同的 `mSrcOffset` 推进算术**（`soloud.cpp:1828-1903` 对比 `1651-1791`），但显式跳过两段：`// Skip filters`（`soloud.cpp:1867`）与 `// Skip resampler`（`soloud.cpp:1896`），也不调用 `panAndExpand()`，因此不向输出缓冲写入任何样本。源游标与子采样偏移仍按真实速率前进，滤波器状态则被冻结。
- **暂停态**：带 `PAUSED`，或带 `INAUDIBLE` 但无 `TICK` 的声部，在步骤 2.3 即被排除出活动表，`mixBus_internal()` 根本不会遍历到它——不读源、不推进 `mSrcOffset`、不消耗重采样缓冲。
- **淘汰态**：`stopVoice_internal()` 先摘除 `mVoice[]` 指针、清空它对重采样通道的所有权，再 `delete` 实例（`src/core/soloud_core_voiceops.cpp:116-138`）。

此外还有第二级淘汰：当 1024 个虚拟槽全部占满时，`findFreeVoice_internal()` 淘汰 `mPlayIndex` 最老的非 `PROTECTED` 声部给新声部让位（`src/core/soloud_core_getters.cpp:309-338`；文档说明见 `docsrc/concepts.mmd:64-67`）。

---

## 3. 重新入混后首段 PCM 的时间位置区分

"重新入混"指一个静音声部因音量恢复（3D 路径清除 `INAUDIBLE`，`soloud_core_3d.cpp:356`）或响度排序重新获胜，再次进入活动表并走到可闻分支。三种历史状态下，重新可闻后**第一段写入输出缓冲的 PCM** 对应不同的时间位置：

### 3.1 来自"暂停（freeze）"态——从冻结点原样续接

暂停期间源侧游标（如 `WavInstance::mOffset`）与 `mSrcOffset` 均原地不动。重新入混时，首个 `getAudio()` 块返回的就是冻结时刻之后紧接的 512 个源采样，首段输出 PCM 的内容时间位置 = 静音前最后一个消费采样的下一采样，**无跳过、无重复**。

时钟侧需要区分两个计数器（推子循环 `src/core/soloud.cpp:2130-2191`）：

- 显式 `PAUSED` 的声部被循环条件 `!(flags & PAUSED)` 整体跳过（`soloud.cpp:2132`），`mStreamTime` 与 `mStreamPosition` 一起冻结；
- 而仅因 3D 不可闻进入冻结的声部**没有 `PAUSED` 标志**，仍会进入该循环，`mStreamTime += buffertime` 与 `mStreamPosition += buffertime * mOverallRelativePlaySpeed` 照常前进（`soloud.cpp:2143-2144`）。也就是说，默认冻结策略下"墙钟/位置计数"与"实际解码位置"会产生分歧：`getStreamPosition()` 报告的时间继续走，但 PCM 内容停在原地。这是当前实现的固有语义，依赖流位置做逻辑判断的调用方需要注意。

### 3.2 来自"静音推进（tick）"态——从"当前时间点"续接，内容不补播

tick 期间 `getAudio()` 持续消耗源数据、`mSrcOffset` 按真实步进持续前进（`soloud.cpp:1842`、`1902`），只是结果不写入输出。因此重新可闻时，首段 PCM 对应该声部"假如一直可闻本来也会播到"的那个内容位置——静音期间的内容被**跳过而非缓存补播**。其 `mStreamTime`/`mStreamPosition` 与解码位置保持一致，时间位置在三种状态中最连贯。这适用于时序关键声源（如语音），文档示例 `classof74.setInaudibleBehavior(true, false)`（`docsrc/voicemanagement.mmd:20-24`）。

### 3.3 来自"淘汰（kill）"态——不存在重新可闻

淘汰即销毁，`isValidVoiceHandle()` 返回假（sanity 测试验证：`src/tools/sanity/sanity.cpp:852-864`）。没有实例、没有游标，也就没有"首段 PCM"。若声源仍在场景中，只能由应用层重新 `play3d()` 生成全新实例，从音源起点（或其初始偏移）重新开始，与旧实例无相位关系。

### 3.4 首段 PCM 的输出缓冲内偏移：`mDelaySamples`

无论从哪条路径恢复，可闻分支每周期先处理延迟（`soloud.cpp:1630-1649`）：若 `mDelaySamples > 0`，输出缓冲前部 `outofs` 个采样被 `memset` 清零，并扣减延迟计数；tick 分支同样扣减延迟（`soloud.cpp:1814-1826`），暂停态则延迟计数冻结。因此首段 PCM 在混音缓冲内的起点 = 恢复当刻剩余的 `mDelaySamples`（典型来源是 3D 距离延迟 `DISTANCE_DELAY`，见 `soloud_core_3d.cpp:380-395`、`play3dClocked()` 的时钟延迟 `soloud_core_3d.cpp:461-463`）。

### 3.5 阈值边界

- 恢复可闻的判定阈值：每帧 `update3dAudio()` 为 `mOverallVolume >= 0.001f`（`soloud_core_3d.cpp:344-356`）；
- 新建 3D 声部的初始判定阈值为 `0.01f`（`soloud_core_3d.cpp:414`、`489`）。两个阈值不同，意味着音量在 0.001–0.01 区间的已存在声部会被恢复，而同样音量的新建声部会被初始标记为不可闻。

---

## 4. 再次可闻时的相位如何续接

相位续接由"实例字段存活 + 重采样缓冲池重映射"两套机制共同保证。

### 4.1 重采样缓冲的回收与再分配

重采样缓冲是大小为 `mMaxActiveVoices` 的**共享池**，而非每实例自带：初始化在 `postinit_internal()`（`src/core/soloud.cpp:602-609`），配额变更时在 `setMaxActiveVoiceCount()` 重建（`soloud_core_setters.cpp:79-88`）。所有权由 `mResampleDataOwner[]` 记录。

`mapResampleBuffers_internal()`（`src/core/soloud.cpp:1914-1964`）在每次活动表重算后执行：

1. 标记当前仍有活动声部引用的通道为 live；
2. 对失去 owner 的"死通道"，把原 owner 实例的 `mResampleData[0/1]` 指针置空并解除所有权（`soloud.cpp:1932-1940`）——**被挤出配额的暂停态声部在此交出缓冲，但其实例与 `mSrcOffset` 等字段保留在 `mVoice[]` 中**；
3. 对进入活动表却没有通道的声部，分配一个空闲通道并把两个缓冲**清零**（`soloud.cpp:1956-1960`）：

```cpp
mResampleDataOwner[found]->mResampleData[0] = mResampleData[found * 2 + 0];
mResampleDataOwner[found]->mResampleData[1] = mResampleData[found * 2 + 1];
memset(...mResampleData[0], 0, sizeof(float) * SAMPLE_GRANULARITY * MAX_CHANNELS);
memset(...mResampleData[1], 0, ...);
```

### 4.2 各状态的相位续接语义

**（a）暂停态恢复——整数相位无损，分数相位与插值历史复位**

- 实例未销毁，`mSrcOffset`（含 12 位分数部分）、`mLeftoverSamples`、源侧 `mOffset` 全部保留；
- 但持有的重采样缓冲已被回收并在重新分配时清零。恢复后第一个 512 采样块到来前，线性/CatmullRom 重采样器所依赖的"上一块"历史为零：
  - 线性插值 `resample_linear()` 在块首用 `aSrc1[SAMPLE_GRANULARITY - 1]` 作为前一样本（`src/core/soloud.cpp:1024`），该值为 0；
  - CatmullRom 需要前 3 个历史样本（`soloud.cpp:970-999`），块首若干样本同样读到零历史；
- 同时 `mSrcOffset` 在新块装载时按统一规则相对块边界回退（`soloud.cpp:1689-1698`），源数据块本身从冻结点连续读取。因此**源序列不丢不重，子采样分数相位在块边界处延续，但插值滤波器的瞬态被清零**——表现为恢复瞬间最多数个采样的轻微边缘效应，点采样（`RESAMPLER_POINT`）不使用历史缓冲，不受影响。

**（b）tick 态恢复——全相位无缝续接**

tick 声部始终占用活动配额（must-live 前置，§2.3），其 `mResampleData[]` 从不被回收，ping-pong 历史、`mSrcOffset`、`mLeftoverSamples` 与源游标全程连续维护。恢复可闻只是从 tick 分支切回可闻分支（同时恢复滤波器与 `panAndExpand()`），重采样相位、插值历史完全无缝。唯一被冻结的是每流滤波器链（tick 分支跳过 `mFilter[j]->filter()`，`soloud.cpp:1867` 注释 "Skip filters"），恢复后滤波器从旧状态继续。

**（c）淘汰态——无相位续接**

实例连同全部游标被 `delete`（`soloud_core_voiceops.cpp:136`），新 `play()` 产生的实例在构造函数中把 `mSrcOffset = 0`、`mLeftoverSamples = 0`、`mResampleData[0/1] = 0`、`mStreamTime/Position = 0`（`src/core/soloud_audiosource.cpp:98-102`、`122-123`），相位从零开始。

### 4.3 防点击的音量斜坡

重新入混的首段 PCM 不会以满幅突然接入。`panAndExpand()` 每周期以实例保存的 `mCurrentChannelVolume[]` 为起点、以目标 `mChannelVolume[] * mOverallVolume` 为终点，按 `1/aSamplesToRead` 的每采样增量做线性斜坡（`src/core/soloud.cpp:1064-1069`），周期末把终值写回 `mCurrentChannelVolume`（`soloud.cpp:1598-1599`）。暂停期间 `updateVoiceVolume_internal()` 还会把当前声道音量直接对齐到目标值（`soloud_core_voiceops.cpp:153-160`），使恢复时的斜坡从静音/低音量平滑爬升，掩盖 §4.2(a) 的边缘瞬态。

### 4.4 已知边界情形

- **`mLeftoverSamples` 与清零缓冲的组合**：若声部被挤出配额时留有非零 `mLeftoverSamples`，重新入混时新缓冲已清零而余量计数仍在；可闻分支在 `mLeftoverSamples != 0` 时直接把它清零并跳过首次取数（`soloud.cpp:1717-1720`），相当于丢弃这部分输出侧余量。实际影响受余量产生条件（单周期输出超额，`soloud.cpp:1738-1742`）限制，通常为零或极小。
- **配额溢出不打 `INAUDIBLE` 标志**（§2.3 第 4 点，`soloud.cpp:2051` TODO）：被响度排序挤出的非 3D 声部，其标志位与"可闻"声部无异，仅靠活动表位置排除。它们的缓冲回收依赖 `mapResampleBuffers_internal()` 的所有权检测而非标志判断，功能正确，但语义上与 3D 静音声部不统一。
- **must-live 占满配额**：若 `INAUDIBLE_TICK` 声部数 ≥ `mMaxActiveVoices`，函数静默返回、不做响度排序（`soloud.cpp:2004-2011`），此时普通可闻声部可能拿不到配额。

---

## 5. 三态 × 相位续接对照速查

| 维度 | 静音推进 tick | 暂停 freeze（默认） | 淘汰 kill |
|---|---|---|---|
| 标志 | `INAUDIBLE\|INAUDIBLE_TICK` | `INAUDIBLE`（无 TICK/KILL）或 `PAUSED` | `INAUDIBLE\|INAUDIBLE_KILL` → 销毁 |
| 是否占活动配额 | 是（must-live 优先，`soloud.cpp:1984-1989`） | 否（候选阶段排除，`soloud.cpp:1980`） | 否（实例不存在） |
| `getAudio()` 源读取 | 持续（`soloud.cpp:1842`） | 冻结 | — |
| `mSrcOffset` 推进 | 持续（`soloud.cpp:1902`） | 冻结 | — |
| 重采样缓冲 | 保留，历史连续 | 回收并在恢复时清零（`soloud.cpp:1959-1960`） | 释放 |
| 滤波器 | 跳过、状态冻结（`soloud.cpp:1867`） | 不执行 | — |
| `mStreamTime/Position` | 前进，与解码一致 | `PAUSED` 全冻结；仅 3D 不可闻时计数器仍前进（`soloud.cpp:2132-2144`） | — |
| 首段 PCM 时间位置 | 当前应播位置（静音段跳过） | 冻结点下一采样（不丢不重） | 不存在；重播从 0 开始 |
| 相位续接质量 | 无缝 | 整数相位无损、插值历史清零的块边界瞬态，经音量斜坡掩盖 | 无续接 |
| 句柄有效性 | 有效 | 有效 | 失效（sanity: `sanity.cpp:856,863`） |

---

## 6. 调用链追溯索引

| 环节 | 入口 | 关键实现 |
|---|---|---|
| 声部创建 | `Soloud::play()` | `src/core/soloud_core_basicops.cpp:32-110` |
| 槽位耗尽淘汰 | `findFreeVoice_internal()` | `src/core/soloud_core_getters.cpp:309-338` |
| 不可闻置位/清除 | `update3dAudio()`、`play3d()`、`play3dClocked()` | `src/core/soloud_core_3d.cpp:344-357, 414-427, 489-502` |
| 行为策略配置 | `setInaudibleBehavior()` | `src/core/soloud_audiosource.cpp:332-343`；`src/core/soloud_core_setters.cpp:166-179` |
| 活动表重算 | `calcActiveVoices_internal()` | `src/core/soloud.cpp:1966-2053` |
| 缓冲池重映射 | `mapResampleBuffers_internal()` | `src/core/soloud.cpp:1914-1964` |
| 混音主循环 | `mix_internal()` → `mixBus_internal()` | `src/core/soloud.cpp:2055-2252`、`1602-1912` |
| 可闻分支 | 同函数 | `src/core/soloud.cpp:1618-1801` |
| tick 分支 | 同函数 | `src/core/soloud.cpp:1803-1910` |
| 重采样相位运算 | `resample_linear/point/catmullrom()` | `src/core/soloud.cpp:953-1051` |
| 音量防点击斜坡 | `panAndExpand()` | `src/core/soloud.cpp:1053-1069, 1598-1599` |
| 时钟/位置推进 | 推子循环 | `src/core/soloud.cpp:2130-2191` |
| 淘汰执行 | `stopVoice_internal()` | `src/core/soloud_core_voiceops.cpp:116-138` |
| 行为回归测试 | sanity 工具 | `src/tools/sanity/sanity.cpp:845-886` |
| 设计文档 | 官方手册 | `docsrc/voicemanagement.mmd:1-65`、`docsrc/concepts.mmd:69-86` |

---

## 7. 结论

1. SoLoud 用 1024 槽位的虚拟声部表与默认 16 路的活动配额两级结构支撑"千人混音"；配额内通过响度部分快排决定谁发声，`INAUDIBLE_TICK` 声部与总线享受 must-live 优先权。
2. 静音声部的三种归宿——**静音推进、暂停、淘汰**——分别由 `INAUDIBLE_TICK`、无标志默认冻结、`INAUDIBLE_KILL`（及槽位耗尽淘汰）表达，前两者保留实例与播放游标，淘汰者彻底销毁。
3. 重新入混后的首段 PCM：暂停态从冻结点原样续接（内容不丢不重，但插值历史缓冲被清零）；tick 态从当前时间点续接（静音内容跳过、相位无缝）；淘汰态无恢复语义。`mDelaySamples` 决定首段 PCM 在输出缓冲内的起始偏移。
4. 相位续接的核心是：实例字段（`mSrcOffset` 分数相位、源游标、余量）独立于可回收的重采样缓冲池存活；缓冲再分配时清零只影响插值器的块边界历史瞬态，并由 `panAndExpand()` 的每采样音量斜坡掩盖。
5. 需在工程上留意的两处实现现状：配额挤出不写 `INAUDIBLE` 标志（`soloud.cpp:2051` TODO），以及默认冻结策略下非暂停的不可闻声部 `mStreamTime/Position` 仍随墙钟前进、与实际解码位置暂时偏离。
