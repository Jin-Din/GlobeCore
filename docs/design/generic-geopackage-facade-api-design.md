# @Jin 通用 GeoPackage CRUD 门面 API 设计方案

> 日期：2026-12-05  
> 分支：`feature/generic-geopackage-api`  
> 状态：设计已转入实施；Harmony full/lite 已构建并通过真机 CRUD/lite 边界验证；Android 代码已接线，AAR 链接被本机缺失的 `libcurl.a` 阻塞。  
> 范围：Android Kotlin/JNI 与 HarmonyOS ArkTS/NAPI；桌面端继续由 C++ 直接调用共享核心。

> 2026-12-05 验证进度：Harmony full/lite HAR 与 Demo HAP 构建通过。真机 `5KLBB25911200313` full CRUD 自测 18 项全过，`mytest.gpkg` 子图层 7/7 加载；lite CRUD 返回 `LITE_UNSUPPORTED`。full ELF 确认含 `GDALOpen`、`RegisterOGRLIBKML`，lite ELF 无 GDAL/OGR 符号且保留 `readLiteGeoJsonFile`。Android Kotlin 编译及 `gpkg_io.cpp`、`GpkgJni.cpp` 编译单元通过；AAR 链接因缺少 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a` 受阻，Android 运行回归未执行。

## 1. 结论与设计边界

本方案把 GeoPackage 作为**任意 OGR 图层容器**提供给宿主程序，接口以 `path + layerName + FID + GeoJSON` 为核心，不绑定 `tracks/photos` 等业务表。

- 一次 API 调用完成一次操作；不向 ArkTS/Kotlin 暴露 GDAL dataset 指针、句柄或跨调用事务。
- 通用 CRUD 需要 **full**（链接 GDAL/OGR GPKG 驱动）。lite 保留同名安全门面，返回 `LITE_UNSUPPORTED`，不崩溃。
- Android 与 Harmony 使用相同的方法名、参数顺序、字段语义和 JSON 返回模型；JNI/NAPI 只做参数转换。
- 公共门面用 JSON 文本作为跨 Native 边界的数据载体，避免 Kotlin 与 ArkTS 出现两套不兼容对象模型。宿主可在应用层将结果 JSON 解析为本地类型。
- `NativeMapView.addVectorLayer(..., layerName)` 是地图读取/渲染入口，不属于数据库 CRUD；继续与 `NativeGpkg` 并存。
- GeoPackage 瓦片表、任意 SQL 执行、跨格式转换、跨调用事务、业务七表 schema 均不纳入本版通用门面。

## 2. 当前接口与实现状态

| 接口/能力 | Harmony 当前状态 | Android 当前状态 | 共享核心状态 |
|---|---|---|---|
| `NativeGpkg.selfTest(path)` | 已从正式 ArkTS 门面和 NAPI 导出面移除；Demo 自测改为调用公开 CRUD | 无 | 仅保留的旧内部实现不作为稳定 API |
| `NativeGpkg.listLayers(path)` | full/lite 构建通过；full 真机可用 | facade 已接入共享调度器，Kotlin 编译通过 | `gpkgListLayers` 已实现；公开 facade 返回统一 envelope |
| `NativeGpkg.layerStyle(path, layer)` | full 真机通过并解析默认 SLD 子集 | facade 已接入共享调度器，Kotlin 编译通过 | `gpkgGetLayerStyle` 已实现，解析 `layer_styles` 的 SLD 单符号子集 |
| `NativeMapView.addVectorLayer(..., layerName)` | 真机 7/7 业务子图层独立加载 | 已有 | 已透传到 `GlobeEngine` / OGR 子图层过滤 |
| 建库、建层、字段和要素 CRUD | 14 个 API；full 真机 18 项自测通过 | 14 个同语义 Kotlin 方法已接 JNI dispatcher，Kotlin 编译通过；AAR 链接受缺失 `libcurl.a` 阻塞 | 共享 `gpkgFacadeCall` 已加入 |
| lite 行为 | lite 真机确认返回 `LITE_UNSUPPORTED` | Android full only；不定义 lite 变体 | Harmony LITE 返回结构化错误 |

### 2.1 已实现的共享 C++ 函数

下列内部函数均在 `gcbridge` 中声明，Harmony lite 有对应桩。它们是门面接线的实现基础，不等于 Kotlin/ArkTS CRUD API 已公开。

| C++ 函数 | 当前职责 | 当前返回约定 |
|---|---|---|
| `gpkgCreate(path, overwrite)` | 创建空 GeoPackage | `{"ok":true}` 或 `{"ok":false,"error":"..."}` |
| `gpkgListLayers(path)` | 列图层、SRS、字段、要素数、样式标记 | JSON 图层数组；打不开返回空串 |
| `gpkgGetLayerStyle(path, layer)` | 读默认 SLD 样式 | `{ok,found,...}` JSON；无可读样式为 `found:false` |
| `gpkgCreateLayer(path, layer, geomType, epsg, fieldsJson)` | 建空间图层或纯属性表 | `{ok:true}` / `{ok:false,error}` |
| `gpkgDeleteLayer(path, layer)` | 删除子图层 | `{ok:true}` / `{ok:false,error}` |
| `gpkgCreateField(path, layer, name, type, width)` | 新增字段 | `{ok:true}` / `{ok:false,error}` |
| `gpkgDeleteField(path, layer, name)` | 删除字段 | `{ok:true}` / `{ok:false,error}` |
| `gpkgInsertFeature(path, layer, featureJson)` | 插入单个 Feature | `{ok:true,fid}` / `{ok:false,error}` |
| `gpkgInsertFeatures(path, layer, featureCollectionJson)` | 事务批量插入 | `{ok:true,inserted}` / `{ok:false,error}`；单条失败整批回滚 |
| `gpkgUpdateFeature(path, layer, fid, featureJson)` | 按 FID 更新属性和/或几何 | `{ok:true}` / `{ok:false,error}` |
| `gpkgDeleteFeature(path, layer, fid)` | 按 FID 删除要素 | `{ok:true}` / `{ok:false,error}` |
| `gpkgReadFeatures(path, layer, bbox, limit, offset)` | 范围与分页读取 | GeoJSON FeatureCollection，附 `total`；打开失败返回空串 |
| `gpkgGetFeature(path, layer, fid)` | 按 FID 读取单要素 | GeoJSON Feature；当前未命中或打开失败返回空串 |

## 3. 公共门面目标模型

### 3.1 返回结果

所有门面方法在 Kotlin/ArkTS 侧返回**JSON 字符串**。正式门面统一使用以下判别结构：

```json
{"ok":true,"data":{}}
{"ok":false,"error":{"code":"LAYER_NOT_FOUND","message":"图层不存在"}}
```

`data` 的具体值由方法定义。写操作保持当前 `ok/fid/inserted` 的信息量；接线时把它们放入 `data`。读操作也使用同一外层结构，消除当前“空串、JSON 数组、Feature、错误对象”混用导致的歧义。

公开的 `NativeGpkg.listLayers/layerStyle` 已切换到统一结果 envelope；原始 `gcbridge::gpkg*` 仍保持内部 JSON 结构供诊断自测复用。本分支尚未发布稳定版本，接线验证后需确认 Demo 和 API 文档均按 `data` 解包。

### 3.2 公共 JSON 类型

```typescript
type GpkgReply<T> =
  | { ok: true; data: T }
  | { ok: false; error: { code: string; message: string } };

type GpkgGeometryType =
  | 'none' | 'point' | 'linestring' | 'polygon'
  | 'multipoint' | 'multilinestring' | 'multipolygon';

type GpkgFieldType = 'string' | 'int' | 'int64' | 'real' | 'bool' | 'binary' | 'date';

interface GpkgField {
  name: string;
  type: GpkgFieldType;
  width?: number; // <= 0 或省略：不设宽度
}

interface GpkgLayerInfo {
  name: string;
  geomType: string; // OGR 原始类型名，如 Point、MultiPolygon、None
  geomKind: 'point' | 'line' | 'polygon' | 'none'; // 稳定的大类
  epsg: number; // 未知或无 authority code 时为 0
  featureCount: number;
  hasDefaultStyle: boolean;
  styleName?: string;
  fields: GpkgFieldInfo[];
}

interface GpkgFieldInfo {
  name: string;
  type: GpkgFieldType;
  width: number;
}

interface GpkgBbox {
  minLon: number;
  minLat: number;
  maxLon: number;
  maxLat: number;
}
```

Feature 输入采用 RFC 7946 GeoJSON `Feature`；批量输入采用 `FeatureCollection`。属性值支持 null、字符串、整数、实数、布尔；binary 字段使用 base64 字符串；date 字段使用 ISO 8601 字符串。

## 4. 完整门面接口清单

下表中的方法名与参数顺序在 Android 和 Harmony 保持一致。签名是宿主层概念签名；JNI/NAPI 将字段/Feature 对象序列化为 JSON，调用既有 `gcbridge::gpkg*` 函数。

| # | 方法与状态 | 目标签名（Kotlin / ArkTS） | `data` / 成功内容 | 关键语义 |
|---:|---|---|---|---|
| 1 | `create`（封装待接） | `create(path: String, overwrite: Boolean = false): String` | `{path}` | `overwrite=false` 且文件存在时报 `FILE_EXISTS`；显式 true 才覆盖。实现前增加可观测错误码。 |
| 2 | `deleteDatabase`（新增核心及门面） | `deleteDatabase(path: String): String` | `{path, deleted}` | 删除整库及 SQLite `-wal/-shm` sidecar；关闭本进程写入后操作。目标文件已不存在时幂等成功，返回 `deleted:false`；删除成功返回 `deleted:true`。路径非法或删除失败返回结构化错误。 |
| 3 | `listLayers`（已有，结果格式待统一） | `listLayers(path: String): String` | `GpkgLayerInfo[]` | 空库返回空数组；打不开返回 `FILE_OPEN_FAILED`，不可与合法空库混淆。 |
| 4 | `layerStyle`（已有，结果格式待统一） | `layerStyle(path: String, layer: String): String` | `{found, layer, geomType, fill?, fillOpacity?, stroke?, strokeWidth?, strokeOpacity?, pointSize?, labelField?, labelSize?, labelColor?}` | 没有 `layer_styles` 或无可解析 SLD 是成功且 `found:false`；层不存在报 `LAYER_NOT_FOUND`。当前只支持 SLD 单符号子集。 |
| 5 | `createLayer`（门面待接） | `createLayer(path, layer, geomType, epsg: Int = 4326, fieldsJson: String = "[]"): String` | `{layer}` | `geomType` 限上表；`none` 建属性表；空间层 `epsg<=0` 归一到 4326；字段名不得为 `fid/geom` 或重复。 |
| 6 | `deleteLayer`（门面待接） | `deleteLayer(path, layer): String` | `{layer, deleted:true}` | 图层不存在报 `LAYER_NOT_FOUND`；不自动删除整个数据集。 |
| 7 | `createField`（门面待接） | `createField(path, layer, name, type, width: Int = 0): String` | `{layer, field}` | `bool` 落为 OGR Integer；`date` 映射 OGR DateTime；binary 输入值须 base64。 |
| 8 | `deleteField`（门面待接） | `deleteField(path, layer, name): String` | `{layer, field, deleted:true}` | 不支持的 GDAL/GPKG 删字段能力返回 `UNSUPPORTED_OPERATION` 或 `OGR_ERROR`，不静默成功。 |
| 9 | `insertFeature`（门面待接） | `insertFeature(path, layer, featureJson: String): String` | `{fid}` | 返回真实 OGR FID。当前核心用 `properties.__fid` 指定正数 FID；正式 API 建议使用 GeoJSON 顶层 `Feature.id`，并在迁移期兼容 `__fid`，两者冲突时报 `FID_CONFLICT`。 |
| 10 | `insertFeatures`（门面待接） | `insertFeatures(path, layer, featureCollectionJson: String): String` | `{inserted}` | 一次事务；全部成功才提交，任意一条失败全部回滚。正式输入统一为 FeatureCollection；当前核心额外接受数组，Facade 可暂时兼容。 |
| 11 | `updateFeature`（门面待接） | `updateFeature(path, layer, fid: Long, featureJson: String): String` | `{fid, updated:true}` | 仅更新 JSON 中出现的属性；geometry 缺省保持原值，显式 `geometry:null` 清空；properties 中 FID 不可覆盖参数 `fid`。 |
| 12 | `deleteFeature`（门面待接） | `deleteFeature(path, layer, fid: Long): String` | `{fid, deleted:true}` | FID 必须为正数；不存在报 `FEATURE_NOT_FOUND`。当前核心需确认 GDAL 对不存在 FID 的删除返回值，再固定契约。 |
| 13 | `readFeatures`（门面待接） | `readFeatures(path, layer, bbox: GpkgBbox? = null, limit: Int = 0, offset: Int = 0): String` | `{featureCollection, total}` | bbox 为 WGS84；null 表示不过滤；`limit<=0` 不限量；offset<0 归一为 0；total 是 bbox 过滤后、分页前数量。几何读取结果统一 WGS84。 |
| 14 | `getFeature`（门面待接） | `getFeature(path, layer, fid: Long): String` | GeoJSON Feature 或 null | 未命中是 `ok:true,data:null`；打不开/参数错误走 error。当前核心对两者都返回空串，需在稳定门面前区分。 |

`String` 返回值统一是 `GpkgReply<T>` 的 JSON 序列化文本。Kotlin 可在 `NativeGpkg` 之外增加可选的 `parseReply<T>()` 辅助，不改变 JNI 契约；ArkTS 同理。不要让 JNI 与 NAPI 各自重新实现 OGR 逻辑。

### 4.1 不属于 CRUD 的现有地图加载接口

```kotlin
NativeMapView.addVectorLayer(path, style, ..., layerName = "roads")
```

Harmony 使用相同语义的 `NativeMapView.addVectorLayer(..., layerName)`。空串表示沿用原有整数据源读取行为；非空时仅读指定子图层。该接口不创建或修改 GPKG，只负责把现有数据加载为地图图层。

## 5. 参数、字段和坐标约定

### 5.1 几何类型与 EPSG

- 支持 Point、LineString、Polygon、MultiPoint、MultiLineString、MultiPolygon 和 `none`。
- 空间字段按 Z 几何创建；GeoPackage 的 Z 值尽可能保留。M 值不承诺跨平台保留。
- 采用 RFC 7946：公共 Feature 输入和输出坐标均为 WGS84 经度/纬度；写入非 EPSG:4326 图层前必须由核心投影到图层 SRS，读取时已投影到 WGS84。
- **当前缺口**：核心读路径会转 WGS84，但 `applyGeometry()` 写路径目前直接把 GeoJSON 坐标写入目标层，未按层 SRS 重投影。该项必须在公开 CRUD 前修复并加 EPSG:4326/3857 双向用例。
- `readFeatures` bbox 同样定义为 WGS84；核心已有转换 bbox 到源 SRS 的处理。

### 5.2 字段类型

| 公共类型 | OGR 映射 | JSON 表示 | 说明 |
|---|---|---|---|
| `string` | OFTString | string/null | 默认文本字段 |
| `int` | OFTInteger | integer/null | 32 位范围由 OGR 校验 |
| `int64` | OFTInteger64 | integer/null | JSON 数值精度由宿主运行时负责；超过安全整数范围时需约定字符串输入 |
| `real` | OFTReal | number/null | 非有限数输出 null |
| `bool` | OFTInteger | boolean 或 0/1/null | 读侧当前输出整数；门面实现应归一为 boolean 或明确保留 0/1 |
| `binary` | OFTBinary | base64 string/null | 非字符串或无效 base64 返回 `INVALID_FIELD_VALUE` |
| `date` | OFTDateTime | ISO 8601 string/null | 当前 date/time/datetime 均映射 OFTDateTime，需在文档中保持此实际限制 |

保留字段 `fid`、`geom` 禁止通过 `createField` 创建；字段名大小写由 GPKG 驱动处理。

### 5.3 FID 与更新

- 输出 GeoJSON Feature 的顶层 `id` 是 GeoPackage FID。
- 正式公共 API 用顶层 `Feature.id` 写入显式 FID；兼容当前 `properties.__fid` 输入一段迁移期，写入后不得把 `__fid` 当业务属性存储。
- 更新始终以方法参数 `fid` 为准。Feature 中的 `id` 若存在必须相等，否则报 `FID_CONFLICT`。
- 插入不提供 id 时由 GPKG 自动分配并在结果中返回；显式 id 冲突返回 `FID_CONFLICT`。

## 6. 错误码和并发契约

公共错误 JSON：

```json
{"ok":false,"error":{"code":"LAYER_NOT_FOUND","message":"图层不存在: roads"}}
```

第一版错误码：`INVALID_ARGUMENT`、`FILE_NOT_FOUND`、`FILE_EXISTS`、`FILE_OPEN_FAILED`、`DRIVER_UNAVAILABLE`、`LAYER_NOT_FOUND`、`LAYER_EXISTS`、`FIELD_NOT_FOUND`、`FIELD_EXISTS`、`INVALID_SCHEMA`、`INVALID_GEOJSON`、`INVALID_FIELD_VALUE`、`FEATURE_NOT_FOUND`、`FID_CONFLICT`、`UNSUPPORTED_OPERATION`、`LITE_UNSUPPORTED`、`OGR_ERROR`。

- 不跨 JNI/NAPI 抛异常；每次调用返回成功或错误 JSON。
- 写调用在进程内按规范化文件路径互斥；不承诺跨进程锁和多进程事务隔离。
- `insertFeatures` 是首版唯一公开事务边界；不暴露 begin/commit/rollback 句柄。
- 重投影、建层、字段类型或 GDAL 驱动错误必须保留具体诊断文本，同时提供稳定 `code`。
- `deleteDatabase` 应先确认数据集不在本进程写入，再删除数据库与 sidecar；禁止通过 `create(overwrite=true)` 隐式替代用户删除操作。

## 7. 逐平台接线设计

### HarmonyOS NEXT

1. 在 `napi_gpkg_io.cpp` 为 #4–#14 增加薄封装；复用 `gcbridge::gpkg*`，统一将 ArkTS 对象/参数转换成 JSON 和基础类型。
2. 扩展 `index.d.ts`，新增稳定 `nativeGpkgCreate/DeleteDatabase/CreateLayer/...` 导出声明。
3. `NativeGpkg.ets` 导出同名静态方法，负责默认值、参数校验和 JSON 返回约定。
4. lite stub 的读写方法全部返回结构化 `LITE_UNSUPPORTED`，不返回空串伪装空库。
5. 将 `selfTest` 标成 Demo/诊断专用，不放进稳定 `index.d.ts`；以后迁入 Demo 私有测试桥，或仅保留 debug 编译。

### Android

1. 在 `GpkgJni.cpp` 增加与 Harmony 相同的 CRUD JNI 方法；JNI 只做字符串/数值转换。
2. Kotlin `NativeGpkg` 暴露相同方法名与参数顺序；对 optional bbox/default 参数由 Kotlin 普通函数处理，再调用 private external JNI 方法，避免依赖 JNI 默认参数。
3. JNI 失败返回统一错误 JSON，不用 `null` 与 Harmony 空字符串表示业务错误。
4. Android full 构建依赖 GDAL/OGR GPKG 驱动；lite/不带 GDAL 的变体应提供同码 `LITE_UNSUPPORTED` 或在构建层禁止调用。

### 桌面

桌面不需要 JNI/NAPI 门面，业务可直接调用 `gcbridge`。仍需确认 GDAL 构建启用了 GPKG 驱动并跑核心 CRUD 集成验证。

## 8. 分阶段下一步任务

- [x] **A：门面 API 盘点与设计**：本文覆盖现有接口、全部共享核心函数、目标签名、JSON 契约和平台接线。
- [x] **B：定稿核心数据契约**：WGS84 写入/读取、顶层 Feature `id` 与旧 `properties.__fid` 兼容、统一 JSON 信封、未命中 FID 的 `data:null` 已由 Harmony 真机闭环验证。
- [x] **C：Harmony full/lite 门面**：14 个同语义门面方法均构建通过；full 真机 18 项 CRUD 检查全过，lite 真机返回 `LITE_UNSUPPORTED`；诊断自测从 NAPI 注册表与 `index.d.ts` 移除，Demo 直接调用公开门面。
- [ ] **D：Android full 门面**：Kotlin 与 JNI/C++ 编译单元通过；AAR 链接缺少 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a`，补齐 Android 原生依赖后再跑 AAR 和 Android 运行用例。
- [ ] **E：跨平台回归**：Harmony full/lite 已完成相应真机覆盖；Android 侧待 AAR 可链接后用同一组输入/输出用例回归。
- [ ] **F：旧业务适配迁移（P3）**：先双写新旧七表并逐表比较 schema、FID、JSON 列、BLOB、原子替换；确认一致后再切换旧 `geopackage_io.cpp` 写路径。
- [x] **G：文档同步**：Android/Harmony API HTML、README、改造记录与本设计清单已同步；提交与发版留到 Android 回归和旧业务迁移决策完成后。
- [ ] **可选样式专项**：扩展 QML/SLD 解析以支持分类渲染、字体权重、文字缓冲等；它不阻塞 CRUD 门面。

## 9. 当前差异与后续边界

1. 公共门面已封装原始 `gpkg*` 核心并统一错误信封；旧内部函数在 native 层仍保留其历史返回形式，平台调用应统一经过 `gpkgFacadeCall`。
2. Android 完整 AAR 尚不能链接：本工作区缺少 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a`。这是当前跨平台运行验证的唯一已确认环境阻塞点；Kotlin 与新增 C++ 编译单元已分别编译通过。
3. 二进制值通过 base64 字符串承载；超出宿主 JSON 安全整数精度的 64 位整数、M 坐标和跨进程写锁不在本版保证范围。
4. 旧七表业务 GPKG 仍由专用适配层读写；新门面不自动迁移既有文件。迁移需要单独做 schema/FID/JSON/BLOB/原子替换对比（任务 F）。
5. QGIS 样式当前只解析 `layer_styles` 中 SLD 单符号子集；分类/分级、规则渲染和 QML 解析属可选样式专项，不阻塞 CRUD。

## 10. 本轮验证命令与结果（2026-12-05）

Harmony HAR：

```powershell
$env:DEVECO_SDK_HOME='C:\Program Files\Huawei\DevEco Studio\sdk'
& 'C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat' --mode module clean --no-daemon
& 'C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat' `
  --mode module -p module=globecore@default -p product=default -p buildMode=full createVersionedHar --no-daemon
& 'C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat' --mode module clean --no-daemon
& 'C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat' `
  --mode module -p module=globecore@default -p product=default -p buildMode=lite createVersionedHar --no-daemon
```

lite/full 共用 native 输出目录；切换形态前必须运行 `hvigorw --mode module clean --no-daemon`，避免复用另一形态的 `.so`。Demo full HAP：清理后运行 `hvigorw --mode module -p product=default -p buildMode=full assembleHap --no-daemon`。
真机完整命令、自动化场景 `gpkg-self-test`、`gpkg-sublayers` 和 `gpkg-lite-check` 见 `demo/GlobeCoreDemo/README.md`。

- full HAR/HAP 均构建成功；full native 未 strip ELF 有 `GDALOpen`、`RegisterOGRLIBKML`。
- lite HAR/HAP 均构建成功；lite native 未 strip ELF 不含 GDAL/OGR 符号并保留 `readLiteGeoJsonFile`。
- 真机 full：`GPKG_SELFTEST` 报告 `ok:true`，18 个 CRUD 检查全部通过；`GPKG_SUBLAYERS` 加载 7/7 业务层。
- 真机 lite：`GPKG_LITE_CHECK {"ok":true,"code":"LITE_UNSUPPORTED"}`。
- 真机 Demo 编辑闭环（2026-12-05，`5KLBB25911200313`）：从随包 `mytest.gpkg` 复制工作副本后幂等创建 `edit_points/edit_lines/edit_polygons` 三图层（EPSG:4326，均带 `name`）；点/线/面绘制分别落库，点/线/面均通过两次点击平移写回，按 FID 删除点/线要素后对应图层清空；强制停止并重启后仍回读已落库要素。Demo 用法见 `demo/GlobeCoreDemo/README.md` 的「GeoPackage 绘制编辑」。
- Android：`:globecore:compileDebugKotlin` 与 `gpkg_io.cpp`、`GpkgJni.cpp` 编译单元通过；AAR 因缺少 `libcurl.a` 未完成，尚无 Android 运行结果。
- 模式切换验证发现：full/lite CMake cache 分开，但 native `.so` 输出路径共用；不清理时 Ninja 可能把上一形态的产物视为最新。所有复跑命令须在切换形态前先 `clean`。

