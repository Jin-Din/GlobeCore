# 图层字符串 ID（layerId）能力设计提案

> @Jin 新增提案（2026-11-19），状态：**待评审，未实施**。
> 需求定性：**产品级 SDK 能力**，确定在 core（C++）层实现，跨 HarmonyOS / Android / 桌面三端同源。
> 约束：应用层传入的图层 id 为**可选项**；不传时由 core 自动生成 UUID 标识。
> 关联现状：本提案基于 main 分支 `163093c`（含 layer-init-options、zoomOffset 收口后的代码形态）。

---

## 1. 背景与目标

### 1.1 现状（已核实）

当前 GlobeEngine 对图层的管理是**纯 index（加入次序）体系**，且四类图层各占一套独立索引空间：

| 引擎容器 | 图层类型 | 建层入口（core/GlobeEngine.h） | index 稳定机制 |
|---|---|---|---|
| `layers_` | 在线瓦片/注记/本地栅格瓦片 | `addTileLayer`（2 个重载）、`addRasterLayer` | 墓碑 `TileLayer::removed`，容器不 erase |
| `vectorLayers_` | 文件矢量、在线 GeoJSON、动态叠加层（三者共用） | `addVectorLayer` / `addGeoJSONLayer` / `addOverlayLayer` | 墓碑 `VectorLayer::dead`，容器不 erase |
| `rasterImageLayers_` | 全幅栅格（tif 整幅贴图） | `addRasterImageLayer` | 独立索引空间 |
| `tileset3dLayers_` | 3D Tiles 倾斜模型 | `addTileset3D`（2 个重载） | 独立索引空间 |

已确认的事实：

1. `TileLayer`、`VectorLayer` 结构体**没有任何 name/id 字符串字段**；
2. `Tileset3DLayer::layerId()` 虽叫 layerId，实为建层序号 `int`（容器下标），并非用户指定的唯一标识；`Tileset3DModelCpu::id` 是单个瓦片模型的内容 id，与图层标识无关；
3. 全引擎不存在 id→图层 的映射表；
4. 全链路（GlobeEngine C++ → NAPI/JNI → index.d.ts → ArkTS NativeMapView）均为 int index 透传；
5. 一个既有缺口：瓦片层 `addTileLayer` 返回 **void**（其他三类建层均返回 int index），应用今天只能靠"自己数加入次序"推算瓦片层 index；
6. demo 层（MapDemoPage.ets）靠成员变量记 index（`vectorIndex`/`remoteGeoJsonIndex`/`rasterIndex`…），动态增删图层后业务侧维护困难；
7. 拾取回调 `pickVector` 只回 `layerIndex + fid`（ArkTS 侧 `PickResult`），业务无法直接拿到稳定身份。

### 1.2 目标

- 建层时允许调用方传入**全局唯一字符串图层 id**；不传则 core 自动生成 UUID；
- 后续可通过 id 查询图层 index，并以 id 执行显隐、移除、（后续）样式更新等操作；
- 旧的 index API **全部保留、行为不变**，新能力为纯增量叠加；
- 不依赖 GDAL/PROJ，**lite 与 full 构建均可编译使用**；
- 跨三端（Harmony NAPI / Android JNI / 桌面）同源同语义。

### 1.3 非目标（本期不做）

- 不做图层分组/图层树管理；
- 不改渲染管线、不改瓦片调度；
- 不做 id 的持久化（id 生命周期＝引擎实例生命周期，进程重建后重新生成/传入）。

---

## 2. 总体设计

### 2.1 核心思路（core 单一真源）

1. 四类图层结构体各增加 `std::string layerId` 字段；
2. `GlobeEngine` 新增一张**统一注册表**：字符串 id → `{图层类别 LayerKind, 容器内 index}`；
3. 所有建层入口收敛到内部统一建层流程：**id 归一（传入校验 / 缺省生成 UUID）→ 查重 → 建层 push_back → 写注册表 → 返回 index**；
4. 新增 id 版查询/操作 API；旧 index 版 API 原样保留；
5. 墓碑机制天然兼容：容器不 erase，index 永久稳定，注册表条目随墓碑保留（移除后查询返回"已移除"状态而非脏 index）。

### 2.2 图层类别枚举（注册表消歧用）

```cpp
// @Jin 图层类别：四类容器各自独立 index 空间，注册表必须带类别消歧
enum class LayerKind {
    Tile = 0,        // layers_：在线瓦片/注记/栅格瓦片
    Vector = 1,      // vectorLayers_：文件矢量/在线 GeoJSON/叠加层
    RasterImage = 2, // rasterImageLayers_：全幅栅格
    Tileset3D = 3    // tileset3dLayers_：3D Tiles
};
```

### 2.3 注册表数据结构

```cpp
// @Jin 图层字符串 id 注册表条目
struct LayerIdEntry {
    LayerKind kind;
    int index;          // 对应容器内下标（墓碑机制保证不失效）
    bool removed;       // 墓碑：removeXxx 后置 true，条目保留防 id 复用误命中
};

// GlobeEngine 私有成员（与 layersMtx_ 同一把锁保护，结构变更本就持锁）
std::unordered_map<std::string, LayerIdEntry> layerIdMap_;
```

唯一性范围：**全局唯一（跨四种类别）**。理由：应用层心智模型是"一张图上的图层"，分容器唯一会让同名 id 在不同类别间冲突且难排查；全局唯一也方便后续拾取直接回 id。

---

## 3. UUID 自动生成策略（无第三方依赖）

### 3.1 约束

- C++17 标准库无 uuid；本引擎不引入 boost/libuuid 等新依赖（lite 工具链交叉编译成本高）；
- 必须线程安全（建层可能在多线程触发）。

### 3.2 方案：自实现 RFC 4122 v4 风格 UUID

新增 `globecore/src/main/cpp/util/LayerId.{h,cpp}`：

```cpp
// @Jin 图层 id 生成器：RFC4122 v4 风格（随机 122bit + version/variant 位），无第三方依赖
namespace globecore {
std::string generateLayerUuid();  // 返回 "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx" 小写
}
```

实现要点：

- 随机源 `std::random_device` + `std::mt19937_64`，再混入 `std::chrono::steady_clock` 纳秒与全局原子计数器，解决部分平台 `random_device` 确定性问题；
- 函数内 `thread_local` 引擎 + 静态原子序号，免锁；
- 输出标准 8-4-4-4-12 十六进制格式，version 位固定 4、variant 位固定 10；
- 生成后仍走注册表查重（极小概率碰撞则重新生成，最多重试若干次后兜底追加计数器后缀）。

### 3.3 id 归一规则（建层内部统一执行）

1. 入参 id 为空串 → `generateLayerUuid()`；
2. 非空 → trim 首尾空白；trim 后为空 → 同上走 UUID；
3. 长度上限 128 字符，超限判定建层失败（返回 -1，写中文错误）；
4. 字符集不做强制限制（保留中文/URL 风格 id 的可用性），仅排除空串与超长；
5. 查重：注册表已存在且未移除 → **建层失败返回 -1**（不静默覆盖），错误信息经既有 `lastAddError_` 同口径通道给出中文原因；已移除的同名 id 也拒绝（防止 id 复用导致业务持有的旧 id 误指向新图层）。

---

## 4. 详细 API 设计

### 4.1 C++ core 层（GlobeEngine.h）

**（1）建层入口：新增带 id 参数的重载，旧入口全部保留**

```cpp
// @Jin 带字符串 id 的建层重载（id 空串＝core 自动生成 UUID）
int  addTileLayerById(const std::string &layerId, const std::string &cacheDir,
                      const std::string &urlTemplate, int maxLevel, bool overlay,
                      const TileLayerOptions &options = {});
// 旧 void addTileLayer(...) 保留，内部转调 addTileLayerById("")，并把返回值忽略（见 4.2 兼容说明）

int  addVectorLayerById(const std::string &layerId, /* 原 addVectorLayer 全部参数 */);
int  addGeoJSONLayerById(const std::string &layerId, /* 原参数 */);
int  addOverlayLayerById(const std::string &layerId, /* 原参数 */);
int  addRasterLayerById(const std::string &layerId, const std::string &cacheDir, const std::string &path);
int  addRasterImageLayerById(const std::string &layerId, const std::string &cacheDir, const std::string &path);
int  addTileset3DById(const std::string &layerId, const std::string &url, const Tileset3DOptions *opts = nullptr);
```

**（2）id 查询与反查**

```cpp
// @Jin 统一 id 查询：命中写出类别与 index；未命中/已移除返回 false
bool getLayerIndexById(const std::string &layerId, LayerKind &outKind, int &outIndex) const;
// 便捷重载（只取 index，不关心类别时）
int  layerIndexById(const std::string &layerId) const;  // -1=不存在/已移除
// 反查：index + 类别 → id（供拾取回调上抛稳定身份）
std::string layerIdByIndex(LayerKind kind, int index) const;
// 注册表快照（调试/图层面板用），返回 {id, kind, index, removed}
std::vector<LayerIdEntry> listLayerIds() const;
```

**（3）id 版操作 API（index 版保留）**

```cpp
// @Jin id 版显隐/移除：内部先反查 index 再复用既有实现，语义与 index 版完全一致
bool setLayerVisibleById(const std::string &layerId, bool visible);
bool removeLayerById(const std::string &layerId);  // 统一移除入口，内部按 kind 分发墓碑逻辑
```

### 4.2 关于瓦片层返回值的兼容处理

现状 `addTileLayer` 为 void。本提案**不改旧签名**（避免破坏既有 JNI/NAPI 调用约定），新增的 `addTileLayerById` 返回 int；同时在 ArkTS/Android 封装层把新接口作为推荐入口。后续大版本升级时再评估旧 void 入口弃用。

### 4.3 Harmony NAPI 层（napi_globe_engine.cpp + index.d.ts）

新增导出函数（命名沿用 native 前缀）：

```ts
// index.d.ts 增量声明
nativeAddTileLayerById(handle: number, layerId: string, cacheDir: string,
  urlTemplate: string, maxLevel: number, overlay: boolean, options?: TileLayerInitOptions): number;
nativeAddVectorLayerById(handle: number, layerId: string, ...原参数): number;
nativeAddGeoJSONLayerById(handle: number, layerId: string, ...): number;
nativeAddOverlayLayerById(handle: number, layerId: string, ...): number;
nativeAddRasterLayerById(handle: number, layerId: string, cacheDir: string, path: string): number;
nativeAddRasterImageLayerById(handle: number, layerId: string, ...): number;
nativeAddTileset3DById(handle: number, layerId: string, url: string,
  options?: Tileset3DInitOptions): number;
nativeGetLayerIndexById(handle: number, layerId: string): number;   // -1 未命中
nativeGetLayerIdByIndex(handle: number, kind: number, index: number): string;
nativeSetLayerVisibleById(handle: number, layerId: string, visible: boolean): boolean;
nativeRemoveLayerById(handle: number, layerId: string): boolean;
```

ArkTS 封装（NativeMapView.ets）同步增加同名方法；建层返回值补一个 `layerId` 透出——方案：建层方法返回一个小对象 `{ index: number, layerId: string }` 会改签名，故采用**新增方法** `addXxxWithId(...) : { index, layerId }`，旧方法不动。

### 4.4 Android JNI 层（GlobeEngineJni.cpp + NativeLib.kt）

与 NAPI 同构新增 `nativeAddXxxById` 系列；Kotlin 侧 `NativeLib` 增加对应 external 方法与文档注释。Android 不在本期 HAR 交付内但代码同期落地，保证双端能力对齐（AGENTS.md 要求 API 文档双平台同步）。

### 4.5 与拾取能力的衔接

`pickVector` 现有出参 `(layerIndex, fid)` 不动；新增便捷封装 `pickVectorWithId`：内部拾取后调 `layerIdByIndex(LayerKind::Vector, idx)` 回填 id，ArkTS `PickResult` 增加**可选字段** `layerId?: string`（旧字段保留，零破坏）。

---

## 5. 受影响文件清单（实施时照此改动）

### core（C++，三端共用）
- `layer/TileLayer.h`：加 `std::string layerId`
- `layer/VectorLayer.h`：加 `std::string layerId`
- `layer/RasterImageLayer.h`：加 `std::string layerId`
- `tileset3d/Tileset3DModel.h`：`Tileset3DLayer` 加字符串 id（与现有 int `id` 并存，命名 `stringId` 或对外统一 layerId 需在实施时定名，避免与 `layerId()` 混淆——**倾向 int 成员内部保留、对外字符串字段叫 `layerKey`**，评审定）
- `core/GlobeEngine.h/.cpp`：注册表、枚举、ById 系列 API、id 归一与查重
- `util/LayerId.h/.cpp`（新增）：UUID 生成
- 两个 CMakeLists（harmony/android）：注册新源文件

### Harmony
- `ohos/napi_globe_engine.cpp`：NAPI 包装 + 注册表导出
- `types/libglobecore/index.d.ts`：声明
- `ets/NativeLib.ets`、`ets/NativeMapView.ets`：ArkTS 封装
- `ets/FeatureGeometry.ets`：PickResult 可选 layerId

### Android
- `jni/GlobeEngineJni.cpp`、NativeLib.kt：同构接口

### 文档（定稿同次提交）
- `docs/api/harmony-api-guide.html`、`android-api-guide.html`：新增 API 章节与示例
- `README.md`：干条 @Jin 记录
- `docs/jin-modification-records.md`：详档
- 本提案状态由"待评审"改"已实施"并回填 commit/BUILD_ID

---

## 6. 关键设计决策与边界情况

| 议题 | 决策 |
|---|---|
| id 唯一性范围 | 全局唯一，跨四类容器；重名（含已移除墓碑的同名）一律建层失败返回 -1 + 中文错误 |
| 不传 id | core 生成 RFC4122 v4 风格 UUID，建层结果对象中回传给应用留存 |
| 线程安全 | 注册表随 `layersMtx_` 同锁；UUID 生成器 thread_local 免锁 |
| 墓碑图层 | 条目保留、`removed=true`；查询不返回其 index，反查仍可识别"此 id 曾存在且已移除" |
| 旧 index API | 全部保留、零行为变化；新 API 纯增量 |
| lite/full | 仅 STL 容器与字符串，无 GDAL/PROJ 依赖，两形态均编入，llvm-nm 验证不受影响 |
| GL 上下文重建 | 图层容器不销毁，注册表不受影响，无需重建 |
| 3D Tiles 既有 int layerId | 保留不动；字符串字段另定名（倾向 `layerKey`），两套标识通过注册表互查 |
| 空串/空白 id | 等同未传，走 UUID |
| 超长 id | >128 字符建层失败，中文错误 |

---

## 7. 分阶段实施计划

### P0：core 基座（可独立回归）
1. `util/LayerId` UUID 生成器 + 单元自测（格式/并发/碰撞兜底）；
2. 四类结构体加字段 + 注册表 + id 归一/查重；
3. 先只接 `addTileLayerById` / `getLayerIndexById` / `setLayerVisibleById` / `removeLayerById` 一条链路打通。

### P1：全量 API 与 Harmony 端
4. 其余五类建层 ById 入口 + 反查 + 列表；
5. NAPI / index.d.ts / ArkTS 封装；
6. PickResult 可选 layerId；
7. lite HAR 构建 + llvm-nm 实证 + 真机回归（建层/显隐/移除/重名失败/UUID 缺省）。

### P2：Android 与文档收口
8. JNI/Kotlin 同构接口；
9. 双平台 API HTML + README + 详档；
10. demo 改造一个场景示范（如图源切换改用固定 id 管理，替代成员变量记 index）。

每阶段独立可回退：P0/P1 若验证不通过，整体 revert 对应提交即可，旧 index 通路全程不受影响。

---

## 8. 测试计划（真机重点）

1. 显式 id 建层 → 反查 index 与加入次序一致；显隐/移除 ById 与 ByIndex 行为等价；
2. 不传 id → 返回合法 UUID，重启 app 两次生成值不同且互不碰撞；
3. 重复 id 建层 → 返回 -1，`lastAddError` 中文原因可读出；
4. 墓碑场景：移除后同 id 拒绝重建；其余图层 index 不变、注册表反查正确；
5. 四类图层混合建层各若干，全局重名跨类别也被拒绝；
6. 拾取带 id：矢量/叠加层命中回传 layerId 正确；
7. lite 包回归：手势 T9、4490 zoomOffset、地形黑块、3D Tiles 等既有能力无回归；
8. 压力：连续建/删 200 层，注册表无泄漏、无重号。

---

## 9. 回退策略

- 所有改动为**新增文件 + 新增 API + 结构体新增字段**，不删改旧接口语义；
- 回退方式：revert 本特性合并提交（或 P0/P1 分步 revert），应用层不使用 ById 接口时零影响；
- 实验期建议先在 `feature/layer-string-id` 分支开发，定稿再合 main（遵循 AGENTS.md 分支约定）。
