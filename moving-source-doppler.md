# 移动声源的传播延时与多普勒 —— SoLoud 源码分析报告

> 分析对象：本仓库 SoLoud 音频引擎（分支 `task/374`）
> 核心文件：`src/core/soloud_core_3d.cpp`、`src/core/soloud.cpp`、`src/core/soloud_core_voiceops.cpp`、`include/soloud_audiosource.h`
> 分析方法：只依据源码实际的向量定义与运算做推导，不依赖外部资料的符号约定。文档 `docsrc/concepts3d.mmd:98` 自称遵循 OpenAL 1.1 公式，但本文所有结论均以代码为准重新核验。

---

## 1. 结论速览

SoLoud 对“移动声源”实现了**两条相互独立、数据来源不同、时间语义不同**的机制，二者在源码中没有任何耦合：

| 机制 | 物理对应 | 实现载体 | 计算时机 | 时间特性 |
|---|---|---|---|---|
| **传播延时**（首个可闻样点） | 声波从声源位置传播到监听器所需时间 | `mDelaySamples`（混音时跳过的输出样点数） | 仅在 `play3d()` / `play3dClocked()` 触发时计算**一次** | 一次性起始偏移，之后逐缓冲递减 |
| **多普勒**（稳态音高） | 相对径向运动造成的频率比 | `mDopplerValue` → 重采样步进 | 每次应用调用 `update3dAudio()` 时**逐帧重算** | 分段恒定的播放速率乘子 |

关键判断：

1. **传播延时只在发声瞬间按初始距离“快照”一次**，声源之后如何移动都不会再改变这个延时；引擎**没有**求解移动声源的推迟时间（retarded time）方程。
2. **多普勒只取决于速度在“声源—监听器”单位向量上的投影**，距离的绝对值在公式中被归一化消去——距离大小本身不影响音高，只影响方向、衰减与声像。
3. 两条机制共用声速 `m3dSoundSpeed`（默认 `343.3f`，`src/core/soloud.cpp:166`），但一个做除法（延时 ∝ 1/c），一个做速度比（D 取决于 v/c）。
4. 多普勒公式只对径向速度做**上界钳制**（`MIN`），没有下界钳制；存在重合点退化、分母趋零、混音步进溢出归零等多个可判别的极限情况（见第 5 节）。

---

## 2. 数据通路总览

### 2.1 每声源 3D 数据

`AudioSourceInstance3dData`（`include/soloud_audiosource.h:51-99`）持有：

- `m3dPosition[3]` / `m3dVelocity[3]`：声源位置与速度（应用层通过 `set3dSourceParameters()` 等写入，`soloud_core_3d.cpp:577-607`）；
- `m3dDopplerFactor`：多普勒强度因子，默认 `1.0f`（`soloud_audiosource.cpp:34,58`）；
- `mDopplerValue`：每帧算出的**采样率乘子**（注释原文 “Doppler sample rate multiplier”，`soloud_audiosource.h:89-90`），构造时为 0、`init()` 时置 1.0。

监听器一侧的位置/速度存于 `Soloud::m3dPosition / m3dVelocity`（`soloud.cpp:154-165`），声速存于 `m3dSoundSpeed`。

### 2.2 两条通路

```
                       play3d() 触发瞬间
  初始距离 d0 ──floor(d0/c·fs)──► mDelaySamples ──► 混音时跳过 N0 个输出样点（传播延时，一次性）
  DISTANCE_DELAY 标志关闭时此路为 0

  应用每帧: set3dSource/Listener 参数 → update3dAudio()
                                       │
                  doppler(): doppler() 算出 mDopplerValue
                                       │
        updateVoiceRelativePlaySpeed_internal():
          mOverallRelativePlaySpeed = mDopplerValue × mSetRelativePlaySpeed
          mSamplerate = mBaseSamplerate × mOverallRelativePlaySpeed   （多普勒，逐帧）
                                       │
                  mixBus_internal(): step = mSamplerate / 设备采样率 → 重采样
```

- 多普勒写入播放速率：`src/core/soloud_core_voiceops.cpp:140-146`；
- 延时在混音循环中被消费：`src/core/soloud.cpp:1630-1649`（正常通路）与 `1814-1826`（不可闻但需 tick 的通路）。

---

## 3. 同一监听器轨迹下，分开推导首个可闻样点与稳态音高

### 3.1 统一场景与符号

设世界坐标系下（`LISTENER_RELATIVE` 未置位时，`soloud_core_3d.cpp:240-243` 会先做 `pos = 声源位置 − 监听器位置`）：

- 监听器轨迹 `L(t)`，速度 `v_L(t) = dL/dt`；
- 声源轨迹 `S(t)`，速度 `v_S(t) = dS/dt`；
- 相对位置向量 `Δ(t) = S(t) − L(t)`，距离 `d(t) = |Δ(t)|`，单位方向 `û(t) = Δ(t)/d(t)`（由监听器指向声源）；
- 声速 `c = m3dSoundSpeed`（默认 343.3 m/s，单位约定为米），多普勒因子 `f`，设备采样率 `fs = mSamplerate`；
- 声源在 `t = 0` 时刻经 `play3d()` 播放，初始距离 `d₀ = d(0)`。

**同一条 `L(t)`、`S(t)` 轨迹同时喂给两条通路，但读取的物理量与时刻不同**，下面分别推导。

### 3.2 首个可闻样点（传播延时通路）

源码（`soloud_core_3d.cpp:380-395`）：

```cpp
int samples = 0;
if (aSound.mFlags & AudioSource::DISTANCE_DELAY)
{
    vec3 pos; /* 填入 aPosX..aPosZ，必要时减去监听器位置 */
    ...
    float dist = pos.mag();
    samples += (int)floor((dist / m3dSoundSpeed) * mSamplerate);
}
...
setDelaySamples(h, samples);   // line 431
```

**推导**：发声瞬间，声源与监听器相距 `d₀`，声波以 `c` 传播，到达监听器的时间为

```
τ₀ = d₀ / c
```

引擎把它换算成**输出（设备）采样率**下的样点数并向下取整：

```
N₀ = floor(τ₀ · fs) = floor( d₀ / c · fs )
```

`mDelaySamples` 在混音时如何变成“首个可闻样点”（`soloud.cpp:1630-1649`）：

- 若本缓冲长度 `< mDelaySamples`，整段缓冲清零输出，`mDelaySamples -= 缓冲长度`；
- 否则输出偏移 `outofs = mDelaySamples`，前 `outofs` 个样点 `memset` 清零，随后才开始真正混入该声源，`mDelaySamples` 置 0。

因此，该声源在输出流中的**第一个非零样点下标就是 `N₀`**，即首个可闻时刻

```
t_audible = N₀ / fs ≈ d₀ / c
```

**该通路的三条本质特征**：

1. **一次性**：`mDelaySamples` 只在 `play3d()` 里赋值一次。之后应用每帧调用 `set3dSourcePosition()` / `update3dAudio()` 改变 `d(t)`，都不会再触碰该计数器，它只随混音输出单调递减到 0。声源飞驰而过也不会让已经排上的声音“提前/延后”。
2. **静态模型**：严格的移动声源传播问题应解推迟时间方程 `|S(τ) − L(t)| = c(t − τ)`，引擎并不求解，而是直接套用静态距离公式 `d₀/c`。这是工程近似，不是物理仿真。
3. **默认关闭**：由 `AudioSource::DISTANCE_DELAY`（位 32，`soloud_audiosource.h:221-222`）控制，需 `set3dDistanceDelay(true)`（`soloud_audiosource.cpp:309-319`）才启用。文档 `concepts3d.mmd:106-109` 也说明多数游戏不模拟它，以免被听成故障。

### 3.3 稳态音高（多普勒通路）

源码（`soloud_core_3d.cpp:143-154`）：

```cpp
float doppler(vec3 aDeltaPos, const vec3 &aSrcVel, const vec3 &aDstVel,
              float aFactor, float aSoundSpeed)
{
    float deltamag = aDeltaPos.mag();
    if (deltamag == 0) return 1.0f;                       // 重合退化
    float vls = aDeltaPos.dot(aDstVel) / deltamag;       // 监听器速度径向投影
    float vss = aDeltaPos.dot(aSrcVel) / deltamag;       // 声源速度径向投影
    float maxspeed = aSoundSpeed / aFactor;
    vss = MIN(vss, maxspeed);                            // 只有上界钳制
    vls = MIN(vls, maxspeed);
    return (aSoundSpeed - aFactor * vls) / (aSoundSpeed - aFactor * vss);
}
```

调用点（`soloud_core_3d.cpp:277`）在每次 `update3dAudio()` 中执行：

```cpp
v->mDopplerValue = doppler(pos, vel, lvel, v->m3dDopplerFactor, m3dSoundSpeed);
```

**推导**：注意 `aDeltaPos` 就是 `Δ = S − L`（由监听器指向声源）。两个点积除以模长，等于把速度投影到单位方向 `û` 上：

```
v_ss = û · v_S        （声源速度在“监听器→声源”方向上的径向分量）
v_ls = û · v_L        （监听器速度在同一方向上的径向分量）
```

于是第 `k` 帧（应用在 `t_k` 时刻调用 `update3dAudio()`）的音高乘子为

```
        c − f · v_ls(t_k)
D(t_k) = ───────────────────
        c − f · v_ss(t_k)
```

这个 `D` 如何变成听到的音高（`soloud_core_voiceops.cpp:144-145`）：

```cpp
mOverallRelativePlaySpeed = mDopplerValue * mSetRelativePlaySpeed;
mSamplerate = mBaseSamplerate * mOverallRelativePlaySpeed;
```

混音时（`soloud.cpp:1623-1627`）`step = mSamplerate / 设备采样率`，重采样器按该步进取源数据。因此对基频 `f₀` 的素材：

```
听到的频率 f_hear(t_k) = D(t_k) · f₀
```

**“稳态”的含义与离散化**：`mDopplerValue` 仅在应用调用 `update3dAudio()` 时刷新（典型每帧一次，如 60 Hz），两次刷新之间 `step` 恒定，所以音高是**分段恒定的阶梯**，而非连续滑动；步进再经定点化 `step_fixed = floor(step · 2^20)`（`FIXPOINT_FRAC_BITS = 20`，`soloud.cpp:939-940,1627`）引入第二层量化。

### 3.4 符号约定的代码级核验（重要）

公式本身的代数没有歧义，但**速度符号是否符合物理直觉，取决于喂进来的速度方向**。用代码自己的向量 `Δ = S − L`（指向声源）做一维核验，令 `f = 1`、监听器静止（`v_ls = 0`）：

- 声源位于监听器 `+x` 方向，若按物理真实速度“朝监听器运动”，即 `v_S = −u·x̂`，则 `v_ss = −u`，得

  ```
  D = c / (c + u) < 1        // 代码输出：降调
  ```

  这与教科书“接近应升调”相反。
- 本引擎自带 demo `demos/megademo/3dtest.cpp:90-105` 喂入的速度是**反向差分**：

  ```cpp
  float tickd = tick - 0.1f;
  orbitxv = sin(tickd)*50 - sin(tick)*50;   // = p(t−0.1) − p(t) = −(真实速度)·0.1
  ```

  即应用层主动把速度取反后再传入。反向输入下接近声源给出 `v_ss = +u`，于是

  ```
  D = c / (c − u) > 1        // 升调，与教科书 f_hear = f₀·c/(c−u) 一致
  ```

**判别结论**：源码公式与 OpenAL 1.1 文档声称一致，但其投影基准向量是“监听器→声源（LS）”。若应用按真实世界速度（米/秒、方向真实）填参，听到的升降调方向与教科书相反；引擎 demo 用“过去位置减当前位置”的反向速度来补偿。集成方必须二选一地保持约定一致，不能把真实速度直接喂入又期待教科书方向的音高。

### 3.5 为什么两者必须分开推导

| 比较维度 | 首个可闻样点 `N₀` | 稳态音高 `D(t_k)` |
|---|---|---|
| 代码入口 | `play3d()` 内联计算 | `update3dAudio()` → `doppler()` |
| 依赖的轨迹量 | 仅 `t=0` 的距离标量 `d₀` | 每帧的单位方向 `û(t_k)` 与两个速度向量 |
| 距离的角色 | 正比于距离 `d₀` | 距离模长被 `dot/|Δ|` 归一化消去，**只剩方向** |
| 速度的角色 | 完全不参与 | 仅径向（投影）分量参与 |
| 声速的角色 | `τ₀ = d₀/c`，线性反比 | 以 `v/c` 形式进入比值 |
| 时间特性 | 一次性、不可逆、随输出递减 | 逐帧可重算、可正反向变化 |
| 量化方式 | `floor()` 为整数输出样点 | 浮点比值 → 20 位定点步进 |
| 开关 | 默认关（`DISTANCE_DELAY`） | 默认开（速度为 0 时自然退化为 D=1） |

同一条监听器/声源轨迹，在 `t=0` 被截取一个静态距离决定“何时开始听见”，在每个 `t_k` 又被提取方向与径向速度决定“听见什么音高”。这就是必须分开推导的根本原因。

---

## 4. 声速、相对速度、距离更新三因素影响比较

### 4.1 声速 `c`（`set3dSoundSpeed()`，`soloud_core_3d.cpp:513-519`）

`set3dSoundSpeed()` 拒绝 `aSpeed <= 0`（返回 `INVALID_PARAMETER`），故 `c` 恒正。

- **对传播延时**：`N₀ = floor(d₀·fs/c)`，与 `c` 成反比。`c` 越大（如水中 1497 m/s），同样距离的起始延时越短。
- **对多普勒**：`c` 同时出现在分子分母，真正起作用的是无量纲比 `v/c`。`c → ∞` 时 `D → 1`，多普勒效应消失（信号瞬时到达的世界里没有多普勒）；调小 `c` 会同等放大所有径向速度的多普勒效应。
- 钳制阈值 `maxspeed = c/f` 也随 `c` 线性变化。

### 4.2 相对（径向）速度

- **只进入多普勒，不进入起始延时**。`play3d()` 计算 `N₀` 时根本不读速度字段。
- 只有**径向分量**起作用：`v_ss = û·v_S`、`v_ls = û·v_L`。纯切向运动（速度与 `Δ` 垂直）点积为 0，对音高无贡献——尽管此时径向速度正在快速变化，下一帧就会产生明显扫频。
- 两个速度是**分别投影、各自成项**的，引擎不显式计算相对速度 `v_S − v_L`；等价地，径向接近速度 = `v_ss − v_ls`（在同一 `û` 基底下）。
- 应用层速度通常由位置差分得到（参见 3dtest.cpp），差分间隔与缩放由应用决定，引擎不做平滑，帧率抖动会直接调制音高。

### 4.3 距离更新（应用每帧 `set3dSourcePosition()` + `update3dAudio()`）

- **对传播延时无影响**：`mDelaySamples` 一经设定不再因位置更新而改变（见 3.2）。距离更新无法纠正发声后声源运动带来的传播时间变化。
- **对多普勒是间接影响**：`doppler()` 中距离以 `dot/|Δ|` 出现，**距离翻倍但方向与速度不变时 `D` 完全不变**。距离更新通过改变单位方向 `û` 来改变速度投影，从而影响音高；在直线径向运动中方向恒定，距离再怎么变音高乘子也恒定（速度不变的前提下）。
- 距离更新同时驱动**衰减**（`attenuateInvDistance/Linear/Exponential`，`soloud_core_3d.cpp:156-175,247-270`）与**声像**（`pos` 经视阵旋转归一化后与扬声器向量点积，`280-298`），这两条与多普勒共用同一次位置更新，但相互独立。
- 重合判据 `deltamag == 0` 是精确浮点比较（见第 5 节），距离更新到几乎重合但不为 0 时不会触发退化分支，只会得到数值上极小的分母风险。

### 4.4 三因素对照表

| 因素变化 | 首个可闻样点 `N₀` | 稳态音高 `D` | 备注 |
|---|---|---|---|
| `c` 增大 | 减小（∝ 1/c） | 向 1 收敛（效应减弱） | 同时抬高速度钳制阈值 |
| 径向接近速度增大 | 不变 | 按约定方向远离 1（升/降调取决于速度符号约定） | 切向分量无效 |
| 距离增大、方向速度不变 | 仅在重新 `play3d` 时才增大 | **不变** | 模长被归一化消去 |
| 仅方向改变（距离不变） | 不变 | 因投影改变而变 | 圆周运动即此类 |
| `f`（多普勒因子）增大 | 不变 | 效应增强，且 `c/f` 钳制阈值降低 | `f=0` 时 D≡1（见 5.4） |
| 不置 `DISTANCE_DELAY` | 恒为 0 | 不受影响 | 两机制开关互不干扰 |

---

## 5. 极限情况判别

以下逐条给出源码中真实存在的边界条件、触发判据与后果。

### 5.1 声源与监听器重合：`deltamag == 0`

- 判据：`soloud_core_3d.cpp:146-147` 精确浮点相等比较。
- 行为：直接 `return 1.0f`，该帧多普勒关闭，避免除零。
- 注意：这是**精确零**判据。距离为极小非零值时走正常公式，`dot/deltamag` 仍可能放大浮点误差；应用层若让声源“穿过”监听器，方向向量 `û` 会在重合点附近发生 180° 翻转，`D` 随之阶跃（音高突变），引擎不做平滑。

### 5.2 径向速度达到/超过声速：上界钳制与分母趋零

- 判据：`maxspeed = c/f`；`v_ss = MIN(v_ss, maxspeed)`、`v_ls = MIN(v_ls, maxspeed)`（`soloud_core_3d.cpp:150-152`）。
- 上界保证 `f·v_ss ≤ c`，故分母 `c − f·v_ss ≥ 0`：
  - `v_ss → c/f⁻` 时分母 → 0⁺，`D → +∞`（在 3.4 的反向速度约定下对应“声源以声速接近”，音高趋于无穷）；
  - 真正取到 `v_ss = c/f` 时分母为 0，浮点结果为 `Inf`，下游 `step = Inf`。
- **混音端兜底**：`soloud.cpp:1624-1626` 规定 `step > (1 << (32−20)) = 4096` 时强制 `step = 0`，该声道停止前进（等效静音/卡住），防止定点步进溢出。即实际可闻音高乘子上限约为 4096 倍，超限不是爆音而是停摆。
- **钳制不对称**：只有 `MIN` 上界，没有下界。径向速度向负方向无界时 `D → 0`（反向约定下对应高速远离），重采样步进趋零，声音被无限拖慢直至实际无声；同样不会被钳制。

### 5.3 多普勒因子的两个极值

- `f = 0`：`maxspeed = c/0 = +Inf`，钳制失效；公式分子分母同为 `c`，`D ≡ 1`。这是除“速度全置零”外另一种关闭多普勒的方式，且不会产生除零（`f·v = 0`）。
- `f` 很大：`maxspeed = c/f` 趋近 0，径向速度被压到接近 0，公式在因子与钳制的共同作用下趋于饱和，无法无限制增强效果。

### 5.4 静止与零速度

- 双方速度为 0：`v_ss = v_ls = 0` → `D = c/c = 1`，音高不变（默认状态，无需特殊开关）。
- 仅监听器运动或仅声源运动：公式两项独立，天然支持单边运动场景。

### 5.5 传播延时的极限与裁剪

- `DISTANCE_DELAY` 未置位：`samples = 0`，无延时（默认）。
- `d₀ = 0`：`N₀ = 0`，立刻可闻。
- 取整：`floor()` 截断亚样点级延时，最大误差接近 1 个输出样点（`fs=44100` 时约 22.7 µs）。
- `play3dClocked()` 的额外裁剪（`soloud_core_3d.cpp:461-463`）：时钟调度样点 `floor((aSoundTime − lasttime)·fs)` 若为负或 `> 2048` 一律归零，防止溢出与过长延时；距离延时样点在其后再**叠加**，不受 2048 限制。
- 不可闻拦截：`update3dAudio()` 中 `mOverallVolume < 0.001f` 置 `INAUDIBLE`（`soloud_core_3d.cpp:344-353`），`play3d()` 内阈值为 `0.01f`（`414-423`）；若声源带 `INAUDIBLE_KILL`，可能在延时耗尽前被回收，导致“永远不可闻”。评估首个可闻样点时必须同时核查衰减阈值。

### 5.6 极限情况判别表

| 条件 | 判据位置 | 引擎行为 | 物理/听感后果 |
|---|---|---|---|
| `d = 0` 精确重合 | `soloud_core_3d.cpp:146` | `D=1` | 该帧无多普勒；穿过后方向翻转致音高阶梯 |
| `v_ss → c/f` | `:150-153` | 钳制后分母趋 0，`D→∞` | 步进 >4096 被归零（`soloud.cpp:1625`），声道停摆 |
| 径向速度负向无界 | 无下界钳制 | `D→0` | 无限拖慢至近静音 |
| `f = 0` | `:150,153` | `D≡1` | 多普勒关闭 |
| 双方静止 | `:153` | `D=1` | 无效应 |
| `c ≤ 0` | `:515-516` | 参数拒绝 | 声速恒正，公式不会出现负声速 |
| 延时标志关 | `:381` | `N₀=0` | 瞬时发声 |
| 时钟延时越界 | `:463` | 负值或 >2048 归零 | 防止溢出 |
| 音量低于阈值 | `:344 / :414` | 标记不可闻，可被杀掉 | 延时未到即终止 |

---

## 6. 数值算例

取默认 `c = 343.3 m/s`、`fs = 44100 Hz`、`f = 1`，监听器静止于原点，声源初始位于 `x = 100 m`。

### 6.1 首个可闻样点（启用 `DISTANCE_DELAY`）

```
τ₀ = 100 / 343.3 ≈ 0.29129 s
N₀ = floor(0.29129 × 44100) = floor(12845.9) = 12845 个输出样点
```

即输出流前 12845 个样点对该声道清零，第 12846 个样点起可闻。此后声源即使以高速冲到监听器面前，`mDelaySamples` 也不会再调整。

### 6.2 稳态音高（声源以 `u = 34.33 m/s = 0.1c` 运动）

`Δ = (100,0,0)`，`û = (1,0,0)`：

| 输入约定 | `v_ss` | `D = c/(c−v_ss)` | 相对基频 |
|---|---|---|---|
| 物理真实速度（朝监听器，`v_S=−u`） | −34.33 | 343.3/377.63 ≈ **0.909** | 降 9.1% |
| demo 式反向速度（`v_S=+u`） | +34.33 | 343.3/308.97 ≈ **1.111** | 升 11.1%，与教科书 `c/(c−u)` 一致 |

远离场景同法对称。钳制阈值 `maxspeed = 343.3`：当输入径向速度达到 343.3 m/s 时，反向约定下分母为 0，`D` 发散并被混音端 4096 步进上限拦截。

---

## 7. 源码层面的其他注意点

1. **`MIN` 宏缺少外层括号**（`soloud_core_3d.cpp:139-140`）：`#define MIN(a,b) ((a) < (b)) ? (a) : (b)`。当前 `vss = MIN(...)` 形式因赋值与分号恰好安全，但嵌入更复杂表达式时会因运算符优先级出错，属于脆弱写法。
2. **`play3dClocked()` 的距离未减监听器位置**（`soloud_core_3d.cpp:455-468`）：`play3d()` 在计算距离延时前会按 `LISTENER_RELATIVE` 减去 `m3dPosition`（`:387-392`），而 `play3dClocked()` 直接 `pos.mag()`，监听器不在原点时两接口的距离延时口径不一致。
3. **不可闻 tick 通路不清零跳过区**（`soloud.cpp:1814-1826` 对比 `1643-1648`）：正常通路对延时跳过段做 `memset` 清零，`INAUDIBLE_TICK` 通路只调整 `outofs` 不清零；该通路本就不参与正常混音，影响有限，但行为不对称。
4. **多普勒与流时间统计**：`mStreamPosition += buffertime × mOverallRelativePlaySpeed`（`soloud.cpp:2144`），多普勒变速会同步改变素材位置推进速率，源码注释也指出该时间依赖相对播放速度、存在不稳定因素（`:2146`）。
5. **`mDopplerValue` 初值**：3D 数据构造为 0（`soloud_audiosource.cpp:47`），`init()` 置 1.0（`:65`），且 `play3d()` 在解锁前主动调用一次 `update3dVoices_internal()`（`soloud_core_3d.cpp:397`），保证首个缓冲就拿到正确乘子，不会以 0 速率起步。

---

## 8. 关键结论汇总

1. **同一监听器轨迹下两条通路必须分开推导**：首个可闻样点由发声瞬间的静态距离 `d₀` 经 `N₀=floor(d₀·fs/c)` 一次性决定（`play3d` → `mDelaySamples` → 混音跳过）；稳态音高由每帧径向速度投影经 `D=(c−f·v_ls)/(c−f·v_ss)` 重算（`update3dAudio` → `mDopplerValue` → 重采样步进）。
2. **传播延时是静态快照而非推迟时间解**：发声后的运动不再修正延时；多普勒才是连续（实际为逐帧阶梯）量。
3. **三因素分工明确**：声速同时反比缩放延时、以 `v/c` 弱化多普勒；相对速度只影响多普勒且仅径向分量有效；距离更新不影响已设定的延时，对多普勒仅通过方向间接生效（距离模长被归一化消去）。
4. **极限可判别**：重合点 `D=1` 退化；径向速度上界 `c/f` 钳制、分母可趋零并由混音端 4096 步进上限兜底；负向速度无下界；`f=0` 关闭效应；`c≤0` 被参数检查拒绝；延时受 `floor` 量化与（时钟路径）2048 裁剪；不可闻阈值可能让延时中的声音被提前杀掉。
5. **速度符号约定需集成方自行统一**：按代码的 LS 投影向量，真实速度直填会得到与教科书反向的升降调，引擎 demo 以反向差分速度补偿；接入移动声源时首先要确认这一约定。
