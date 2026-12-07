# @Jin 统一矢量要素属性查询 API 设计方案

> 日期：2026-12-07  
> 分支：`feature/generic-geopackage-api`  
> 状态：方案设计，未实施；本文只定义目标接口与落地路径，不代表当前已可用。  
> 范围：Android Kotlin/JNI 与 HarmonyOS ArkTS/NAPI；桌面端由 C++ 共享核心直接复用。

## 1. 背景与现状

当前地图矢量图层是“渲染与属性分离”的设计：

- `addVectorLayer` / `addGeoJSONLayer` 加载时只保留 FID、WGS84 几何、标注文本和渲染样式。
- `VectorFeatureData` 不保存任意业务字段，唯一读取的属性是 `labelField` 对应文本，见 `vendor/GlobeCore/globecore/src/main/cpp/vector/VectorReader.h:59` 与 `:90`。
- `VectorGeometry` 只保存 `pickPrims`（FID + 拾取几何）和 `labels`，见 `vendor/GlobeCore/globecore/src/main/cpp/vector/VectorGeometry.h:193`。
- `pickVector` 只返回 `layerIndex + fid`，见 `vendor/GlobeCore/globecore-harmonyos/library/src/main/ets/FeatureGeometry.ets:10` 与 `NativeMapView.ets:621`。
- `featureGeometry` 只按 `layerIndex + fid` 回取几何，不返回属性，见 `NativeMapView.ets:639`。

现有属性查询入口分散在三个门面：

| 入口 | 适用对象 | 当前行为 |
|---|---|---|
| `NativeGpkg.getFeature(path, layer, fid)` | GeoPackage | 返回完整 GeoJSON Feature，含 `properties` |
| `NativeGpkg.readFeatures(path, layer, bbox, limit, offset)` | GeoPackage | 返回 FeatureCollection，支持范围/分页 |
| `NativeVector.getFeatureAttributes(path, fid)` | OGR 文件 | 按 FID 扫描全部子图层，返回第一个命中字段 |
| `NativeVector.queryVectorFeatures(path, sql)` | OGR 文件 | 执行 SQL，返回命中要素与字段 |
| `NativeVector.readVectorFeatures(...)` | OGR 文件 | 加载阶段可返回全部字段，但属于文件级读取 |
| `NativeLayerInfo.getVectorFieldNames(path)` | OGR 文件 | 只读第一个图层的字段名 |

这套入口能工作，但存在四个结构性问题：

1. 宿主拿到 `layerIndex` 后没有统一的属性查询方式。
2. `NativeVector.getFeatureAttributes(path, fid)` 没有 `layerName`，多图层 FID 冲突时可能返回错误图层。
3. 在线/内联 GeoJSON 的最终缓存路径没有对外暴露，无法稳定复用文件级属性查询。
4. 字段值当前多以字符串输出，GeoJSON/GPKG 和普通 OGR 文件缺少统一类型口径。

## 2. 设计目标

- 提供地图选中要素的统一查询入口：`layerIndex + fid -> 属性 + 可选几何`。
- 提供文件数据源的统一查询入口：`path + layerName + fid`。
- 统一图层 Schema：字段名、类型、宽度、几何类型、EPSG、要素数。
- 统一返回结构，避免 `null`、空串、JSON 数组、Feature、错误对象混用。
- 保留现有 `NativeGpkg`、`NativeVector`、`pickVector`、`featureGeometry` 接口，渐进迁移。
- full 构建提供真实能力；lite 返回明确的 `LITE_UNSUPPORTED`，不静默失败。

## 3. 非目标

- 不在渲染加载阶段缓存完整属性表；仍保持按需回源。
- 不在地图 API 中暴露 GDAL dataset 指针或跨调用事务。
- 不在本版实现任意 SQL 作为地图层主入口；SQL 仍保留在 `NativeVector.queryVectorFeatures`。
- 不把动态叠加层（`addOverlayLayer`/`updateOverlay*`）自动升级为带属性的业务图层。
- 不改变现有 `pickVector` 的轻量语义；属性查询必须与拾取分离。

## 4. 推荐架构

采用两层公共门面 + 一个共享查询核心：

```text
NativeMapView
  getVectorLayerSchema(layerIndex)
  getFeature(layerIndex, fid, options)
        │
        ├── 通过 native layer registry 解析
        │     layerIndex -> resolvedPath + sourceLayerName + driver
        │
        └── gcbridge::vectorGetFeature(path, layer, fid, options)
              ├── GPKG -> gpkgGetFeature
              └── 其他 OGR -> GetLayerByName + GetFeature

NativeVector
  listLayers(path)
  getLayerSchema(path, layerName)
  getFeature(path, layerName, fid, options)
        │
        └── 同一个 gcbridge 查询核心
```

`NativeGpkg` 保持独立门面，但内部继续复用 GPKG 专用实现；地图门面命中 GPKG 时走同一路径，避免两套属性序列化。

## 5. 公共数据模型

以下类型为跨平台语义模型。Harmony 可用 `interface`/`class`，Android 可用 `data class`；字段名和 JSON 结构必须一致。

```ts
export interface VectorLayerField {
  name: string;
  type: string;      // integer | int64 | real | string | date | datetime | binary | unknown
  width: number;
  nullable: boolean;
}

export interface VectorLayerSchema {
  layerIndex: number;       // NativeVector.listLayers 返回 -1
  layerName: string;
  driver: string;           // GPKG / ESRI Shapefile / GeoJSON / KML ...
  sourceKind: string;       // file | url | inline | gpkg
  geometryKind: string;     // point | line | polygon | none | mixed
  epsg: number;             // 未知为 0
  featureCount: number;     // 未知为 -1
  fields: VectorLayerField[];
}

export interface FeatureQueryOptions {
  includeGeometry?: boolean;   // 默认 false；选中高亮仍可用 featureGeometry
  propertyKeys?: string[];     // 空数组或省略=全部字段
  includeNull?: boolean;       // 默认 true
  includeBinary?: boolean;     // 默认 false
}

export interface VectorFeatureInfo {
  layerIndex: number;          // 文件源查询为 -1
  layerName: string;
  fid: number;
  propertiesJson: string;      // 统一 JSON 对象
  geometry?: FeatureGeometry;  // includeGeometry=true 时返回
}

export interface FeatureQueryResult {
  ok: boolean;
  feature?: VectorFeatureInfo;
  errorCode?: string;
  errorMessage?: string;
}
```

### 5.1 为什么属性用 `propertiesJson`

- OGR 字段集合是动态的，ArkTS 严格类型和 Kotlin 泛型都不适合为任意表生成静态属性类。
- `propertiesJson` 与现有 `NativeGpkg` 的 JSON 交接方式一致，双平台可直接 `JSON.parse` / `JSONObject`。
- 字段类型由 `VectorLayerSchema.fields` 提供，宿主可据此生成属性表、表单和筛选器。

### 5.2 字段类型归一

| OGR 类型 | JSON 值 |
|---|---|
| Integer / Integer64（安全范围内） | number |
| Integer64 超出 2^53 | string，避免 JS 精度丢失 |
| Real | number |
| String / Date / DateTime | string，日期使用 ISO 8601 |
| Binary | 默认省略；`includeBinary=true` 时 base64 字符串 |
| List / Array | JSON 数组 |
| 未设置或 null | `null`，`includeNull=false` 时省略 |

## 6. 公共 API

### 6.1 地图门面

```ts
map.getVectorLayerSchema(layerIndex: number): VectorLayerSchema | undefined

map.getFeature(layerIndex: number, fid: number,
               options?: FeatureQueryOptions): FeatureQueryResult
```

语义：

- `layerIndex` 必须来自 `addVectorLayer`/`addGeoJSONLayer`/`addOverlayLayer` 的实际返回值。
- 文件矢量层返回真实源属性；动态叠加层返回 `OVERLAY_NO_ATTRIBUTES`。
- 查询不命中返回 `FEATURE_NOT_FOUND`，不返回 `undefined`，避免“未找到/不支持/读失败”无法区分。
- `getFeature` 不参与渲染热路径；宿主可在点击后异步调用。

### 6.2 文件源门面

```ts
NativeVector.listLayers(path: string): VectorLayerSchema[] | null

NativeVector.getLayerSchema(path: string,
                            layerName?: string): VectorLayerSchema | null

NativeVector.getFeature(path: string, layerName: string, fid: number,
                        options?: FeatureQueryOptions): FeatureQueryResult | null
```

语义：

- `listLayers` 返回全部 OGR 子图层；等价于对普通 SHP/GeoJSON/KML/GPKG 做图层枚举。
- `getLayerSchema` 在 `layerName` 省略且数据源只有一个图层时自动取该层；多图层时必须显式传层名。
- `getFeature` 必须带 `layerName`，避免复用旧 `getFeatureAttributes(path, fid)` 的全局扫描歧义。

### 6.3 兼容接口

继续保留：

```ts
NativeGpkg.listLayers(path)
NativeGpkg.getFeature(path, layer, fid)
NativeGpkg.readFeatures(path, layer, bbox, limit, offset)
NativeVector.getFeatureAttributes(path, fid)
NativeVector.queryVectorFeatures(path, sql)
```

其中：

- `NativeGpkg` 语义不变，可继续作为 GPKG 专用入口。
- `NativeVector.getFeatureAttributes(path, fid)` 标记为兼容接口；文档注明“扫描全部图层，FID 冲突时不可用”。
- 新代码优先使用 `NativeVector.getFeature(path, layerName, fid)`。

## 7. 关键约束：一个地图层对应一个源图层

属性查询要求一个地图矢量层绑定到确定的 OGR 子图层。

- 已有 `addVectorLayer(..., layerName)` 用于 GPKG 子图层拆分，见 `vendor/GlobeCore/globecore-harmonyos/library/src/main/ets/NativeMapView.ets:442`。
- 单层 SHP/GeoJSON 可自动解析出唯一源图层。
- 多子图层 GPKG/KML/DWG 若未传 `layerName`，渲染仍保持兼容；但属性查询返回 `LAYER_AMBIGUOUS`。
- 不允许属性查询退化为“遍历全部子层取第一个 FID 命中”，因为不同子层的 FID 可能重复。

这条约束同时保证 `VectorLayerSchema` 只有一个字段表，不会出现多个子层 schema 混在一起。

## 8. Native 注册表设计

`VectorLayer` 当前保存 `sourcePath` 和 `layerName`，但不足以做统一属性查询。建议新增：

```cpp
std::string resolvedLocalPath;  // 文件路径，或 URL/inline 解析后的最终缓存文件
std::string sourceLayerName;    // 绑定的 OGR 子图层
std::string sourceDriver;       // GPKG / ESRI Shapefile / GeoJSON / KML ...
std::string sourceKind;         // file | url | inline | gpkg
```

原因：

- `addGeoJSONLayer(url, data)` 的 URL 下载和内联字符串落盘由 `RemoteVectorCache` 完成，地图层当前只有原始 `sourcePath` 或 `inline:<hash>`。
- 属性查询必须重新打开“最终本地文件”，不能重新联网或重新解析原始字符串。
- `sourceLayerName` 用于 `GetLayerByName`，避免 FID 跨层冲突。
- `sourceDriver` 用于诊断和路由（GPKG 走 `gpkgGetFeature`，其他走通用 OGR）。

加载完成后由 `VectorLoader` 回填这些字段；在线缓存、inline 缓存、本地文件三种来源都统一到 `resolvedLocalPath`。

## 9. 共享 C++ 查询核心

建议在 `gcbridge` 新增三个内部函数：

```cpp
std::string vectorListLayers(const std::string &path);
std::string vectorLayerSchema(const std::string &path, const std::string &layerName);
std::string vectorGetFeature(const std::string &path, const std::string &layerName,
                             long long fid, const std::string &optionsJson);
```

返回统一 envelope：

```json
{"ok":true,"data":{}}
{"ok":false,"error":{"code":"FEATURE_NOT_FOUND","message":"要素不存在"}}
```

路由：

1. `sourceDriver == "GPKG"`：调用 `gpkgGetFeature(path, layer, fid)`，保留其 GeoJSON properties 序列化和二进制处理。
2. 其他 OGR 驱动：`GetLayerByName(layerName)` + `GetFeature(fid)`，按统一字段归一器输出 properties。
3. 数据源打开失败、图层不存在、FID 不存在、lite 构建分别返回明确错误码。

## 10. Full / Lite 行为

| 构建 | 行为 |
|---|---|
| full | 真实 GDAL/OGR；SHP/KML/GeoJSON/GPKG 均可查询，GeoJSON 属性按 OGR 字段归一 |
| lite | `NativeVector` / `NativeGpkg` / `NativeLayerInfo` 统一返回 `LITE_UNSUPPORTED`；地图拾取和几何高亮继续可用 |
| 动态 overlay | 返回 `OVERLAY_NO_ATTRIBUTES`；几何仍可用 `featureGeometry` |

lite 不尝试在 GeoJSON 渲染阶段偷偷缓存全属性，避免与 full 行为分叉。若未来需要 lite 属性表，另立方案，按需存储并限制内存预算。

## 11. 线程、缓存与性能

- `pickVector` 保持同步、轻量，不触发文件 IO。
- `getFeature` 底层是同步查询；SHP 走 `.shx` 随机读，GPKG 走 SQLite 主键 B-tree，KML/DXF 首次可能整文件解析。
- `vector_io` 已有数据集句柄缓存（`attrCacheOpen`）；统一核心继续复用该缓存，按 `resolvedLocalPath` 失效。
- 写回属性/替换文件后必须使对应路径缓存失效。
- KML/DXF 首次查询不应在 UI/GL 线程执行；宿主应使用 TaskPool/后台线程。
- P0 不强行定义异步 API；P1 可增加平台包装 `getFeatureAsync`，底层仍是同一同步核心。

## 12. 错误码

| 错误码 | 含义 |
|---|---|
| `FEATURE_NOT_FOUND` | 图层存在但 FID 不存在 |
| `LAYER_NOT_FOUND` | 指定子图层不存在 |
| `LAYER_AMBIGUOUS` | 地图层未绑定单一源图层，必须用 `layerName` 拆分加载 |
| `LITE_UNSUPPORTED` | lite 构建无 GDAL/OGR 属性能力 |
| `OVERLAY_NO_ATTRIBUTES` | 动态叠加层没有源属性 |
| `SOURCE_UNREADABLE` | 源文件/缓存打不开或权限不足 |
| `INVALID_ARGUMENT` | fid、layerName、options 参数非法 |

## 13. 宿主使用示例

```ts
const hit = map.pickVector(px, py);
if (hit) {
  const schema = map.getVectorLayerSchema(hit.layerIndex);
  const result = map.getFeature(hit.layerIndex, hit.fid, {
    includeGeometry: false,
    includeBinary: false,
    includeNull: true,
  });
  if (result.ok && result.feature) {
    const attrs = JSON.parse(result.feature.propertiesJson);
    // attrs + schema.fields -> 属性表/详情面板
  }
}
```

GPKG 多图层加载时，宿主应保留 `layerIndex` 与 `layerName` 的对应关系，但后续属性查询不再需要自己拼 path：

```ts
const idx = map.addVectorLayer(gpkgPath, style, undefined, 0, 0, undefined, 4000, 'city');
const info = map.getFeature(idx, fid);
```

## 14. 实施阶段

### P0：文件源统一查询

- `gcbridge::vectorListLayers/vectorLayerSchema/vectorGetFeature`。
- `NativeVector.listLayers/getLayerSchema/getFeature` 双平台接线。
- GPKG 路由复用 `gpkgGetFeature`。
- 保留旧 `getFeatureAttributes(path, fid)` 并标注兼容语义。

### P1：地图层注册表与地图门面

- `VectorLayer` 增加 resolved path / source layer / driver / kind。
- `VectorLoader` 回填在线与 inline 缓存路径。
- `NativeMapView.getVectorLayerSchema/getFeature` 双平台接线。
- 多图层未绑定层名时返回 `LAYER_AMBIGUOUS`。

### P2：体验与批量能力

- `getFeatures(layerIndex, fids, options)` 批量查询。
- `getFeatureAsync` 平台包装，避免 KML/DXF 阻塞 UI。
- 属性投影 `propertyKeys` 和二进制开关的完整实现。
- 可选：lite GeoJSON 属性旁路缓存，需单独评估内存上限。

## 15. 验收项

1. GPKG 多子图层、相同 FID 场景下，`layerIndex + fid` 必须命中正确图层。
2. GeoJSON 属性 `string/number/boolean/null` 类型保持；int64 超安全范围转字符串。
3. SHP `.shx` 随机读取按 FID 回取；KML/DXF 首次查询可降级为后台任务。
4. 地图 `getFeature` 与 `pickVector`/`featureGeometry` 的 `fid` 完全一致。
5. overlay 查询返回 `OVERLAY_NO_ATTRIBUTES`，不影响拾取和几何高亮。
6. lite 所有新接口返回 `LITE_UNSUPPORTED`，不崩溃、不静默返回空对象。
7. 在线 GeoJSON 和 inline GeoJSON 查询使用缓存文件，不重复联网。
8. 属性写回后再次查询能读到新值，缓存正确失效。
9. Android 与 Harmony 的 JSON 字段名、错误码、类型归一完全一致。

## 16. 未决问题

- `Feature.id` 与 GDAL FID 的映射在 GeoJSON 顶层 `id`、`properties.id`、`properties.__fid` 三种来源下需要固定优先级。
- 字段名大小写和重名策略需与 OGR `GetFieldIndex` 行为对齐，并在 Schema 中给出稳定名称。
- 二进制字段默认省略是否影响既有 GPKG 调用方，需要在 API 文档中明确。
- 批量查询是否需要限制单次 FID 数量，避免一次请求生成超大 JSON。
- 在线 GeoJSON 缓存路径是否允许对外返回；当前建议仅内部注册，不把沙箱路径暴露给宿主。

## 17. 关联代码与文档

- 当前渲染属性裁剪：`vendor/GlobeCore/globecore/src/main/cpp/vector/VectorReader.h`
- 拾取几何与 FID：`vendor/GlobeCore/globecore/src/main/cpp/vector/VectorGeometry.h`
- Harmony 拾取门面：`vendor/GlobeCore/globecore-harmonyos/library/src/main/ets/NativeMapView.ets`
- 文件属性门面：`vendor/GlobeCore/globecore-harmonyos/library/src/main/ets/NativeVector.ets`
- GPKG 门面：`vendor/GlobeCore/globecore-harmonyos/library/src/main/ets/NativeGpkg.ets`
- 共享 GPKG 实现：`vendor/GlobeCore/globecore/src/main/cpp/bridge/gpkg_io.cpp`
- 共享文件 IO 实现：`vendor/GlobeCore/globecore/src/main/cpp/bridge/vector_io.cpp`
- 图层元信息：`vendor/GlobeCore/globecore/src/main/cpp/bridge/layer_info.cpp`
- 现有 GPKG 设计：`vendor/GlobeCore/docs/design/generic-geopackage-facade-api-design.md`
- 现有 GeoJSON 入口：`vendor/GlobeCore/docs/design/geojson-layer-api-proposal.md`
