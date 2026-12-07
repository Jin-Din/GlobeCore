# 通用 GeoPackage 读写 API 改造分析方案（@Jin 提案）

> 最后更新：2026-12-03
> 状态：@Jin P1 已落地并通过真机闭环（2026-12-02 C++ 通用核心 + full/lite 构建接线；2026-12-03 HarmonyOS NEXT 真机真实 `.gpkg` CRUD 24 项全过）；P2 已完成 Harmony 子图层枚举/按层加载/QGIS 默认样式（2026-12-03），Android JNI 待补；分期计划见第 8 节
> 关联文件：`bridge/geopackage_io.cpp`（现状业务实现）、`bridge/vector_io.cpp`（通用矢量 IO 雏形）、`bridge/bridge_api.h`（双平台共享核心声明）、`ohos/lite_gdal_stubs.cpp`（LITE 桩）
> 关联文档：`docs/design/geopackage-schema.md`（现有七表业务 schema）、`docs/design/upstream-sync-assessment.md`（LITE 与 GPKG 冲突评估）

## 1. 现状与问题

### 1.1 现有实现的耦合点

`bridge/geopackage_io.cpp` 把「GeoPackage 容器能力」和「MobileMap 工程业务模型」焊死在同一层：

- 表名硬编码为七张业务表（tracks/measures/photos/media_groups/survey_plots/project_meta/layer_refs），列名、列宽、JSON 键映射全部写死；
- 只支持「整库 Project JSON → 整文件重写」一种模式（tmp+rename 全量重建），没有单要素增删改、没有按图层读写的入口；
- JNI 函数（`Java_com_zys_mobilemap_project_GeoPackageWriter_*`）直接写在 .cpp 里，**未进入 `gcbridge` 命名空间、未在 `bridge_api.h` 声明**，不符合本库「纯 std 核心 + 双平台薄封装」的桥接约定；
- 鸿蒙侧没有对应 NAPI 导出（上游 0.1.5 的 `napi_geopackage.cpp` 尚未同步），当前 Harmony 端实际无法调用该能力；
- 强依赖真 GDAL/OGR，LITE 构建下该文件不编入，没有对应的桩符号。

### 1.2 可复用的现成基础

`bridge/vector_io.cpp` 已按 `gcbridge` 模式实现了**与业务无关、对所有 OGR 驱动（含 GPKG）生效**的能力：

- `readVectorFeatures`（空间过滤 + 字段白名单 + 抽稀）、`queryVectorFeatures`（OGR SQL）、`countVectorFeatures`、`updateFeatureAttributes`（按 FID 改属性）、`getFeatureAttributes`（按 FID 取属性，带只读句柄 LRU 缓存，按 mtime/size 失效）；
- JSON 文本作为 JNI/NAPI 唯一传输格式；Android 端 `#ifndef __OHOS__` JNI 薄封装、鸿蒙端 `napi_vector_io.cpp` 调同一核心，双端逐字节一致。

结论：**通用读能力已具备 70%，缺的是通用写侧（建库/建表/插要素/改几何/删要素/删表/事务）和 GPKG 专属入口**，以及把业务七表实现下沉为通用 API 之上的适配层。

## 2. 改造目标与非目标

### 目标

1. C++ 核心层提供与业务模型无关的通用 GeoPackage（并兼容任意 OGR 矢量数据源）CRUD：数据集、图层/schema、要素三级操作；
2. 统一走 `gcbridge` + `bridge_api.h` 纯 std/JSON 接口，Android JNI 与 Harmony NAPI 各出一份薄封装；
3. 现有七表工程读写**行为与磁盘格式完全不变**，改为在通用 API 之上重写的业务适配层；
4. LITE 下按既有桩约定补同名符号（false/空串/中文 error），不崩溃、不引入 GDAL 链接依赖；
5. 要素传输采用标准 **GeoJSON（RFC 7946）**，应用层无需知道库内私有 JSON 约定。

### 非目标

- 不做 GeoPackage 瓦片表（`gpkg_tile_matrix`/瓦片 pyramid）读写，瓦片缓存继续走 MBTiles 后端；
- 不做跨数据源格式转换（shp→gpkg 等），需要时应用层用「读 shp + 建 gpkg + 批量插」组合实现；
- 不做 SQLite 直连 SQL 执行门面（`queryVectorFeatures` 的 OGR SQL 已覆盖查询；DDL 需求用结构化 API 表达）；
- 不改变现有七表 .gpkg 的磁盘 schema 与 Project JSON 契约。

## 3. 总体架构

```
应用层  Kotlin NativeGpkg 门面          ArkTS NativeGpkg 门面
          │ JNI 薄封装                     │ NAPI 薄封装
          ▼                                ▼
桥接层  jni_gpkg_io.cpp (#ifndef __OHOS__)  ohos/napi_gpkg_io.cpp
          └──────────────┬─────────────────┘
                         ▼  纯 std::string / vector / JSON 文本
核心层  bridge_api.h（gcbridge 声明）
        bridge/gpkg_io.cpp（通用 GPKG/OGR CRUD，full 构建编入）
        bridge/geopackage_io.cpp（七表业务适配层，改为调 gpkg_io）
        bridge/vector_io.cpp（既有通用读/SQL/属性回写，复用）
                         │
                         ▼
                 GDAL/OGR GPKG 驱动（libgdal.a + libsqlite3.a）

LITE 构建：gpkg_io.cpp 不编入，lite_gdal_stubs.cpp 补 gcbridge 同名桩
```

分层职责：

- **gpkg_io.cpp（新增，通用层）**：只认 path/layerName/FID/GeoJSON，不知道 tracks/photos 等任何业务词；
- **geopackage_io.cpp（保留，业务层）**：Project JSON ↔ 七表的映射、SetFID 业务 id、tmp+rename 原子替换、照片 BLOB 继承策略，全部收敛为对通用层的编排调用；
- **平台封装层**：只做 jstring/napi_value 与 std 类型互转，不含逻辑。

## 4. 通用 C++ API 设计（bridge_api.h 新增段）

统一约定：

- 写操作返回 JSON 结果串 `{"ok":true,"fid":12}` 或 `{"ok":false,"error":"中文错误"}`，比 bool 携带更多诊断信息；读操作空串仍表示「打不开」（与现有 JNI null 语义对齐）；
- 几何统一用 GeoJSON geometry 对象传输；属性用 GeoJSON properties 对象；二进制字段用 base64 字符串（约定键后缀或字段类型表识别）；
- 坐标系传 EPSG 代码（int，默认 4326），内部 `OGRSpatialReference::ImportFromEPSG` + `OAMS_TRADITIONAL_GIS_ORDER`；
- 几何类型传小写字符串：`point/linestring/polygon/multipoint/multilinestring/multipolygon/none`（none = 纯属性表）；
- 字段类型传小写字符串：`string/int/int64/real/bool/binary/date`，映射 OFTString/OFTInteger/OFTInteger64/OFTReal/OFTInteger(0/1)/OFTBinary/OFTDateTime。

### 4.1 数据集与图层（DDL）

```cpp
namespace gcbridge {

/// 新建空 GPKG（overwrite=true 时先删已存在文件）；返回 {"ok":...}
std::string gpkgCreate(const std::string &path, bool overwrite);

/// 图层清单与 schema：[{"name":"tracks","geomType":"LineString","epsg":4326,
///                      "featureCount":120,"fields":[{"name":"...","type":"...","width":0}]}]
std::string gpkgListLayers(const std::string &path);

/// 建图层；fieldsJson 为 [{"name":"name","type":"string","width":256}, ...]；
/// geomType="none" 建 wkbNone 属性表；返回 {"ok":...}
std::string gpkgCreateLayer(const std::string &path, const std::string &layer,
                            const std::string &geomType, int epsg,
                            const std::string &fieldsJson);

/// 删图层（GDALDataset::DeleteLayer）；返回 {"ok":...}
std::string gpkgDeleteLayer(const std::string &path, const std::string &layer);

/// 字段增删（OGR Layer CreateField/DeleteField）
std::string gpkgCreateField(const std::string &path, const std::string &layer,
                            const std::string &name, const std::string &type, int width);
std::string gpkgDeleteField(const std::string &path, const std::string &layer,
                            const std::string &name);

} // namespace gcbridge
```

### 4.2 要素 CRUD

```cpp
/// 插单要素；featureJson 为 GeoJSON Feature：
/// {"type":"Feature","geometry":{...},"properties":{"name":"x"}}
/// 返回 {"ok":true,"fid":新fid}；properties 含 "__fid" 时按 SetFID 显式落盘（业务 id 持久化场景）
std::string gpkgInsertFeature(const std::string &path, const std::string &layer,
                              const std::string &featureJson);

/// 批量插（内部 StartTransaction/Commit 包裹，失败 Rollback），返回 {"ok":...,"inserted":n}
/// FeatureCollection 一次调用，避免逐要素事务导致的 rtree 重复更新开销
std::string gpkgInsertFeatures(const std::string &path, const std::string &layer,
                               const std::string &featureCollectionJson);

/// 按 FID 改要素（OGR GetFeature + SetGeometry + SetField + SetFeature）；
/// featureJson 中缺省的字段/几何保持原值；返回 {"ok":...}
std::string gpkgUpdateFeature(const std::string &path, const std::string &layer,
                              long long fid, const std::string &featureJson);

/// 按 FID 删要素（OGRLayer::DeleteFeature）
std::string gpkgDeleteFeature(const std::string &path, const std::string &layer,
                              long long fid);

/// 按图层读要素（GeoJSON FeatureCollection）；四至 NaN 不过滤；
/// limit 分页（0=不分页），返回体带 "total"
std::string gpkgReadFeatures(const std::string &path, const std::string &layer,
                             double minLon, double minLat, double maxLon, double maxLat,
                             int limit, int offset);

/// 按 FID 取单要素（GeoJSON Feature），未命中返回空串
std::string gpkgGetFeature(const std::string &path, const std::string &layer,
                           long long fid);

} // namespace gcbridge
```

说明：

- 几何互转直接用 GDAL 自带 `OGR_G_CreateGeometryFromJson` / `OGR_G_ExportToJson`，Z 值保留，不自写 WKB 解析；
- 既有 `queryVectorFeatures(path, sql)` 继续作为复杂条件查询入口（GPKG 下走 SQLite 方言，可 `WHERE fid IN ...`、属性过滤、`LIMIT`），不重复造查询 DSL；
- 既有 `updateFeatureAttributes` 保留（纯属性回写、句柄缓存场景更轻），新 `gpkgUpdateFeature` 覆盖「含几何修改」的全量更新。

### 4.3 事务策略：不暴露句柄，用批量 API 代替

备选方案是「open session 返回句柄 id，跨调用持有 GDALDataset」，但会引入句柄表、并发关闭、跨线程归属等生命周期问题。本方案：

- 常规调用保持「每次 open→操作→close」无状态模式，写句柄不进只读 LRU；
- 批量写由 `gpkgInsertFeatures` 在单次调用内部包事务，满足导入性能；
- 后续若确有跨调用事务需求，再增量加 `gpkgBegin/Commit/Rollback(path)`（以 path 为键的内部句柄表 + 互斥锁），不提前设计。

## 5. 关键实现要点

### 5.1 打开方式与并发

- 写：`GDALOpenEx(GDAL_OF_VECTOR | GDAL_OF_UPDATE)`；GPKG 底层 SQLite 单写者，核心层加 `std::mutex` 按 path 串行化写调用；
- 读：复用 `vector_io.cpp` 的只读 LRU 缓存；写操作关闭数据集后，缓存的 mtime/size 校验会自动弃旧句柄重开（现有机制已覆盖，无需新增失效通知）；
- 全程 `GDALAllRegister()` 沿用现有惰性注册；错误经 `CPLGetLastErrorMsg()` 捕获后写入返回 JSON 的 error 字段。

### 5.2 字段与类型映射

- 建表时 `CreateField` 前对字段名做 GPKG 保留字/重复名校验，失败回结构化错误；
- OFTInteger 写 bool 统一 0/1；OFTBinary 走 base64 解码入 BLOB、读出时 base64 编码（对照现有 photos.photo_data 场景）；
- 空串→NULL 的既有约定保留；读侧缺列宽容（`GetFieldIndex < 0` 走默认值）沿用。

### 5.3 业务适配层改造（geopackage_io.cpp）

- 七表 `CreateLayer` 调用替换为 `gpkgCreate/gpkgCreateLayer`；逐要素 `CreateFeature` 替换为 `gpkgInsertFeatures` 批量调用，`__fid` 传业务 id 保持 SetFID 语义；
- tmp+rename 原子替换留在业务层：通用层对临时路径操作，业务层负责 rename 与旧库照片 BLOB 继承（继承改为对旧库调 `gpkgGetFeature` 取 BLOB）；
- 读路径可继续用现有手写序列化（保证 Project JSON 契约逐字节不变），或改调 `gpkgReadFeatures` 后做键名映射；**建议一期不动读路径**，仅写路径下沉，缩小回归面；
- JNI 直连函数改为薄封装：解析 jstring 后调 `gcbridge`，类名 `com.zys.mobilemap.project.GeoPackageWriter` 保持不变，App 侧零改动。

### 5.4 LITE 桩

- `lite_gdal_stubs.cpp` 的 `namespace gcbridge` 段新增全部新函数同名桩：JSON 串桩返回 `{"ok":false,"error":"当前为 LITE 构建（未链接 GDAL），不支持 GeoPackage 读写"}`，读桩返回空串；
- CMake 侧 `gpkg_io.cpp` 加入 full 源清单（Harmony 的非 LITE `GC_GDAL_SOURCES` 与 Android `globecore/src/main/cpp/CMakeLists.txt`），LITE 下不编入；
- 出包实证沿用 `llvm-nm` 核对 GDAL 符号为 0、ELF AArch64 的既有流程。

### 5.5 双平台接线清单

- Android：`jni/` 或同文件 `#ifndef __OHOS__` 段加 JNI 薄封装；Kotlin 新增 `NativeGpkg` 门面（对齐 `NativeVector` 风格）；
- Harmony：新增 `ohos/napi_gpkg_io.cpp`，`napi_init.cpp` 加 `RegisterGpkgIo`；`types/libglobecore/index.d.ts` 补声明；ArkTS 加同名门面；
- 公开 API 定稿当次同步更新 `docs/api/android-api-guide.html` 与 `harmony-api-guide.html`（AGENTS.md 强制项）。

## 6. 风险与对策

| 风险 | 说明 | 对策 |
|---|---|---|
| 桌面 GDAL 缺 GPKG 驱动 | globecore-desktop 的 vcpkg GDAL 未编 GPKG（桌面 README 已注明 gpkg 暂缺），桌面端无法直接做联调环境 | 用 build-scripts 的 full 交叉产物或重编桌面 GDAL（`-DOGR_ENABLE_DRIVER_GPKG=ON`，build-all.sh 已有开关）；最低限度在 Android full 包验证 |
| GPKG DeleteField 支持差异 | 旧版 GDAL 对 GPKG 删字段走表重建，行为依赖版本 | 文档标注最低 GDAL 版本；删字段 API 失败时返回明确 error，不静默 |
| 大 BLOB/base64 内存峰值 | 照片二进制经 JSON+base64 膨胀约 33% | 单要素 API 限制 BLOB 大小（如 20MB 阈值告警）；超大二进制场景后续可加字节数组重载，一期不做 |
| SQLite 写锁冲突 | 多线程同时写返回 SQLITE_BUSY | path 级互斥锁 + 写失败结构化 error；不做写队列 |
| 业务层回归 | 七表写路径重写可能改变磁盘格式 | 保留旧实现作参照，构造同一 Project JSON 双写，ogrinfo + sqlite3 逐表 diff，契约不变才合入 |
| 上游同步冲突 | 上游 0.1.5 自带 geopackage_core/napi_geopackage，与本方案文件布局不同 | 本方案沿用本库 gcbridge 约定（与 vector_io 同构），同步时按 upstream-sync-assessment 的分级策略吸收上游差异、保留本地架构 |

## 7. 验收标准

1. full 构建下，Demo/测试程序完成生命周期闭环：建库→建表→批量插→按四至读→按 FID 改几何→按 FID 删→删表→重开校验持久化；
2. 产出 .gpkg 可被 QGIS/ogrinfo 直接打开，`gpkg_contents`/`gpkg_geometry_columns`/rtree 元数据由驱动正常生成；
3. 七表工程 .gpkg 与改造前样本逐表 diff 一致（schema、fid、JSON 列、BLOB 继承、原子写行为）；
4. LITE 包调用全部新接口返回中文「不支持」错误且不崩溃；`llvm-nm` 实证无 GDAL 符号、含 readLiteGeoJsonFile；
5. Android JNI 与 Harmony NAPI 双端对同一输入文件操作结果一致；
6. API 帮助文档双平台同步更新，README 记录版本条目（@Jin 标注）。

## 8. 分期实施计划

| 阶段 | 内容 | 产出 |
|---|---|---|
| P1 | `bridge_api.h` 声明 + `gpkg_io.cpp` 通用核心（DDL + 插/删/改/读 + 批量事务），桌面/Android full 下联调（已完成，Harmony full/lite 构建与符号验证通过） | 纯 C++ 核心 + 临时命令行验证 |
| P2 | JNI 薄封装 + Kotlin `NativeGpkg`；NAPI 薄封装 + ArkTS 门面 + index.d.ts；LITE 桩同步补齐（Harmony `listLayers/layerStyle/addVectorLayer(layerName)` 已完成 2026-12-03；Android 待补） | 双平台 API 可用 |
| P3 | `geopackage_io.cpp` 写路径下沉到通用层，双写 diff 回归；读路径维持现状 | 业务层解耦、磁盘格式不变 |
| P4 | 双平台 api-guide HTML、README、geopackage-schema.md 补充通用 API 章节；tag 发版 | 文档闭环 |

每阶段独立可回退：P1/P2 为纯增量（不动旧文件），P3 单独成提交，回退只需 revert P3。

### 8.1 P2 已落地能力（2026-12-03，Harmony）

- `NativeGpkg.listLayers(path)`：返回 `name/geomType/geomKind/epsg/featureCount/hasDefaultStyle/styleName/fields`；
  `geomKind` 固定 `point|line|polygon|none`，纯属性表为 `none`。
- `NativeGpkg.layerStyle(path, layer)`：读取标准 `layer_styles` 的 QGIS 默认 SLD 单符号子集
  （填充/描边/透明度/点大小/标注字段与字号颜色）；无 SLD 返回 `found=false`。
- `NativeMapView.addVectorLayer(..., layerName?)`：多图层 GPKG 按子层独立 index 加载，
  样式、标注、显隐、绘制顺序、拾取均按子层隔离；空串保持整文件旧行为。
- 真机 `mytest.gpkg` 7 个业务层 7/7 独立加载，QGIS 默认配图与 13 个城市名标注复现；
  Demo 调试场景 `--ps debugAutoTest gpkg-sublayers`，记录见 `docs/jin-modification-records.md` 第十六节。
