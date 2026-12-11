# @Jin GlobeCore 阶段工作总结与分支归档（截至 2026-12-11）

> 归档范围：2026-10-21 至 2026-12-11。基线为上游 @zys/globecore 0.1.4（`7eb0e4a`），当前主线 main = `6b21ac6`。
> 本文用于阶段汇报、分支治理与后续待办追踪；详细改造过程与回退方式仍以 `docs/jin-modification-records.md` 为准。

## 一、已完成工作

### 1. 三维地形能力（C++ 层下沉，三端共用）
- @Jin 新增 `CesiumTerrainProvider`：quantized-mesh 解码、图层元数据解析、视口调度、下载缓存、去重重试全部下沉到 C++，Android/Harmony/Qt 共用生命周期事件与 Provider 门面。
- @Jin 地形与实际地貌贴合度经多轮真机调优后基本一致；支持地形源切换、相机自动跟随、地形安全净空与安全高度。
- @Jin 修复 3D 大倾角近景黑面、低空周边黑块、相机穿山体、视野变化后地形不自动刷新等问题。

### 2. 瓦片加载性能与体验
- @Jin 在线瓦片首屏祖先粗瓦优先、视口代际去重、交互期逐帧上传预算、LOD 迟滞与低分辨率地形后备，消除“瓦片一块一块蹦出”的观感。
- @Jin 影像源由天地图切换 ArcGIS Online，规避天地图日请求限流；核实缓存优先机制，二次浏览减少重复请求。
- @Jin 3D 垂直视角高 zoom 整屏黑面 T4、低空周边黑块 T5/T8、侧视锥误剔除等问题闭环。

### 3. 3D 手势与低空操作
- @Jin 双指缩放抬手视点上跳/下跳、捏合降单指视野窜动的 T9/T9-fix2 修复：基准重建、grace 帧、步长拦截，真机多轮验证定稿。
- @Jin 3D 低空参数化：`setMinCameraAltitudeMeters`、`setTerrainClearanceMeters`、`setRaycastPanEnabled`，山区大比例尺可继续接近地面。
- @Jin 带倾角缩放锚点改为射线-地形切平面迭代求交，缩放围绕双指中心，不再自动回正或漂移。

### 4. EPSG:4490 栅格瓦片
- @Jin 新增 EPSG:4326/4490 地理切片瓦片支持，图层级相交重投影，天地图 `img_c/cia_c` 可用。
- @Jin 单图层选源偏置对外定名 `zoomOffset`（内部 `geoSourceLevelBias_`，钳 [-2,1]），天地图 c 注记传 -1 恢复字号且无 GPU 放大模糊。
- @Jin 查明 4490 注记轻微上下拉高为服务像元扁率固有特性；`geoVerticalCompensation` 补偿能力已实现但实验封存（默认 1.0）。

### 5. 3D Tiles 倾斜摄影（实验能力）
- @Jin 完成 tileset.json 解析、SSE 调度、b3dm 解包、glTF/纹理解码、换轴与渲染闭环，白模到纹理真机通过。
- @Jin 修复模型朝向 90°、模型不贴地问题；支持图层级 `setTileset3DHeightOffset`，qx-dyt 校准 -20m。
- @Jin 地形服务高层级 404 支持父级回退与缺失负缓存；接入大雁塔、大古柏、保生柏、黄帝陵、老君柏等测试模型。

### 6. GeoJSON 与矢量贴地
- @Jin 支持在线 GeoJSON URL（下载落缓存、二次打开不重复下载）、本地文件与 data 字符串。
- @Jin 新增专用接口 `addGeoJSONLayer(url, data, style, ...)`，url/data 互斥，旧 `addVectorLayer` URL 用法进入弃用周期。
- @Jin 修复岛洞多边形解析、几何错乱、大矢量 3D 卡死、省界线高等级遮挡；点/线/面/图标支持 DEM 贴地，图标改针尖锚点。
- @Jin 面状要素支持 DEM 贴地烘焙与 conformal outline ribbon；10km 太白山测试面真机验收通过。

### 7. 通用 GeoPackage CRUD（实验能力）
- @Jin 新增共享 GeoPackage/OGR 核心：建库、图层/字段/要素 CRUD、范围分页读取、样式读取与事务。
- @Jin Harmony `NativeGpkg` ArkTS/NAPI 与 Android Kotlin/JNI 使用同一 JSON 调度器，统一 `{ok,data}` / `{ok:false,error}` 返回结构；lite 返回 `LITE_UNSUPPORTED`。
- @Jin Harmony full/lite HAR 与 Demo HAP 真机验证通过；Android AAR 链接被缺失 `libcurl.a` 阻塞，运行回归未执行。

### 8. 图层参数化与 API 治理
- @Jin 图层初始化参数入参化 `layer-init-options`：`addTileLayerWithLayerOptions`、`addTileset3DWithOptions`，既有 setter 保留并可运行时覆盖。
- @Jin 全局 LOD 偏移收口为单图层 `zoomOffset`；移除 Renderer 级 `serviceZoomOffset`/`setLayerZoomOffset`。
- @Jin 修复 HarmonyOS NAPI TypedArray 字节数/元素数口径 bug，避免叠加层几何被放大丢弃。
- @Jin 新增 Harmony/Android API HTML 帮助文档、SDK 能力查询文档、升级打包约定与 @Jin 注释规范。

### 9. 工程化与交付
- @Jin 打通 Harmony 标准 HAR 出包链路，支持 lite/full 双构建；产物命名强制带 `-lite`/`-full`，并以 llvm-nm/readelf 实证符号与 AArch64 架构。
- @Jin 归档 HarmonyOS full 依赖构建产物与校验哈希，支撑离线/服务器 full 构建。
- @Jin 对 upstream 0.1.5/0.1.6 更新完成评估：GeoPackage、版本单一真源、GEOS/KML/元数据等；因 lite 构建依赖冲突，决定暂缓合并，详见 `docs/design/upstream-sync-assessment.md`。

### 10. Demo 应用（ArkTS 应用层）
- @Jin 图源切换、2D/3D 切换、地形加载、快捷定位（太白山/华山/珠峰 flyTo + POI 文字）、在线 GeoJSON、绘制工具、地名搜索与逆地理编码。
- @Jin Demo UI 按地图 App 形态重排：右侧竖排小按钮、左上功能坞、底部地形消息与绘制工具栏分离。
- @Jin Demo 源码独立纳入 SVN（`globecore_harmony_app_demo`），排除 GitHub 管理的 `library` 联接及 build/oh_modules 等生成物；Demo README 已记录管理约定。

## 二、分支状态

> 统计时点：2026-12-11。`origin` = `github.com/Jin-Din/GlobeCore`，`upstream` = `github.com/z-gis/GlobeCore`。
> 所有本地分支均已推送云端，无未推送提交；`git stash` 已清空。

| 分支 | 当前 tip | 与 main 关系 | 状态/用途 |
|---|---|---|---|
| `main` | `6b21ac6` | 主线 | 稳定主线，已包含各特性合并；与 origin/main 同步 |
| `feature/terrain-pre` | `42acdcc` | 已合入，落后 25 | 三维地形 Provider 下沉、贴地、手势防跳与瓦片代际优化 |
| `feature/3dtiles-b3dm` | `7086275` | 已合入，落后 17 | 3D Tiles b3dm 倾斜摄影全链路 |
| `feature/epsg-4490` | `163093c` | 已合入，落后 6 | EPSG:4490 栅格瓦片与 zoomOffset 收口 |
| `feature/geojson-url-data` | `603d531` | 已合入，落后 22 | 在线 GeoJSON URL 与本地线贴地修复 |
| `feature/geojson-layer-api` | `14f1065` | 已合入，落后 5 | 专用 `addGeoJSONLayer` 接口 |
| `feature/polygon-terrain-drape` | `bf2c4e9` | 已合入，落后 3 | 面状要素 3D 贴地、lite/full 双构建；本轮已补齐推送 |
| `fix/3d-gesture-low-altitude` | `e9653bc` | 已合入，落后 11 | 3D 低空黑块 T5/T8、T9 缩放锚点与防窜 |
| `feature/generic-geopackage-api` | `aa9e901` | 已合入，落后 1 | 通用 GeoPackage CRUD 门面与双端接线 |
| `feature/geopackage-general` | `2283d30` | 未合入，领先 1 | 通用 GeoPackage CRUD 提案与七表 schema 文档；本轮已推送 |
| `chore/archive-ohos-full-deps` | `d941b38` | 未合入（领先 2/落后 2） | HarmonyOS full 依赖构建产物归档（约 30MB 压缩包） |
| `backup/pre-terrain-main-20261026` | `7eb0e4a` | 历史备份，落后 40 | 地形改造前 main 原始代码备份，保留不合并 |
| `archive/stash-overlay-terrain-drape-20261026` | `90fe591` | 归档快照，领先 1/落后 26 | 原 2026-10-26 面状贴地 WIP stash，已还原为分支并推送 |

补充说明：
- @Jin 除 `feature/geopackage-general`、`chore/archive-ohos-full-deps`、备份/归档分支外，其余特性分支均已合入 main，可后续按需清理。
- @Jin upstream 当前已推进至 `fcfa0be`（0.1.6 GEOS 几何编辑、KML 样式、PNG 图标、图层元数据）；按既定决策暂不合入，评估文档已存档。

## 三、云端同步状态

- @Jin GlobeCore（GitHub）：main 及其余本地分支均无未推送提交；本轮已推送 `feature/polygon-terrain-drape` 漏推的 1 个提交、`feature/geopackage-general` 新分支、stash 归档分支。
- @Jin GlobeCoreDemo（SVN）：工作副本干净，当前 r39；`library` 联接与 build/oh_modules 等生成物均按 `svn:ignore` 排除。
- @Jin 未发现其他 Git 仓库或未归档 stash；唯一 stash 已转为 `archive/stash-overlay-terrain-drape-20261026`。

## 四、待办事项

### P0：能力闭环与阻塞项
- [ ] @Jin 陕西省级 Polygon/MultiPolygon 大面在 3D 地形下仍存在遮挡，需专项优化 DEM 覆盖判定、分 chunk 深度策略与透明填充零几何构建。
- [ ] @Jin 要素属性内存化回取（map.click 闭环）：C++ 解析期保存 fid→properties JSON，新增 `featureAttributes` 并双端导出、同步 API 文档。
- [ ] @Jin Android full 构建补齐 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a`，解除 AAR 链接与 GeoPackage Android 真机回归阻塞。
- [ ] @Jin Android JNI/Kotlin 移植 `addTileLayerWithLayerOptions`、`addTileset3DWithOptions` 及 3D Tiles 系列入口（C++ 核心已双端共用）。

### P1：能力补齐与体验优化
- [ ] @Jin 3D Tiles：PBR/i3dm/pnts/cmpt、要素拾取、磁盘缓存、高斯泼溅 GLB 点云管线；`heightOffset` 步进按钮节流防抖。
- [ ] @Jin 4490 高纬轻微拉高补偿定稿（`geoVerticalCompensation` 实验封存中）；Android JNI 暴露 `TileLayerOptions`（zoomOffset/geoVerticalCompensation）。
- [ ] @Jin 矢量面 `fillAlpha<=0` 时跳过 earcut/fill VBO/远程贴地烘焙；conformal outline ribbon 由固定世界宽度优化为恒定像素宽度。
- [ ] @Jin 大矢量空间索引与视相关细分预算，支撑业务大数据量叠加。
- [ ] @Jin 启动首秒着色器/首批纹理/球面 VBO 初始化优化，降低冷启动帧峰值。
- [ ] @Jin 地形夸张公开 API `setTerrainExaggeration()`（当前仅内部固定系数 1.0）。

### P2：服务、文档与分支治理
- [ ] @Jin 政务版陕西底图接入（服务地址与 XYZ 规则待核实）。
- [ ] @Jin upstream 0.1.5/0.1.6 同步评估：GeoPackage/版本单一真源/GEOS/KML/元数据；待 lite 桩方案与版本机制确定后按 `docs/design/upstream-sync-assessment.md` 执行。
- [ ] @Jin 决定 `feature/geopackage-general` 与 `chore/archive-ohos-full-deps` 的最终归属（合并、转档或删除）。
- [ ] @Jin 定期清理已合入特性分支，仅保留 main、备份/归档与在研分支。
- [ ] @Jin 新增/修改/删除公开 API 时继续同步更新 `docs/api/android-api-guide.html` 与 `docs/api/harmony-api-guide.html`。

## 五、实验与回退索引

- @Jin exp1e~exp1h 瓦片/地形加载实验、T4/T5/T8/T9 系列手势与黑块修复、drape 系列矢量贴地、3D Tiles、GeoPackage 均按实验能力管理，开关与回退方式见 `docs/jin-modification-records.md` 第五节。
- @Jin upstream 同步评估与 lite/full 风险见 `docs/design/upstream-sync-assessment.md`。
- @Jin 能力查询结论见 `docs/sdk-capability-queries.md`。
