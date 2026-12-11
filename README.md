# GlobeCore

本项目是一套**独立实现**的 **C++ 共享渲染引擎，四平台产物**：

| 平台 | 宿主 | 桥接 | 产物 |
|------|------|------|------|
| **Android** | Kotlin + `GLSurfaceView` | JNI | AAR（`com.zys:globecore`） |
| **HarmonyOS NEXT** | ArkTS + `XComponent` | NAPI | HAR（`@zys/globecore`） |
| **Windows** | Qt5 `QOpenGLWidget` | 直接 C++ 调用（无 JNI/NAPI 编解码层） | 可执行 exe |
| **Linux**（含麒麟/UOS/龙芯） | Qt5 `QOpenGLWidget` | 同上 | 可执行二进制 |

门面层（`NativeMapView` 等）只做接口转发，相机、瓦片网格、取瓦片与缓存、矢量读取/三角剖分、
OpenGL ES 2.0 绘制全部在 native 完成，并内联编译了 GDAL/OGR、PROJ、libcurl 全套第三方静态库能力。

当前版本 **0.1.4.0**：GeoPackage 工程读写（`geopackage_io`，七表结构 + JSON 桥接 + 原子写 + SetFID 记录 id 持久化）、着色器精度修复（顶点阶段归一化法向/视线方向，修复真机 3D 光照无过渡问题）、瓦片缓存 MBTiles 单文件后端（含 `added_at` 入库时间列）。tag 后追加（未重新打版）：鸿蒙 HAR 构建补齐引擎源清单（修复 so 链接缺符号）、photos 表新增 `photo_data` BLOB（主照片随工程文件入库）。

### @Jin 本库改造摘要（干条版）

> @Jin 基线：上游 @zys/globecore 0.1.4（提交 7eb0e4a）。本节仅列干条；完整改造过程、真机数据、回退方式与未解决待办见 `docs/jin-modification-records.md`。

**新增能力**

- @Jin 在线 GeoJSON URL 图层（Android/Harmony 实验，LITE 内置无 GDAL 原生 reader，下载落缓存、二次打开不重复下载，可回退）
- @Jin 专用 GeoJSON 入口 `addGeoJSONLayer(url, data, style, ...)`（实验/可回退，分支 `feature/geojson-layer-api`）：url 接本地文件与 http(s) 地址、data 接 GeoJSON 字符串（落 `vector-cache/inline/` 内容哈希缓存），二者互斥；旧 `addVectorLayer` 的 URL 用法进入弃用周期，shp/kml 等 OGR 多格式仍走旧入口
- @Jin 通用 GeoPackage/OGR CRUD 核心与双平台门面（实验/内部能力，分支 `feature/generic-geopackage-api`）：full 提供建库、图层/字段/要素 CRUD、范围分页读取、样式读取和批量事务；Android `NativeGpkg` Kotlin/JNI 与 Harmony `NativeGpkg` ArkTS/NAPI 使用同一 JSON 调度器和 `{ok,data}` / `{ok:false,error:{code,message}}` 返回结构；Harmony lite 返回 `LITE_UNSUPPORTED`。Harmony full/lite HAR 与 Demo HAP 已构建，full CRUD 和 lite 错误码已在真机验证；Android AAR 链接与运行验证仍受缺失 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a` 阻塞。接口、能力边界与余项见 `docs/design/generic-geopackage-facade-api-design.md`
- @Jin EPSG:4326/4490 地理切片瓦片（天地图 img_c/cia_c）：图层级相交重投影适配，引擎选瓦四叉树不动，可回退
- @Jin 三维地形 CesiumTerrainProvider 下沉 C++：quantized-mesh 视口调度/磁盘缓存/重试去重，Android/Harmony/Qt 统一生命周期事件
- @Jin 地形相机自动跟随（`setTerrainProviderAutoFollow`，实验默认关）；C++ `flyToCamera` 平滑飞行（Harmony/Android 双门面）
- @Jin 瓦片 LOD 诊断与运行时偏移（`tileZoomLevel` / `setTileLodOffset` / `setTileLodAlignDisplay`）与高密度屏 DPR 修正
- @Jin 单图层选源偏置 `zoomOffset`（建层 options，仅 EPSG:4326/4490 生效，引擎内部名 geoSourceLevelBias_，钳 [-2,1]，默认 0）：天地图 c 注记传 -1 恢复字号且无 GPU 放大模糊；旧 Renderer 级 `serviceZoomOffset`/`setLayerZoomOffset` 已于 2026-11-13 移除（省流统一走全局 setTileLodOffset），详见改造记录 11.8
- @Jin 3D Tiles(b3dm) 倾斜摄影加载渲染：tileset 解析/SSE 调度/换轴/纹理解码全链路，仅 b3dm 三角网，实验可回退（2026-11-11 合入主线）
- @Jin 3D Tiles 图层级高度偏移 `setTileset3DHeightOffset(layerId, meters)`（仅作用于指定模型图层）；地形服务高层级瓦片 404 时自动父级回退 + 缺失负缓存
- @Jin 快捷定位峰顶 POI 文字标注；SDK 能力查询结论文档 `docs/sdk-capability-queries.md`；Android/Harmony 双 API HTML 帮助文档 `docs/api/`
- @Jin 3D 低空操作参数化（fix/3d-gesture-low-altitude，实验可回退）：相机高度地板 `setMinCameraAltitudeMeters`（默认 38.2m）、地形安全净空 `setTerrainClearanceMeters`（默认 150m）可调，山区大比例尺可继续放大（真机 z16→z20）
- @Jin 3D 射线投影平移（同分支，实验默认开、可回退）：`setRaycastPanEnabled`，逐帧屏幕射线求交替代 mPerPx 线性近似，修复带倾角低空“拖不动/发飘”；射线失败自动回退旧路径（真机同条件画面响应 16px→280px+）
- @Jin 触摸单位口径勘误：OH_NativeXComponent 事件确认为物理像素 px（真机实测），修正 native 手势层误标 vp 的注释/内部命名，零逻辑改动
- @Jin 图层初始化参数入参化（layer-init-options，实验可回退）：`addTileLayerWithLayerOptions(..., options)` 建层即传 `serviceZoomOffset`（options 另含 crs/tmsY/tileMatrixOffset），`addTileset3DWithOptions(url, { heightOffset })` 建层即带高度偏移；既有 setter 全保留、运行时覆盖初值，options 缺省/为 0 时旧行为完全不变

- @Jin 4490 地理源选源偏置对外定名 `zoomOffset`（2026-11-13，实验可回退，内部成员 geoSourceLevelBias_）：仅 crs=EPSG:4326/4490 生效，重投影选源 s=clamp(z+zoomOffset)；天地图 c 注记传 -1 使字号与 3857 直连一致且无 GPU 放大模糊；同节实验封存 `geoVerticalCompensation` 垂直拉高补偿（默认 1.0 零行为变化，专项再议）；详见 docs/jin-modification-records.md 第十一节（11.8 为参数收口记录）

**增强/改造**

- @Jin 瓦片与地形加载平滑调度：祖先粗瓦优先、视口代际去重、每帧上传预算、LOD 迟滞、DEM 后台解码与地形 VBO 局部失效（exp1e/exp1f）
- @Jin 矢量 3D 地形贴地（drape）：动态叠加层逐顶点 DEM 采高、本地纯线贴地、大矢量自适应细分预算防卡死
- @Jin 多指手势防跳变：ArkTS 单指基准 + 宽限窗口钳制，native `panByPixels` 单帧阈值兜底，2D/3D 通用

**缺陷修复**

- @Jin 大倾角近景黑面（相机三维距离排序 + z-2 祖先兜底，exp1g）、相机穿山体（地形安全壳与相机安全高度，exp1h）
- @Jin 3D 垂直视角 z15+ 整屏黑面修复 T4（2026-11-12，实验可回退）：四叉树地平线采样回归椭球面（地形壳只服务视锥 AABB），垂直眼点纳入安全壳 max(目标+alt, safeH+净空)；真机 leaves 0→10、placeholder 归零，详见改造记录第八节
- @Jin 3D 低空周边黑块根治 T5/T8（2026-11-12，实验可回退）：T5 无 DEM 相交 bbox 用视口安全高兜底，打破“被剔→不请求 DEM→永远低矮”死锁（手动刷新地形才出图问题同源）；T8 侧视锥平面加 300m 有界松弛（near/far 仍严格），修复视锥地面覆盖小于单瓦片时整瓦误剔；真机垂直 z18 leaves 8→85、空洞 50%~87%→基本铺满，高空无膨胀，详见第九节
- @Jin 双指缩放焦点漂移修复 T9（2026-11-12，实验可回退）：GL 线程发布 9×9 视口地形高度网格，手势锚点改为射线-地形切平面迭代求交（无地形回退椭球、零行为差异），带倾角缩放不再上跳/下移、绕双指中心缩放；长按逆地理落点同步贴合地表，详见第九节
- @Jin 捏合降单指视野窜动修复 T9-fix2（2026-11-13，实验可回退）：真机触摸走 native XComponentBridge（px），捏合期间单指平移基准不更新、降单指未重建，首帧 MOVE 产生 40~123px 孤立大平移（随机第 N 下收缩“右下窜”）；新增手指数跟踪识别双指→单指转换并原地重建基准、6 帧 grace 拦截残余滑移；真机漏网大 pan 17→0、正常拖动零影响，详见第九节
- @Jin NAPI typedarray 字节数误判致叠加层几何错乱、省级 GeoJSON 3D 卡死、省界线高等级视角遮挡、贴地面破碎/折线不可见/每帧无谓重建

**实验中与已知问题**

- @Jin exp1e~exp1h 系列仍按实验提交管理，开关与回退方式见 `docs/jin-modification-records.md` 第五节
- @Jin 天地图 4490 注记字小已由 `geoSourceLevelBias=-1` 解决（清晰、字号对齐 3857）；残余高纬 sec(φ)≈1.2 倍轻微垂直拉高为 c 切片像元扁率的服务固有特性，`geoVerticalCompensation` 补偿能力已实现但实验封存（默认 1.0），专项讨论后再启用；注意 serviceZoomOffset 负档会 GPU 放大模糊、不用于字号修复
- @Jin 未解决待办：陕西省级大面 3D 地形遮挡；4490 高纬轻微拉高的补偿定稿（geoVerticalCompensation 封存中）；Android JNI 补 TileLayerOptions（zoomOffset/geoVerticalCompensation）；高斯泼溅 GLB 点云管线；heightOffset 步进节流防抖；政务版陕西底图（地址待核实）；Android JNI/Kotlin 移植 addTileLayerWithLayerOptions/addTileset3DWithOptions（含 3D Tiles 系列入口，C++ 核心已双端共用）
- @Jin 阶段归档（2026-12-11）：已完成工作总结、全分支状态矩阵、云端同步核验与分类待办见 `docs/work-archive-20261211.md`
- @Jin 原“全局 LOD 偏移改造为单图层参数”待办已于 2026-11-11 完成（`setLayerZoomOffset`，Harmony 全链路 + API 文档）
- @Jin 3D Tiles(b3dm) 已随 `feature/3dtiles-b3dm` 合入主线（2026-11-11），仍按实验能力管理：纹理解码已通，PBR/i3dm/pnts/cmpt、要素拾取、磁盘缓存、高斯泼溅未支持，回退方式见 `docs/jin-modification-records.md` 与 `docs/design/3dtiles-b3dm-plan.md`

- @Jin fix/3d-gesture-low-altitude 分支（2026-11-11）：P1 低空参数化 + P2 射线平移，均为实验性运行时开关、默认值零行为变化；真机验证通过后合主线，详细数据与回退方式见 `docs/jin-modification-records.md`

**工程约定**

- @Jin Harmony 分发包文件名强制带 `-lite`/`-full` 形态标记；打包需求未明确形态时必须先确认（完整规则见根 `AGENTS.md`）
- @Jin Harmony 标准 .har 出包链路已打通（2026-11-11；2026-12-02 升级为 lite/full 双构建模式）：独立工程 `globecore-harmonyos/` 执行 `createVersionedHar`，hvigorfile 插件按实际 `-p buildMode=lite|full` 追加 -lite/-full 后缀；HAR 内版本号须为合法 semver（0.1.5-dev，非四段 0.1.5.0-dev）；命令、依赖前提与切形态注意事项见「演示工程 globecore-harmonyos」的 lite/full 小节，完整记录见 `docs/jin-modification-records.md` 第十三节

## 它是干什么的

一句话：**给手机 App 和桌面应用一个能显示 2D 地图 / 3D 地球、能直接读 shp·tif·kml、能离线用的地图渲染内核**。
瓦片下载与缓存、坐标系转换、几何三角剖分、GL 着色器都不用自己写——`NativeMapView` 摆进布局，调几个
方法就有地图；GDAL/OGR、PROJ、libcurl 全部静态链进产物，宿主**无需 NDK/CMake、不接任何在线地图厂商
SDK**。

### SDK 能力速查（@Jin = 本库在原作者 0.1.4 基础上改造/新增）

> @Jin 基线：上游 @zys/globecore 0.1.4（提交 7eb0e4a）。标 **@Jin** 的条目为本库改造或新增，未标注者为原作者既有能力；3D Tiles(b3dm) 仍在 feature/3dtiles-b3dm 分支实验，未进入主线，不在此表。
> @Jin HarmonyOS NEXT 提供 **lite / full 双构建**（`-p buildMode=lite|full`，缺省 lite）：lite（文件名带 `-lite`）下在线瓦片（含 4490）、三维地形、GeoJSON（本地/在线）、叠加层、拾取均可用；GDAL/PROJ 系能力（本地 shp/kml/tif 直读、PROJ 转换、NativeVector 文件 IO、图层元信息）为桩。full（文件名带 `-full`）链接 GDAL/PROJ/libkml 后开放上述本地文件与坐标转换能力。详见 `docs/api/harmony-api-guide.html` 顶部「构建形态声明」。

| # | 模块 | 能力（简述） | 来源 | 主要入口（Harmony/Android 同名门面） |
|---|---|---|---|---|
| 1 | 视图 | 2D 墨卡托 / 3D 球体双模式、相机读写、GLES2 按需渲染 | 原生 | `setViewMode` / `setCamera` / `getCamera` |
| 2 | 视图 | flyTo 平滑飞行，C++ 帧循环推进、可指定时长 | **@Jin 新增** | `flyToCamera` |
| 3 | 底图 | 任意 XYZ 瓦片 URL 模板、多层叠加、透明注记层 | 原生 | `addTileLayer` |
| 4 | 底图 | EPSG:4326/4490 地理切片（天地图 img_c/cia_c 等），相交地理瓦重投影到墨卡托球体 | **@Jin 新增** | `addTileLayerWithOptions(crs, tileMatrixOffset)` |
| 5 | 缓存 | 目录 / MBTiles 双后端、先盘后网、原子写、2D 与 3D 同键复用 | 原生 | `cacheDir` 参数 |
| 6 | 调度 | 祖先粗瓦优先、视口代际去重、LOD 迟滞、每帧上传预算、地形安全高度与近景黑面治理（压低请求量与黑块观感） | **@Jin 改造** | 引擎内部（调试入口见第 20 行） |
| 7 | 本地影像 | tif/img 双通路：即时切片回写缓存 / 整幅贴面（**LITE 包为桩不可用，需全量包**） | 原生 | `addRasterLayer` / `addRasterImageLayer` |
| 8 | 三维地形 | quantized-mesh v1.0 Provider 下沉 C++：视口调度、磁盘缓存、并发/重试/去重，Android/Harmony/Qt 统一生命周期事件 | **@Jin 新增** | `configureTerrainProvider` / `setTerrainProviderEnabled` / `setOnTerrainProviderEventListener` |
| 9 | 三维地形 | 相机静止后自动跟随刷新、地形安全高程防穿山体 | **@Jin 新增** | `setTerrainProviderAutoFollow` |
| 10 | 矢量 | 文件矢量（Android：shp/kml/dxf 等 OGR；Harmony LITE：**仅 GeoJSON，含在线 URL**），earcut 三角剖分、样式/图标/文字 | 原生 | `addVectorLayer` / `VectorStyle` / `setFontPath` |
| 11 | 矢量 | 在线 GeoJSON URL：后台下载落缓存、LITE 无 GDAL 原生 reader、二次打开命中缓存不重复下载 | **@Jin 新增** | `addVectorLayer(url, …, vectorCacheDir)` |
| 12 | 矢量 | 3D 地形贴地（drape）、高等级视角本地线层地形遮挡修复 | **@Jin 改造** | 引擎内部（矢量层自动生效） |
| 13 | 矢量 | 按屏幕范围增量重载、按级别隐藏、样式就地更换不闪图 | 原生 | `updateVectorExtent` / `setVectorMinLevel` |
| 14 | 叠加层 | 运行时点/线/面/图标覆盖式推送、可退出拾取的高亮层 | 原生 | `addOverlayLayer` / `updateOverlay*` / `setOverlayNoPick` |
| 15 | 叠加层 | 文字标注 / POI billboard 地形锚定，随地形起伏不悬空 | **@Jin 新增** | `VectorStyle.labelField` + 引擎贴地 |
| 16 | 拾取 | 要素拾取、屏幕点反算经纬度、要素几何回取 | 原生 | `pickVector` / `screenToGeo` / `featureGeometry` |
| 17 | 定位 | 蓝点/自定义图标定位标记、方位角箭头 | 原生 | `setLocationMarker` / `setLocationMarkerIcon` |
| 18 | 坐标系 | PROJ 任意 EPSG / PROJ 文本互转，proj.db 随包分发（**Harmony LITE 包为桩，convert 恒 null，需全量包**） | 原生 | `NativeSrs.initProjData` / `convert` |
| 19 | 手势 | 平移/捏合/惯性/双指旋转俯仰；多指切换与依次抬指防跳变；3D 射线投影平移、高度地板/地形净空可调 | 原生 + **@Jin 改造**（防跳/低空） | `MapGestures` / `setRaycastPanEnabled` / `setMinCameraAltitudeMeters` |
| 25 | 手势 | 3D 低空操作限制参数化（相机高度地板 1~100000m、地形净空 0~10000m），默认值等同旧硬编码、不调用即旧行为 | **@Jin 新增（实验）** | `setMinCameraAltitudeMeters` / `setTerrainClearanceMeters` |
| 20 | 调试 | 相机级别/瓦片级别查询、瓦片 LOD 运行时偏移、高分辨率密度对齐 | **@Jin 新增** | `cameraZoomLevel` / `tileZoomLevel` / `setTileLodOffset` / `setTileLodAlignDisplay` |
| 21 | 矢量 IO | 属性 SQL 查询、要素计数、按 FID 读写回源、几何简化读取（**Harmony LITE 包为桩**） | 原生 | `NativeVector` |
| 22 | 元信息 | 文件四至/SRS/字段清单/GDAL 驱动清单 | 原生 | `NativeLayerInfo` |
| 23 | 网络 | 自定义 CA 证书包（HTTPS 校验） | 原生 | `NativeNet.setCaBundle` |
| 24 | 多平台 | 同一套 C++ 内核四侧共用：Android AAR、HarmonyOS NEXT HAR、Windows/Linux Qt 可执行 | 原生 | — |

### 能力清单（详细版）

| 分类 | 具体能力 | 入口 |
|---|---|---|
| 视图 | 2D 平面墨卡托（正交）/ 3D WGS84 球体（透视，可旋转、俯仰、地平裁剪），两模式共用一套相机，切换保持视角连续 | `setViewMode` / `setCamera` / `getCamera` |
| 底图 | 任意 XYZ 瓦片图源（`{z}/{x}/{y}` URL 模板）多层叠加；注记层透明混合置顶；超出图源最大级别拉伸末级纹理（无限放大不出 404 占位块）；URL 传空即纯离线读缓存 | `addTileLayer` |
| 缓存 | 瓦片缓存双后端：`cacheDir` 以 `.mbtiles` 结尾走 SQLite **MBTiles 单文件**（WAL、标准 tiles/metadata 表、TMS y 翻转、扩展列 `added_at` 入库时间，老库自动 ALTER 补列），否则按 `<cacheDir>/<z>/<x>_<y>.tile` 目录落盘；2D/3D 纹理缓存同键复用；取瓦片走 native 后台线程池，就绪异步上屏 | 同上（`cacheDir`） |
| 本地影像 | tif/img 等 GDAL 可打开格式，双通路：`addRasterLayer` native 重投影后按全球墨卡托即时切片并回写缓存复用（级别由栅格分辨率自动推算）；`addRasterImageLayer` 整幅直读单张贴图按 WGS84 四至贴面（UI 线程零 GDAL 立即返回，超 GL 纹理/内存帽沿 overviews 降采样，全幅 sidecar 磁盘缓存二次打开秒级就绪） | `addRasterLayer` / `addRasterImageLayer` |
| 三维地形 | quantized-mesh v1.0 双通路：底层保留 `setTerrainTile/clearTerrain` 注入接口；共享 C++ `CesiumTerrainProvider` 已由 native 直接读取相机视口、中心优先生成 DEM 任务，并完成 `layer.json` 解析、EPSG:4326/TMS 与墨卡托 bbox 求交、磁盘缓存、并发下载、重试、去重和流式注入；Harmony NAPI/HAR 与 Android JNI/Kotlin 均暴露同名门面。宿主只注入 `baseUrl/cacheDir/maxZoom/concurrency/tileRadius/headers`，不绑定服务地址或 token；native 按真实 bbox 全局共享覆盖多块 DEM，索引按 high-watermark 解码，DEM 逐帧削峰、地形瓦片静态 VBO（LRU），仅 3D 球体生效；Android/Harmony/Qt 统一生命周期事件（元数据、开始、首块、进度、完成、错误、开关）由平台桥接转投宿主线程 | `configureTerrainProvider` / `setTerrainProviderEnabled` / `refreshTerrainProvider` / `terrainProviderStatus` / `setOnTerrainProviderEventListener` / Qt `terrainProviderEvent` |
| 瓦片调度 | 后台线程池取瓦片（先盘后网、原子写盘、失败冷却退避），GL 线程仅异步上传并按帧限额；P0-2 exp1f 后视口代际（view-generation）只推进代际、不再立即清空队列/ready，同 key 排队或在途任务可原地升级，已解码待上传瓦片用 ready key 去重；所有瓦片层共享每帧 4 张 / 1MiB 上传预算，当前视口优先、最近旧视口随后补齐；在线图源先投 z-2/z-1 祖先粗瓦，再以屏幕中心优先替换叶子，3D 叶瓦片请求限制为交互 96 块、空闲 192 块；交互期增加 LOD 迟滞，优先保持祖先粗图连续覆盖，大倾角近景按相机三维距离排队并保证全部可见叶至少具备 z-2 粗祖先覆盖，显著压低无效请求量与“先黑块再出图/近景黑面”的观感；3D 地理四叉树帧间缓存同时校验眼点、离地高度尺度、地形安全高程与相机 forward/up，倾斜、旋转、缩放后立即重建可见叶集；exp1h 起地平线/视锥/AABB/SSE 使用 DEM 安全壳，3D 相机目标点落在真实地形表面并按附近山脊保留最小净空，避免复用旧视锥或眼点穿入山体造成黑区 | `addTileLayer` |
| 矢量 | Android 非 LITE 支持 shp/kml/kmz/dwg/dxf 等 OGR 格式直读；HarmonyOS NEXT LITE 无 GDAL 依赖，P0 内置常见 GeoJSON 文件/在线 URL 读取。统一重投影到 WGS84 GeoJSON 口径后进入 earcut 三角剖分、面填充/描边/线/点/图标 billboard/文字标注（字形图集，可复用系统 CJK 字体） | `addVectorLayer` / `VectorStyle` / `setFontPath` / `vectorCacheDir` |
| 大数据矢量 | 按屏幕范围增量重载（Swap-on-ready，重载期无空窗）、单次要素预算、加载中状态轮询、按级别隐藏、样式变更就地换层不闪图 | `updateVectorExtent` / `hasVectorLoading` / `setVectorMinLevel` / `setVectorLayerVisible` / `removeVectorLayer` |
| 拾取与属性 | 单击命中 `[layerIndex, fid]`；回取要素 WGS84 几何用于选中高亮；屏幕点→经纬度（采集/测量加点）；范围过滤 + 字段白名单 + 几何简化读取、按 FID 全字段回取、属性 SQL 查询、要素计数、按 FID 写回源文件 | `pickVector` / `featureGeometry` / `screenToGeo` / `NativeVector` |
| 业务叠加层 | 运行时内存几何层（点/线/面覆盖式推送）：测量、轨迹、拍照标识、样地等业务图形；瞬态高亮层可退出拾取竞争 | `addOverlayLayer` / `updateOverlay*` / `setOverlayNoPick` |
| 定位标记 | 蓝点或自定义罗盘图标 + 方位角箭头，屏幕固定尺寸不随缩放，可由 1Hz 定位回调驱动 | `setLocationMarker` / `setLocationMarkerIcon` |
| 坐标转换 | PROJ 任意 EPSG / PROJ 文本互转；`proj.db` 与格网改正数随模块分发（Android assets / 鸿蒙 rawfile），宿主一行初始化 | `NativeSrs.initProjData` / `convert` |
| 数据元信息 | 文件四至（非 WGS84 自动重投影）、坐标系描述、字段名清单、GDAL 版本与已注册驱动清单 | `NativeLayerInfo` |
| 交互手势 | 平移 / 捏合缩放（聚焦缩放）/ 单击取点 / 松手惯性滑行；双指旋转与双指俯仰（tilt，钳 [0,80]）仅 3D 生效，识别器可摘出复用；多指→单指切换/依次抬指不产生跳变（ArkTS 单指基准+宽限窗口钳制，native `panByPixels` 单帧阈值兜底，2D/3D 通用） | `MapGestures` / `setOnTapListener` |
| 运行开销 | OpenGL ES 2.0；按需渲染（静止不重绘，省电）；门面方法只做 native 状态更新，可任意线程调用（含 Surface 创建前） | — |
| 多平台 | 同一套 C++ 引擎源四侧共用（鸿蒙/桌面经 `GLOBECORE_ENGINE_ROOT` 直接引用，不复制不搬迁）：Android JNI/AAR，HarmonyOS NEXT NAPI/HAR，Windows/Linux Qt5 Widgets 可执行程序 | — |

### 适合这些场景

- **离线可用的移动端 GIS**（外业调查、样地、国土/林业巡检）：瓦片缓存 + 本地 shp/tif 直读，无网也能出图
- **离线可用的桌面 GIS**（内网数据浏览、现场核查、大屏展示）：同一引擎跑 Windows/Linux，无需额外开发
- 已有自建 WMTS / 高德 / OSM 等**任意 XYZ 图源**，只想快速塞进 App、不想写渲染层与缓存层
- 需要**读 GIS 文件并做属性交互**：点选要素、展示字段、SQL 查询、属性改写回写
- 需要 2D 地图与 3D 地球在**同一视图、同一相机**之间来回切换
- **HarmonyOS NEXT（纯血鸿蒙，无 AOSP 兼容层）** 需要一套原生 GLES 地图内核（0.1.1.0 起）

### 不包含

- 不带业务 UI（图层树、底图切换面板、工具条等由宿主自绘；仓库内两端 demo 仅作调用示例）
- 不内置地理编码、路径规划、POI 检索；几何编辑需宿主经叠加层自行驱动（库侧只到属性写回）
- 不提供 iOS 产物，也不做服务端矢量切片（瓦片要么在线取、要么由本地栅格现切）
- 不依赖、未链接、未衍生任何第三方地球渲染引擎源码（详见文末「许可与第三方声明」）

> 看完这段决定要用 → 直接跳「API 概览与快速上手」（Kotlin 最小用例）或「鸿蒙 HarmonyOS NEXT
> 集成」（ArkTS 最小用例）或「桌面宿主」（Qt5 Widgets）；想先跑起来看效果 → 两端 demo 见「功能演示 App」与「演示工程
> globecore-harmonyos」，桌面 demo 见 `globecore-desktop/`。

## 仓库结构

```
GlobeCore/
├── globecore/                    # Android Library 模块（Kotlin 门面 + cpp 渲染内核；引擎源在此）
│   └── src/main/cpp/
│       ├── jniLibs/<abi>/           # 第三方预编译 .a（编译产物，不入仓，见「0 → 1 从零构建」）
│       └── include/                 # 三方头（gdal/proj/curl/openssl/sqlite/zlib 由构建生成，不入仓）
│                                    #   stb/ 与 earcut.cpp 为仓库自带 vendored 源，随仓提供
├── globecore-android/               # 功能演示 App（MainActivity 菜单逐项体验，project 依赖库模块）
├── globecore-harmonyos/             # HarmonyOS NEXT 工程（DevEco Studio 打开；library HAR + entry 演示 HAP）
│   └── library/src/main/cpp/        #   鸿蒙专属源（EGL/XComponent/NAPI）+ 经 GLOBECORE_ENGINE_ROOT 引用引擎源
├── globecore-desktop/               # 桌面宿主工程（Windows/Linux，Qt5 Widgets）
│   ├── CMakeLists.txt               #   依赖定位 + GL 后端选择 + 引擎源引用
│   └── src/                         #   QOpenGLWidget 宿主 + 图层面板 + 主窗口
├── build-scripts/                   # 第三方静态库编译脚本（WSL/Linux；--target android|ohos|windows|linux）
└── gradle/ + 根构建脚本             # 独立 Gradle 工程（Gradle 9.4.1 / AGP 9.2.1）
```

> 若干本地文件**不入仓**：`操作说明.md`、`版本迭代.md`、`HAR发布指南.md`（HAR ohpm 发布
> 操作手册）与 `build-har.ps1` / `publish-har.ps1`（HAR 本地构建/发布脚本，涉及维护者本机
> ohpm 私钥环境）仅存于维护者工作区，克隆本仓库不会得到；上述排除不影响「0 → 1 从零构建」
> 与各端集成流程。

## 0 → 1 从零构建

新克隆本仓库**不含**下列编译产物，需要先运行 `build-scripts` 一键生成，之后 Gradle / Android
Studio 才能编译通过：

| 产物 | 位置 | 是否入仓 | 生成方式 |
|---|---|---|---|
| 第三方 `.a`（每 ABI 14 个） | `globecore/src/main/cpp/jniLibs/{x86_64,arm64-v8a}/` | ❌ | `build-all.sh` |
| 三方头文件 | `globecore/src/main/cpp/include/{gdal,proj,curl,openssl,sqlite}`、`zlib.h`/`zconf.h` | ❌ | `build-all.sh`（install_headers，双平台共用） |
| PROJ 运行期数据 | `globecore/src/main/assets/proj/`（proj.db 等） | ❌ | `build-all.sh`（install_proj_data） |
| 鸿蒙第三方 `.a`（每 ABI 14 个） | `build-scripts/out/ohos/{arm64-v8a,x86_64}/` | ❌ | `build-all.sh --target ohos` |
| 鸿蒙 PROJ 运行期数据 | `globecore-harmonyos/library/src/main/resources/rawfile/proj/` | ❌ | 同上（install_proj_data 按平台落位） |

native 构建需要每 ABI 14 个 `.a`（约 450MB/ABI，其中 libgdal.a 约 330MB），体积过大不随仓库分发：

```
libgdal.a  libproj.a  libsqlite3.a  libkmlbase.a  libkmldom.a  libkmlengine.a
libkmlxsd.a  libkmlconvenience.a  libkmlregionator.a  liburiparser.a
libminizip.a  libexpat.a  libz.a  libcurl.a
```

> ⚠️ `jniLibs/` 的 ABI 目录名必须与 `ANDROID_ABI` 完全一致。
> `libcurl.a` 内部已静态打包 OpenSSL 1.1.1w + zlib，无需再单独链
> libssl/libcrypto。

### 路径 A：下载现成产物（免编译，推荐快速上手）

本仓库 [Releases](https://github.com/z-gis/GlobeCore/releases) 提供与头文件版本配套的预编译
产物包 **`globecore-prebuilt-libs-v0.1.0.0.zip`**（约 106MB，含双 ABI 共 28 个 `.a` + 三方头 +
`assets/proj` 数据，共 290 个文件）。压缩包保持仓库相对路径（顶层 `globecore/...`），在**仓库根
目录**解压即全部落位，无需本地编译工具链：

```bash
# 于仓库根目录执行
curl -LO https://github.com/z-gis/GlobeCore/releases/download/v0.1.0.0/globecore-prebuilt-libs-v0.1.0.0.zip
unzip globecore-prebuilt-libs-v0.1.0.0.zip   # 产物落入 cpp/jniLibs、cpp/include、assets/proj
```

> 直链：<https://github.com/z-gis/GlobeCore/releases/download/v0.1.0.0/globecore-prebuilt-libs-v0.1.0.0.zip>
> 该包由路径 B 的 `build-all.sh` 产出后打包，若你更新了三方库版本，请用路径 B 重编并同步更新 Release。
> 0.1.1.0 未变更任何三方库版本，该包对 Android 0.1.1.0 依然有效；鸿蒙 `.a` 需另跑路径 B 的 `--target ohos`。

### 路径 B：用 build-scripts 一键自行编译（推荐）

脚本位于 **`build-scripts/`**，在 **WSL2 / Linux** 下运行（Windows 直接跑不通）。一次执行即
**同时产出 x86_64 与 arm64-v8a 两套共 28 个 `.a`**，并自动刷新 `include/` 三方头与
`assets/proj/` 数据，全部落回仓库对应目录。

依赖（脚本会自动探测 / 下载，一般无需手动准备）：
- Android NDK **r23b**（编译期工具链；与模块自身 Gradle 构建用的 NDK 28.x 不冲突，静态库 ABI 兼容）
- cmake ≥ 3.22（Linux 版）
- 网络可达 github / osgeo / sqlite 等源码站（首次会下载各 tarball）

只需一条命令：

```bash
cd build-scripts
bash build-all.sh
```

要点：
- 无需手改 ABI / MAIN_DIR。脚本内置双 ABI 循环，按依赖顺序构建
  （expat → minizip/zlib → uriparser → openssl → curl → boost 头 → libkml → sqlite3 → proj → gdal）。
- **WSL 下若脚本在 Windows 挂载盘（`/mnt/<盘>`，9p/drvfs）**：NDK/cmake 解压出的符号链接与可执行位
  无法保留，脚本会自动把构建工作区重定向到原生目录 `~/android-jni-build`（ext4），产物仍按仓库路径
  落回挂载盘上的 `jniLibs/`、`include/`、`assets/proj/`。
- 可离线复用：把已下载的 `*.tar.gz`/`*.zip` 与 `boost/` 头放进 `build-scripts/third-party/`
  （`PKG_CACHE`），脚本会 `cp -n` 种入工作区，避免重复下载。
- **鸿蒙产物**：把 `--target ohos` 追加到任一命令即可（`bash build-all.sh --target ohos`），
  ABI 换为 `arm64-v8a`（真机）+ `x86_64`（DevEco 模拟器），工具链改用 OHOS NDK。
  华为侧 NDK 需登录账号下载，脚本只探测不自动下载：解压 Command Line Tools SDK 里的
  `.../sdk/default/openharmony/native` 后 `export OHOS_NDK_ROOT=<路径>/openharmony/native`
  （或放入 `build-scripts/ndk/` 下），探测口径 `llvm/bin/clang` + `build/cmake/ohos.toolchain.cmake`。
  产物落 `build-scripts/out/ohos/<abi>/`，三方头与 `assets/proj` ↔ `rawfile/proj` 按平台自动分流，
  与 Android 产物目录完全隔离、可重复交叉构建。

各源码包版本（须与生成头文件配套）：

| 源码包 | 版本 | 产物 |
|---|---|---|
| gdal | 3.7.0 | libgdal.a |
| proj | 9.0.0 | libproj.a + assets/proj 数据 |
| sqlite-autoconf | 3370200 | libsqlite3.a |
| libkml | 1.3.0 | libkml{base,dom,engine,xsd,convenience,regionator}.a |
| expat | 2.4.8 | libexpat.a |
| zlib | 1.2.13 | libz.a + libminizip.a |
| uriparser | 0.9.8 | liburiparser.a |
| openssl | 1.1.1w | 并入 libcurl.a |
| curl | 8.4.0 | libcurl.a |
| boost | （仅头文件） | libkml 编译依赖 |

## 构建 AAR

1. 完成上面「0 → 1」拿到 `.a` + 头 + PROJ 数据。
2. 构建：

   ```bat
   gradlew.bat :globecore:assembleRelease
   ```

   产物：`globecore/build/outputs/aar/globecore-release.aar`（另自动产出同名带版本号副本
   `outputs/aar-versioned/globecore-<version>-release.aar`，便于宿主按版本落 `libs/` 管理）。
   首次构建会由 CMake 全量编译 native 内核并静态链接 GDAL 链。

构建环境：JDK 21+（wrapper 自动解析）、Android SDK（compileSdk 37）、NDK `28.2.13676358`、
CMake `3.22.1`。验证链接是否缺库：报 `cannot find -lxxx` / `Unable to find library` 即 `.a`
缺文件或目录名不对。

## 引用方式：Maven 坐标（推荐，Gradle/IDE 自动下载）

发布产物托管在本仓库的 **GitHub Pages Maven 仓**，宿主**无需手动下载 AAR**——在 `settings.gradle.kts`
的 `dependencyResolutionManagement.repositories` 里加一行仓库，再按坐标引用：

```kotlin
// settings.gradle.kts
dependencyResolutionManagement {
    repositories {
        google()
        mavenCentral()
        maven { url = uri("https://z-gis.github.io/GlobeCore/maven") } // globecore
    }
}
```

```kotlin
// app/build.gradle.kts
android {
    defaultConfig {
        minSdk = 24
        ndk { abiFilters += listOf("x86_64", "arm64-v8a") }
    }
}
dependencies {
    implementation("com.zys:globecore:0.1.4.0")   // 自动下载；传递依赖（androidx core-ktx）随之带入
}
```

> 注意：仓库地址要加在 **`dependencyResolutionManagement.repositories`**（解析 `implementation` 依赖用）；
> 只加进 `pluginManagement.repositories` 不对——那处只管 Gradle 插件，坐标会报
> `Could not find com.zys:globecore:x.y.z`。本仓库的 `globecore-android` 演示模块同样按此配置，
> 把 `implementation(project(":globecore"))` 换成上面的 Maven 坐标即可验证“外部消费者”体验。
>
> 与下方手动 files() 方式的区别：Maven 坐标会自动解析传递依赖（无需再手写 `core-ktx`）。
> 其余（`NativeSrs.initProjData` 初始化、宿主自行声明 `INTERNET` 权限、`NativeMapView` 用法）与
> 「AAR 三步曲」的第二~四步完全一致。
>
> 发布方式：**本地手工部署**（仓库 CI workflow 已移除，推 `v*` tag 不会触发自动发布）——本地编 AAR
> 后 overlay 部署到 `gh-pages:/maven` 分支（保留历史版本目录，Gradle `publish` 产物拷入 gh-pages
> worktree 提交推送）。

## 备选：手动引入 AAR 文件（无网络仓库时的“三步曲”）

globecore 以 **AAR 文件**方式集成，无需引入源码模块。

**第一步：放入 AAR** —— 把 `globecore-release.aar` 复制到宿主工程 `app/libs/`（宿主无需安装
NDK/CMake，渲染内核已编译进 AAR 的 `jni/*.so`）。

**第二步：声明依赖** —— `app/build.gradle.kts`：

```kotlin
dependencies {
    // files() 方式不解析传递依赖，宿主需自带 androidx core-ktx
    implementation(files("libs/globecore-release.aar"))
    implementation("androidx.core:core-ktx:1.10.1")
}

android {
    defaultConfig {
        minSdk = 24
        ndk {
            // AAR 仅打包这两个 ABI，宿主保持一致避免运行期找不到 .so
            abiFilters += listOf("x86_64", "arm64-v8a")
        }
    }
}
```

AAR 内置的 `proguard.txt`（consumer rules）会自动生效，宿主开混淆也无需额外配置。

**第三步：启动初始化** —— PROJ 数据（proj.db 与格网改正数文件）随 AAR assets 分发、合入宿主
APK。宿主启动时（首次坐标转换 / 建图层之前）调用一次：

```kotlin
// 解压 assets/proj 到 filesDir/proj 并设置 PROJ 搜索路径；已存在的文件跳过，幂等可重复调
com.zys.globecore.NativeSrs.initProjData(context)
```

未初始化时坐标转换按既有口径返回 `null`（不崩溃），调用方需自行回退。验证集成：

```kotlin
NativeSrs.convert(116.4, 39.9, "EPSG:4326", "EPSG:3857")  // 非 null 即成功
```

集成常见问题：
- **`UnsatisfiedLinkError: libglobecore.so`**：宿主 abiFilters 未包含目标 ABI，或 APK 里同名
  .so 被其它依赖覆盖。
- **坐标转换全部返回 null**：漏了第三步 `initProjData`。
- **升级 AAR 后 assets 旧数据残留**：解压逻辑按「文件已存在即跳过」，升级 PROJ 数据需先清应用数据
  （或自行删除 `filesDir/proj`）。

## API 概览与快速上手

公开 API 均为 Kotlin 门面类（`com.zys.globecore` 包），JNI 细节封装在 internal 的
`NativeLib` 中，宿主不需要直接接触。各方法语义以源码 KDoc 为准，本节只给地图接入最小路径。

门面类一览：

| 类 | 职责 |
|---|---|
| `NativeMapView` | 地图视图（继承 GLSurfaceView）：相机、视图模式、瓦片/栅格/矢量/叠加层、拾取、定位标记 |
| `NativeSrs` | PROJ 初始化（`initProjData`）与任意坐标系互转（`convert`）、PROJ 版本 |
| `NativeLayerInfo` | 矢量/栅格文件元信息：四至、坐标系、字段名（建图层前探测用） |
| `NativeVector` | 矢量读写与 SQL 查询桥接（GDAL/OGR 能力入口） |
| `Camera` / `Position` / `VectorExtent` / `VectorStyle` / `FeatureGeometry` | 值对象 |
| `MapGestures` | 手势识别（已内联进 `NativeMapView`，自定义视图时复用） |

最小用例：显示在线瓦片底图：

```kotlin
class MapActivity : AppCompatActivity() {

    private lateinit var map: NativeMapView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // 一次性：解压 AAR 内置 proj 数据并配置 PROJ 搜索路径（见上文第三步）
        NativeSrs.initProjData(this)

        map = NativeMapView(this)
        setContentView(map)

        // 瓦片层：磁盘缓存目录 + URL 模板（{z}/{x}/{y} 占位）+ 图源最大级别
        map.addTileLayer(
            cacheDir = File(filesDir, "tiles/img").absolutePath,
            urlTemplate = "https://.../wmts?...&TILEMATRIX={z}&TILEROW={y}&TILECOL={x}",
            maxLevel = 18,
        )
        // 相机：经纬度（度）+ 高度（米）
        map.setCamera(Camera(latitude = 39.9, longitude = 116.4, altitude = 3_000_000.0))
    }

    // GLSurfaceView 生命周期要求
    override fun onResume() { super.onResume(); map.onResume() }
    override fun onPause() { super.onPause(); map.onPause() }
    override fun onDestroy() { map.destroy(); super.onDestroy() }  // 释放 native 实例
}
```

3D 球体：

```kotlin
map.setViewMode(NativeMapView.ViewMode.THREE_D)  // 与 2D 共用相机状态，切换保持视角连续
```

矢量图层与拾取：

```kotlin
// OGR 可打开的任意格式；样式颜色为 #AARRGGBB 打包 Int；异步读取+三角剖分，就绪自动重绘
// （后续参数：图标像素/尺寸、加载范围、要素上限，均有默认值）
val idx = map.addVectorLayer(path, style /* VectorStyle */)

map.setOnTapListener { x, y ->
    val hit = map.pickVector(x, y)                       // [layerIndex, fid]，未命中 null
    if (hit != null) { val geo = map.featureGeometry(hit[0].toInt(), hit[1]) }
    val pos = map.screenToGeo(x, y)                       // 单击转经纬度（采集/测量加点）
}
```

大数据集用 `updateVectorExtent(index, extent, maxFeatures)` 按屏幕范围增量重载（Swap-on-ready
无空窗），`hasVectorLoading()` 轮询驱动「加载中」提示。

业务叠加层（测量/轨迹/拍照标识）：`addOverlayLayer` 建运行时内存几何层，经
`updateOverlayPoints/Lines/Polygons` 覆盖式推送，`removeOverlayLayer` 移除；瞬态高亮层可
`setOverlayNoPick` 退出拾取竞争。

线程约定：
- 所有 `NativeMapView` 公开方法只做 native 状态更新 + `requestRender`，不涉及 GL 调用，可在任意
  线程调用（含 Surface 创建前）；
- 矢量读取、瓦片下载在 native 后台线程池完成，就绪后回调 `requestRender` 异步上屏。

## 功能演示 App（globecore-android 模块）

仓库内置一个演示应用，逐项展示库能力：

1. 瓦片底图（在线高德影像，**仅 3D**）+ 放大/缩小/旋转/仰角按钮 + 单击取点
2. 2D / 3D 视图切换 + 倾斜视角 + 放大/缩小
3. 矢量图层（内置 GeoJSON，默认 2D）+ 要素拾取高亮 + 放大/缩小
4. 动态叠加层（默认 2D）：测量口径——顶点标记层即时出点 + 几何层连线/成面（双图层）+ 放大/缩小
5. 定位标记蓝点 + 方向箭头（模拟 1Hz 回调）

运行：先完成「0 → 1」拿到 `.a`/头/PROJ 数据，Android Studio 打开本仓库并 **Sync**，选择
`globecore-android` 配置直接装机；或

```bat
gradlew.bat :globecore-android:assembleDebug
```

底图默认用高德在线影像（免 token，需联网），可在 `TileSources.kt` 换成自有图源。
0.1.1.1 起 Android demo **移除内置离线世界图基图**、默认高德影像，并按演示项配相机姿态按钮。

## 鸿蒙 HarmonyOS NEXT 集成（0.1.1.0 新增）

### 架构与对应关系

HarmonyOS NEXT（API 12 / 5.0.0，纯血鸿蒙，无 AOSP 兼容层）下引擎同一套 C++ 源直接参与编译，
平台差异收敛为三类适配点：

| 职责 | Android | HarmonyOS NEXT |
|---|---|---|
| 引擎源 | `globecore/src/main/cpp/*` | 经 CMake 变量 `GLOBECORE_ENGINE_ROOT` 直接引用同一目录，不复制不搬迁 |
| 日志 | `android/log` | hilog（`Log.h` 按 `__OHOS__` 分派，引擎其余代码零平台 `#ifdef`） |
| GL 宿主 | Kotlin `GLSurfaceView` 转发 surface 生命周期 | `XComponent(SURFACE)` + native EGL 渲染线程（`ohos/EglContext`、`ohos/XComponentBridge`），渲染后端仍为 GLES（向下兼容 ES 2.0 绘制指令，`render/` 层零重写） |
| 桥接 | JNI（`GlobeEngineJni.cpp`） | NAPI（`ohos/napi_*.cpp`，导出清单与 JNI 一一对应） |
| 门面 | Kotlin `com.zys.globecore` | ArkTS HAR `@zys/globecore`（`globecore-harmonyos/library`，类名/方法名/参数序完整对齐） |
| 资源 | AAR `assets/proj` | HAR `resources/rawfile/proj`（均经 `NativeSrs.initProjData` 解压到沙箱 `filesDir/proj`） |
| 产物 | AAR（`com.zys:globecore`） | HAR（`@zys/globecore`，so 名 `libglobecore.so`） |

### 集成三步曲（对齐 Android 侧口径）

**第一步：引入 HAR** —— 包名 **`@zys/globecore`**。ohpm 仓已发布（当前 0.1.3），宿主 `oh-package.json5` 直接按版本引用：

```json5
// oh-package.json5
{
  "dependencies": {
    "@zys/globecore": "0.1.3"
  }
}
```

无 ohpm 环境时备选：把 DevEco `Build Module → Make Module HAR` 产出的
`@zys-globecore-<版本>.har` 放入宿主后 `file:` 引用；源码仓库直接引用时 `file:` 指向
`library` 模块（仓库内演示工程 entry 即 `"@zys/globecore": "file:../library"`）。

**第二步：声明权限** —— 取瓦片走 native libcurl，宿主 `module.json5` 自行声明（HAR 不携权限）：

```json5
// module.json5（module 节内）
{
  "requestPermissions": [{ "name": "ohos.permission.INTERNET" }]
}
```

**第三步：启动初始化** —— Ability `onCreate` 里调一次（幂等；首次坐标转换/栅格重投影之前）：

```typescript
import { NativeSrs } from '@zys/globecore';

// 解压 HAR rawfile/proj 到 filesDir/proj 并配置 PROJ 搜索路径（this.context 为 UIAbilityContext）
NativeSrs.initProjData(this.context);
```

未初始化时坐标转换按既有口径返回 `null`（不崩溃）；验证集成：

```typescript
NativeSrs.convert(116.4, 39.9, 'EPSG:4326', 'EPSG:3857')  // 非 null 即成功
```

### 地图接入最小路径

`NativeMapView` 是 `@Component` struct（**不可 `new`**）：声明在 `build()` 里，组件引用经 `onReady`
回调挂载后再驱动 API（相机/图层可在 XComponent 就绪前设置，native 句柄在组件
`aboutToAppear` 已创建）：

```typescript
import { NativeMapView, Camera, ViewMode } from '@zys/globecore';

@Entry
@Component
struct MapPage {
  private mapView: NativeMapView | undefined = undefined;

  private initMap(view: NativeMapView): void {
    this.mapView = view;
    view.addTileLayer(`${getContext(this).filesDir}/tiles/osm`,
      'https://tile.openstreetmap.org/{z}/{x}/{y}.png', 19);
    view.setCamera(new Camera(39.9, 116.4, 3000000.0));
    view.setViewMode(ViewMode.THREE_D);
  }

  build() {
    NativeMapView({
      density: 1.0,
      // @Jin 实验性在线 GeoJSON 需要宿主传入应用私有缓存目录；本地文件矢量可留空。
      vectorCacheDir: `${getContext(this).filesDir}/globecore/vector-cache`,
      onReady: (v: NativeMapView): void => {
        this.initMap(v);
      },
    })
      .width('100%').height('100%')
  }
}
```

### @Jin 实验性在线 GeoJSON（HarmonyOS NEXT）

- @Jin 专用入口 `addGeoJSONLayer(url, data, style, ...)`（实验/可回退，Android 与 Harmony 双端同构）：`url` 接本地 `.geojson/.json` 路径或公开 http(s) 地址（下载落 `vector-cache/url/`），`data` 接 GeoJSON 结构字符串（校验后原子落 `vector-cache/inline/geojson-<内容哈希>.geojson`，同内容去重）；二者互斥，同空或同非空返回 -1。样式/图标/extent/拾取/显隐/3D 贴地与 `addVectorLayer` 完全共用。回退开关：`RemoteVectorCache::kExperimentalGeoJsonLayerApi = false`。
- @Jin 弃用过渡：`addVectorLayer` 的 http(s) URL 用法保留一个版本周期（调用时打迁移警告日志），新代码统一走 `addGeoJSONLayer`；shp/kml 等 OGR 多格式仍只由 `addVectorLayer` 承载（LITE 下返回中文错误不崩溃）。
- @Jin 完整接入代码示例、P0/LITE 边界、真机日志与限制见 `docs/jin-modification-records.md` 一、1–2 节。

### 三维地形 C++ Provider（P2-1 阶段 C）

阶段 C 起，Cesium quantized-mesh 的视口调度、下载缓存、重试去重与引擎注入全部在 `globecore/src/main/cpp/terrain/CesiumTerrainProvider` 中完成。Harmony 宿主只配置数据源；仓库中的旧 ArkTS `CesiumTerrainProvider` 暂时保留用于兼容和阶段 D 参考，但 Demo 正常路径不再调用。

```typescript
const cacheDir = `${getContext(this).filesDir}/map-cache/terrain`;
view.configureTerrainProvider(
  'http://example.com/terrain/cesium',
  cacheDir, 15, 4, 3,
  { 'User-Agent': 'GlobeCoreDemo/1.0' }
);
view.prefetchTerrainProviderMetadata(); // 空闲时先取 layer.json
view.setViewMode(ViewMode.THREE_D);
view.setTerrainProviderEnabled(true);
view.refreshTerrainProvider();
console.info(view.terrainProviderStatus());
```

- 缓存布局：`<cacheDir>/layer.json`、`<cacheDir>/<z>/<x>_<y>.terrain`；元数据和瓦片均使用临时文件 + rename 原子写入。
- 调度策略：相机中心优先，默认 `tileRadius=3`（7×7 引擎瓦片窗口）；固定并发 worker 先查磁盘，未命中才联网，同一服务 DEM 在单轮及跨刷新 LRU 中去重。
- 可靠性：单请求失败重试 1 次；相机连续变化只保留最后一次刷新；视口代际变化会终止旧任务并丢弃迟到结果；失败回调不会污染已交付 LRU。
- 状态 JSON：`engineZoom/requestedEngineTiles/requestedServiceTiles/deliveredTiles/diskHits/networkRequests/retries/cacheWrites/duplicateSkips/failures/firstTileMs/elapsedMs`，可直接用于 hilog 和页面诊断。
- 真机数据（设备 `5KLBB25911200313`，太白山 tilt=55°）：热缓存 `182` 块全部磁盘命中、`networkRequests=0`、`firstTileMs=8ms`、`elapsedMs=101ms`；清数据冷缓存 `182` 个唯一 DEM、`182` 次网络、`firstTileMs=106ms`、`elapsedMs=3003ms`，去重 `84`、失败 `0`。

### @Jin 地形自动跟随与加载优化（实验性，摘要）

- @Jin 地形相机自动跟随（方案 B，默认关）：手势结束约 700ms 防抖后自动刷新地形，移除 `setTerrainProviderAutoFollow(true)` 即回退手动刷新模式。
- @Jin 瓦片/地形平滑调度（exp1e~exp1h）、LOD 诊断与运行时偏移、flyTo 与叠加层 DEM 贴地、本地纯线贴地（drape36e）的机制、构建核对 ID、真机指标与回退开关，统一见 `docs/jin-modification-records.md` 第二、三、五节。

其余 API（矢量/栅格/叠加层/拾取/定位标记/手势）与 Kotlin 侧逐一对应，参「API 概览与快速上手」；
生命周期无需手动 onPause/onResume：native EGL 线程随 XComponent 加载/卸载自动 attach/detach。

> @Jin 维护约定：原 exp1e~exp1h、LOD 诊断、flyTo/DEM 贴地、drape36e 等详细区段已迁移至 `docs/jin-modification-records.md`（第二、三、五节，含构建 ID、真机数据与回退开关）；后续新定稿记录继续带 `@Jin` 标识，并同步维护该详档与本摘要。

### 演示工程 globecore-harmonyos

DevEco Studio（5.0+，API 12 SDK）打开 `globecore-harmonyos/`，`ohpm install` 后直接 run `entry`：
清单页 `Index` 五项（底图 / 3D / 矢量 / 叠加层 / 定位标记）路由到综合演示页
`MapDemoPage`，能力口径对齐 `globecore-android`。矢量/栅格样例文件经 hdc 推送到应用沙箱
`filesDir` 即自动被演示页发现：

```bat
hdc file send D:\data\sample.shp /data/app/el2/100/base/com.zys.globecore.harmonyos/files/sample.shp
```

（需开发者模式 + root / `hdc shell mount -o remount,rw`；无样例文件时底图功能不受影响，仅 toast 提示。）

编译前提：lite 需要 curl/sqlite/minizip/expat/z 静态库；full 还需 GDAL/PROJ/libkml/uriparser。
本次可直接使用已回拷的全量依赖目录 `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a`；
若自行重建，执行 `build-all.sh --target ohos` 产出 `build-scripts/out/ohos`（旧布局）或按
`build-scripts/OHOS-FULL-DEPS.md` 的 Linux/OHOS 流程落位。常见问题：
- **`cannot find -lxxx` / IMPORTED 库不存在**：鸿蒙 `.a` 未产出，或 ABI 目录名与 `OHOS_ARCH` 不一致。
- **`dlopen failed: libglobecore.so`**：HAR 打包未含目标 ABI 的 so；真机 `arm64-v8a`，模拟器 `x86_64`。
- **坐标转换全部返回 null**：漏了第三步 `initProjData`；升级 PROJ 数据需先清应用数据（解压按
  「文件已存在即跳过」）。
- **日志查看**：`hdc shell hilog | findstr GlobeCore`（引擎 `Log.h` 鸿蒙分支统一走 hilog，TAG=globecore）。

#### @Jin lite / full 双构建模式（2026-12-02）

模块只维护一份 `build-profile.json5`：根工程 `app.buildModeSet` 声明 `lite`、`full`，
模块 `buildOptionSet` 分别定义 `-DGLOBECORE_LITE=ON/OFF`，再由 `buildModeBinder` 映射到
`default` target。`createVersionedHar` 从实际 `buildMode` 决定产物后缀，不再从配置文件
全文匹配第一个 `GLOBECORE_LITE` 值。

```bat
cd E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore-harmonyos
set DEVECO_SDK_HOME=C:\Program Files\Huawei\DevEco Studio\sdk
"C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat" clean --no-daemon

:: lite（缺省形态）
"C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat" --mode module -p module=globecore@default -p product=default -p buildMode=lite createVersionedHar --no-daemon

:: full
"C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat" --mode module -p module=globecore@default -p product=default -p buildMode=full createVersionedHar --no-daemon
```

- 产物目录：`library/build/default/outputs/default/`；命名固定为
  `globecore-<version>-lite.har` / `globecore-<version>-full.har`。
  本次双产物另归档到 `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-har\`。
- **切换 lite/full 前必须执行一次 `hvigorw clean`**：hvigor 虽为两种 buildMode 建立独立
  `.cxx` CMake 缓存，但最终 `libglobecore.so` 输出到同一个
  `build/default/intermediates/cmake/default/obj/arm64-v8a/`。不清缓存时 Ninja 可能因旧产物
  时间戳更新而跳过重新链接，导致 HAR 被错误标成目标形态。
- lite 依赖：`libcurl.a`、`libsqlite3.a`、`libminizip.a`、`libexpat.a`、`libz.a`（及可选 mbedTLS）。
- full 额外依赖：`libgdal.a`、`libproj.a`、6 个 `libkml*.a`、`liburiparser.a`；
  本次预编译产物位于
  `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a\{lib,include,share}`，
  版本矩阵、校验与服务器备份位置见 `build-scripts/OHOS-FULL-DEPS.md`。
  工程头已落位到 `globecore/src/main/cpp/include`，`proj.db` 已落位到
  `globecore-harmonyos/library/src/main/resources/rawfile/proj`。
- 出包后实证：lite 的真实 GDAL/OGR/PROJ 动态符号应为 0（未 strip 产物含
  `readLiteGeoJsonFile`）；full 的 `llvm-nm -D` 应含 `GDALOpen`、`GDALAllRegister`、
  `RegisterOGRLIBKML`、`OGRRegisterAll`；两者 ELF 架构均为 AArch64。

## 桌面宿主（globecore-desktop）

Windows / Linux（含麒麟/UOS/龙芯）第四宿主：Qt5 Widgets + `QOpenGLWidget` **直接调用引擎 C++ 核心**
（无 JNI/NAPI 编解码薄层）。引擎侧仅「加分支」适配：`Log.h` 加 `GLOBECORE_DESKTOP` 分支（stderr）、
部分 JNI 导出段加 `!GLOBECORE_DESKTOP` 守卫，移动端行为零影响。GL 后端：Windows 必走 **ANGLE**
（原生桌面 GL 无 `ARB_ES2_compatibility`，GLSL ES 着色器编不过）；Linux 走 Mesa GLES2 或 glew。

```bash
# Windows（Git-Bash；VS2019 + Qt 5.15.2 + ANGLE + vcpkg 三方，项目内自包含布局）
cd globecore-desktop && bash tools/gcd-rebuild.sh && bash tools/gcd-deploy.sh

# Linux / WSLg / 麒麟 / UOS（系统包 GDAL/PROJ/curl/sqlite；勿在 /mnt 挂载盘构建）
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-linux -j8
```

两端均已实测跑通 XYZ 底图、3D 球面、GDAL 矢量（含 KML/KMZ）、栅格 GeoTIFF（含投影重投影 VRT、
超大栅格 sidecar 缓存）与中文标注。目录结构、GL 后端决策、三方库来源、冒烟工具与已知格式缺口
详见 **`globecore-desktop/README.md`**。

## 版本说明

- **0.1.5.0（开发中，未发版；主线分支 `main`，在途分支 `feature/polygon-terrain-drape`）**：三维地形、手势稳定性与瓦片调度专项——
  ① **三维地形（quantized-mesh v1.0）**：新增宿主侧 DEM 注入通路 `setTerrainTile/clearTerrain`，引擎按服务瓦片真实 bbox 全局共享并采样多块 DEM（墨卡托渲染瓦片与 EPSG:4326 地理网格边界不重合，改单块粗 DEM 外推为四角/边中点收集全部相交服务瓦片）；`QuantizedMesh` 索引改按规范 **high-watermark** 解码（`index=highest-code; code==0 则 highest++`），修正此前山脊/沟谷整体错位；地形细分提升（24 分格/瓦片），DEM 解码在 GL 线程逐帧削峰（每帧 3 块、余留回队并驱动 WHEN_DIRTY 连续出帧），地形瓦片改 **静态 VBO + LRU512**、着色器以 `uRtcOffset/uTileCenter` 取代逐顶点 `uEye`，稳态浏览零顶点重建零重传；
  ② **双指缩放抬手跳变修复**：根因为多指→单指切换时残余孤立的单帧巨幅 panBy（真机实测最大约 1643px）。ArkTS 识别器层（`MapGestures`）改为 Up 只删除抬起手指 id 而不全量重建手指表、单指独立平移基准、多指转单指 4 帧宽限窗口（60vp）与常规 100vp 单步钳制、fling 速度钳 6000vp/s 与 dt 钳 32ms；native `Navigator::panByPixels` 增加单帧 >200px 静默丢弃作 2D/3D 通用兜底；
  ③ **瓦片请求与初始加载优化**：`TileLoader` 新增视口代际 `beginView(signature)`（2D 用可见范围签名、3D 用排序后可见瓦片集签名），视口集合不变的补帧保留队列、集合变化即丢弃未开工排队项与旧就绪字节，在途同 key 若仍被新视口需要则升级代际复用，`drainReady` 只接收当前代际、单帧 32 张上传预算不被旧视口抢占，`hasPendingOrReady` 计入在途任务；在线瓦片层 worker 调为 6、祖先链深度收敛为 2，并增加 cache/network/failed 聚合统计日志。**首屏粗瓦优先**：2D/3D 请求投递顺序改为先 z-2、再 z-1，最后可见叶，在线 XYZ 源 worker 出队同步采用低 z 优先（本地 GDAL 栅格仍高 z 优先，避免慢粗瓦堵死），冷启动时先以少量祖先瓦完整低清覆盖再由叶子替换变清。真机清缓存日志确认首批处理顺序为 z11 → z12 → z13；早期版本单层瓦片由约 965 块（横跨 z8~13）降至 204 块（z13 叶 + 两级祖先），二次启动全部命中磁盘缓存（network=0）；
  ④ **鸿蒙 LITE 构建**：新增 `ohos/lite_gdal_stubs.cpp`，在 `GLOBECORE_LITE=ON` 下以最小桩替代 GDAL/PROJ/KML 依赖链，并补齐对应 CMake 源清单、NAPI 桥接与 `index.d.ts` 声明；
  ⑤ **3D 倾斜/缩放黑区修复**：`GeographicQuadtree` 帧间缓存原先只比较眼点位移、FOV 与级别参数，且位移阈值误用地心距 1%（50 km 高度时约 64 km）；两指倾斜或缩放后高度/朝向已变化却继续复用旧叶集，真机出现中心影像带之外大片黑区。现缓存同时校验相机 `forward/up`（0.1°）并把位移阈值改为离地高度的 0.25%（下限 20 m），眼点相同但纯旋转也会立即重建；真机以 tilt 55°→约 80°、随后双指缩小复测，左右/下方黑带消失。
  ⑥ **P2-1 阶段 A：地形 Provider 下沉 Harmony HAR**：原 Demo 内 `CesiumTerrainProvider` 迁入 `@zys/globecore`，公开 `TerrainSourceOptions`（`baseUrl/cacheDir/maxZoom/concurrency/headers`）和网格工具函数；移除 HAR 内硬编码地形地址，`layer.json` 的 `tiles/maxzoom/available` 动态生效，保留并发下载、磁盘缓存、EPSG:4326/TMS bbox 精确求交与流式交付。Demo 改为从 HAR 导入并只注入 210 数据源配置；真机太白山热缓存复测 `DEM=182、engineTiles=49、fetchMs=64、skip=0、fail=0`。
  ⑦ **P2-1 阶段 B：地形元数据与网格核心下沉 C++**：新增共享 `terrain/CesiumTerrain`，统一解析 `layer.json` 的 `tiles/maxzoom/available`，提供 Geographic/TMS 与 Web Mercator bbox 求交、available 判断及服务瓦片四至计算；Harmony NAPI 新增 `nativeCesiumTerrainCreate/Destroy/MaxZoom/TileTemplate/EngineToServiceTiles/TileBounds/IsAvailable` 薄桥接，HAR Provider 正常路径不再用 `JSON.parse` 解析元数据，并新增幂等 `dispose()` 释放 C++ 句柄。HAP 编译通过；真机日志确认 `CesiumTerrainCore: projection=EPSG:4326 scheme=tms maxzoom=15 availableLevels=16` 与 ArkTS `core=cpp`，太白山热缓存复测仍为 `DEM=182、engineTiles=49、fetchMs=64、skip=0、fail=0`。
  ⑧ **P2-1 阶段 C：C++ 地形 Provider 与视口调度**：新增平台无关 `terrain/CesiumTerrainProvider`，由 native 直接读取 navigator 相机视口并按中心优先生成 7×7 引擎瓦片任务；内置 `layer.json` 元数据预取、磁盘缓存（`layer.json` 与 `<z>/<x>_<y>.terrain` 均临时文件 + rename）、固定并发、失败重试、视口代际取消、单轮/跨刷新 LRU 去重，以及 `GlobeEngine::setTerrainTile` 直接流式注入。Harmony NAPI/HAR 新增 `configureTerrainProvider/setTerrainProviderEnabled/refreshTerrainProvider/prefetchTerrainProviderMetadata/terrainProviderStatus`，宿主不再负责 DEM 网格换算、下载和逐块调度；`clearTerrain` 会同步失效 Provider 交付 LRU。真机太白山热缓存 `182/182` 磁盘命中、`network=0`、首块 `8ms`、总耗时 `101ms`；清数据冷缓存 `182` 个唯一 DEM、`182` 次网络、首块 `106ms`、总耗时 `3003ms`、去重 `84`、失败 `0`。
  ⑨ **P2-1 阶段 D1：Android 地形 Provider 门面对齐**：Android `NativeLib/NativeMapView` 新增与 Harmony 同名的 `configureTerrainProvider/setTerrainProviderEnabled/refreshTerrainProvider/prefetchTerrainProviderMetadata/terrainProviderStatus`；JNI 将 Kotlin `Map` 请求头按 `[name0,value0,...]` 展平后还原为 native 键值对，所有视口调度、下载、缓存、重试和注入仍复用共享 C++ Provider。`:globecore:compileDebugKotlin` 与 JNI 单目标 C++ 编译通过；完整 AAR 本机因仓库未放置第三方 `jniLibs/*.a` 前置库暂无法链接。
  ⑩ **P2-1 阶段 D2/D3：统一地形事件与 Qt Provider 门面**：C++ `CesiumTerrainProvider` 新增单行 JSON 事件（`metadata_started/metadata_ready/refresh_started/first_tile/progress/refresh_completed/error/enabled/disabled`），每条携带完整诊断快照，进度事件每轮最多约 10 次；Android JNI 按需附加 JVM 并调用 `NativeMapView.onTerrainProviderEvent` 后 `post` 到主线程，Harmony NAPI 使用容量 32 的 TSFN 非阻塞投递，Qt `MapWidget` 新增同名配置/开关/刷新/状态门面与 `terrainProviderEvent(QString)` signal，并用 `Qt::QueuedConnection` 转投 GUI 线程。Demo 已移除 900/3200/6000ms 轮询，改为事件驱动状态栏。Harmony HAP 编译与真机验证通过：热缓存事件链完整，`delivered=2/2`、`diskHits=2`、`networkRequests=0`、`firstTileMs=2`、`elapsedMs=7`、`failures=0`；关闭地形收到 `disabled`。Android Kotlin 与 JNI/C++ 三个目标编译通过；Qt 桌面端源码已补齐，但本机缺少 GDAL/Qt 桌面依赖，CMake 配置未完成。
  ⑪ @Jin **P0-2 exp1e：瓦片/地形加载期交互平滑实验（实验性）**：新增 180ms 交互窗口；所有瓦片层共享 4 张/1MiB 单帧上传预算；TileLoader 不再随相邻视口立即清空队列和 ready，pending/inflight 同 key 可升级代际，新增 ready key 去重；2D 中心优先、3D 交互/空闲分别只请求 96/192 块叶瓦片并保持祖先粗瓦先覆盖；quantized-mesh 解码移到 Provider worker，GL 线程按 2/4 块应用 DEM，地形网格改按局部 DEM signature + revision 精确失效并按 2/4 个预算重建；新增 TILEPIPE 与 HTTP 连接复用诊断。真机冷地形 182/182、失败 0、首块 58ms、总耗时 834ms，DEM 到达秒 frameMaxMs=14.59ms，连续拖动 frameMaxMs=23.58ms。本轮为实验提交，效果不佳可整笔 revert，详见“实验性瓦片/地形加载平滑调度”。
  ⑫ @Jin **P0-2 exp1f：交互 LOD 迟滞与低分辨率地形后备（实验性）**：3D 手势中使用最近非交互帧的稳定瓦片 LOD 做细化迟滞，放大时不追逐瞬态高清叶、缩小时允许父级粗图覆盖，避免自身高清纹理与祖先纹理短暂同时不可用时绘制深色占位；迟滞状态按图层 `maxLevel` 隔离，并在 surface 重建、纹理清空、图源切换和 release 时复位。地形网格预算不足时仍采样已有 DEM，只从 24×24 降为 8×8，不再生成零高程平面；新增 `placeholder/ancestor/leaf/fallbackMesh` 诊断。真机太白山地形开启双指放大/缩小及关闭地形仅影像三组缩放均记录 `placeholder=0`；冷启动全球首秒在根瓦到达前仍有占位，后续需通过低级别瓦预取/内置或底色过渡单独优化。详见“实验性交互 LOD 迟滞与低分辨率地形后备”。
  ⑬ @Jin **P0-2 exp1g：大倾角近景黑面修复（实验性）**：3D 可见叶改为按地形表面中心到相机的三维距离排序，保证屏幕下方最近区域优先获得高清叶；底图 z-2 粗祖先请求覆盖全部可见叶，预算外近景瓦片不再因“自身高清纹理和祖先纹理均缺失”而永久绘制深色占位；排序距离通过 scratch 数组每帧预计算，地形 VBO LRU 从 512 提到 1024，避免 700+ 可见叶时网格缓存反复淘汰重建。真机太白山正常近景大倾角视角下 `placeholder=0`、近景无黑面；相机穿入山体的过近机位另列地形安全高度任务。详见“实验性大倾角近景黑面修复”。
  ⑭ @Jin **P0-2 exp1h：地形安全剔除与相机安全高度（实验性）**：四叉树地平线/视锥/AABB/SSE 接收 DEM 安全高程，地形抬高后的近景山脊不再按海拔 0 被误剔除；Renderer 每帧向 Navigator 同步目标点地形高和全局安全高，3D 目标点落在 DEM 表面，倾斜时保持至少 150m 净空，near/far 改用实际斜距。真机太白山地形开启、55° 倾角、近景放大时 `182/182、failures=0、placeholder=0`，屏幕下缘连续无黑面。详见“实验性地形安全剔除与相机安全高度”。
  ⑮ @Jin **3D 动态叠加层贴地 stroke 飞线修复**：`Renderer::uploadGlobeOverlayDrapedChunks()` 在线/面描边沿 DEM 加密时，曾以 `const DrapeVertex &prev = corners.back()` 持有上一角点，随后继续向同一 `std::vector` 插入约 20m 加密点；vector 扩容后该引用悬空，插值经纬度可能读到垃圾内存（真机日志出现异常大经度），再烘焙为 ECEF 后表现为青色线和黄色面描边从太白山样例区域辐射到屏幕边缘，容易被误判为 GeoJSON 解析错乱。现改为先复制上一角点值再插点；临时真机诊断同时确认修复后小范围面层 DEM 命中 `3992/3992`、线层 `159/159`，省级 GeoJSON 大层保护路径仍可加载和缩放；动态叠加面入口同时允许宿主只传真实角点（四边形传 4 点），内部自动补回首点让面描边闭合。构建核对 ID：`v0.1.3-20261027-drape-strokefix2`。
  ⑯ @Jin **HarmonyOS NEXT 在线 GeoJSON P0 真机验收**：`feature/geojson-url-data` 分支在鸿蒙 HAR LITE 构建中打通 `ArkTS addVectorLayer(httpUrl) → NAPI vectorCacheDir → C++ RemoteVectorCache 原子下载缓存 → lite_geojson_reader → VectorBuilder/VBO/拾取/贴地`。真机首次下载 669,489 bytes、解析 4 个 MultiPolygon 要素；重启后二次加载 `cache hit elapsed=0ms`、read/build 共约 268ms，且不再走 ArkTS 下载或 overlay 兜底。3D 地形开启后四省边界仍可显示；能力由 `RemoteVectorCache::kExperimentalRemoteGeoJsonSource` 守卫，可一键回退。
  ⑰ @Jin **在线 GeoJSON 岛洞解析、远程大面贴地与动态 overlay 边界修正（实验性，构建核对 `v0.1.3-20261029-remote-vector-drape35`）**：在 P0 URL Source 基础上继续修复 HarmonyOS NEXT LITE GeoJSON 对 Polygon/MultiPolygon 岛洞环的解析与三角剖分回归，陕西省级 `province.json` 真机解析为 4 个 MultiPolygon 要素，其中陕西外环 2434 点、3 个洞、洞点 51 个，未再出现洞间多余连线或几何错乱；远程 GeoJSON 与内存 overlay 的 3D VBO 路径拆分，在线大面使用独立 `uploadGlobeRemoteDrapedChunks()` 实验通路，按当前 DEM 覆盖细分、逐 chunk 标记 `terrainDraped`，运动/flyTo 中延迟重烘焙，停顿后再生成贴地 VBO，避免浏览过程中为整省大面同步采高造成卡顿。内存 overlay 的面填充在 DEM 烘焙后按 `isOverlay` 整层关闭对地形的深度测试，修复太白山小面被粗地形三角面局部遮挡造成的“破碎”；面外边界新增实验性 conformal outline ribbon：不再用屏幕空间横向扩边的 stroke shader，而是将中心线沿 DEM 加密、左右边分别偏移并重新采高，生成随坡面起伏的 `GL_TRIANGLES` 地表窄三角带（10km 测试面真机日志 `outline=0、conformalOutlineRanges=1、ribbonVerts=4476、ribbonHalfM=27.3`）。该边界方案以固定世界宽度换取旋转时不“飘”，尚未做到恒定像素宽度，后续可继续优化；开关和代码均集中在 `Renderer.cpp`，可整体回退到旧 stroke。透明填充样式（fill alpha=0）已由 Demo 验证 2D/3D 仅显示省界，但当前仍会构建 fill 几何，后续需在 `fillAlpha<=0` 时跳过 earcut/fill VBO/远程贴地烘焙。
  ⑱ @Jin **本地纯线 DEM 贴地与高等级视角遮挡修复（实验性，构建核对 `v0.1.3-20261029-local-line-drape36e`）**：新增仅针对本地文件、非 overlay、非在线 GeoJSON、无 fill/outline/point/icon 的纯 `MultiLineString` 实验通路；低空等待精细 DEM 后沿线加密采高并按 ring 分 chunk，手势/flyTo 中防抖延迟重建；地形加载过渡期和 z3~z6 等高等级视角逐 chunk 临时关闭线对地形的深度测试，避免粗地形瓦片把陕西省界埋住。真机 HUD 实测 z3/z4/z5 场景品红线连续可见，用户人工确认 z4/z5/z6 通过；无地形、太白山 overlay 样例和在线省级大面加载回归正常。遗留：陕西省级 Polygon/MultiPolygon 大面在 3D 地形下仍会被遮挡且不限级别，已列入后续未解决待办。
  ⑲ @Jin **图层初始化参数入参化 layer-init-options（实验/可回退，2026-11-11 已合入 main，提交 23f4ed7）**：3D Tiles 的 `heightOffset` 与瓦片层的 `serviceZoomOffset` 支持建层 options 一次性传入，免“先建层后补 setter”的首帧零偏移跳变。
    - 瓦片层：`TileLayerOptions` 新增 `serviceZoomOffset`（沿用引擎 `[-3,2]` 钳制），Harmony 新增 `addTileLayerWithLayerOptions(cacheDir, url, maxLevel, overlay, options)`，options 含 `crs/tmsY/tileMatrixOffset/serviceZoomOffset` 全可选字段；
    - 3D Tiles：C++ 新增 `Tileset3DOptions{heightOffset}` 与 `addTileset3D(url, opts)` 重载，旧单参入口以 nullptr 委托保留；Harmony 新增 `addTileset3DWithOptions(url, {heightOffset})`，建层后立即写入图层原子量、下一帧 uniform 生效；
    - 同步修复一个启动崩溃：`addTileLayer` 在 `std::move(layer)` 后的日志仍解引用空 `unique_ptr`（SIGSEGV @0x7c），改为 move 前把偏移落本地变量；
    - 既有 setter（`setLayerZoomOffset`/`setTileset3DHeightOffset`）全部保留并可运行时覆盖初值；options 缺省或恒为 0 时旧行为完全不变，删除 WithOptions 接线即可整体回退；真机验证见 `docs/jin-modification-records.md` 第七节。Android JNI/Kotlin 入口（含 3D Tiles 系列）待移植，已列入待办。
  ⑳ @Jin **本地面状要素 3D 地形贴地 polygon-terrain-drape（实验性/可回退，构建核对 `v0.1.5-20261120-polydrape1`，P0/P1/P2 真机分级已通过）**：修复 3D 地形开启后本地文件来源（shp/kml/geojson/gpkg 等格式无关）与 `addGeoJSONLayer` data 字符串的 Polygon/MultiPolygon 顶点停在椭球面、被地形深度测试剔除而埋入山体/整层不可见的问题。新增与 drape36 纯线门控对称的 `Renderer::isExperimentalLocalDrapedPolygonLayer()`（非 overlay、非在线源、含 fill/outline 即命中，覆盖仅描边面与面线点混合层），把本地面接入既有共享烘焙函数 `uploadGlobeRemoteDrapedChunks()`：自适应细分采高、10 万填充顶点预算、精细覆盖 ≤1° 门限、500km 高度门限、运动防抖（450ms/1200ms）与逐 chunk `terrainDraped` 深度策略全部复用；采到 DEM 的 chunk 关闭对地形的深度测试稳定盖在地表，未覆盖的平面 chunk 保留深度测试防穿透山体，面描边同步逐块贴地，混合层点/图标仅在 DEM 直接命中时抬升、未命中保持平面。改动集中在 `Renderer.{h,cpp}`，总开关 `kExperimentalLocalPolygonTerrainDrape=false` 即回到 main 椭球平面路径，无公开 API/文件格式/持久化变化；OHOS clang `-fsyntax-only` 在 full/lite 双宏口径下零警告通过。真机（5KLBB25911200313）分级验收：P0 本地文件混合层 `hits=3198/3198`、内联 data 层 `1627/1645`、太白山跨山脊面 `3915/3926`（烘焙高程 2119~3712m，与拔仙台量级吻合）；P1 小中面两次烘焙 87.4%/100% 命中、6~37ms；P2 陕西省级 MultiPolygon（外环 26891 点+3 洞、80952 填充顶点）10 万预算保护两次正确触发（`fillGuard=1`），跨 8 缩放级仅 2 次烘焙（防抖生效），命中 40.0%→87.7%、单轮 256~317ms 无卡死，z6/55° 省界连续贴合无破碎；2D↔3D 切换与 500km 门限回归正常、全程零崩溃。剩余 T7 混合点高差专项与 T8 拾取/双形态等回归见方案 7.5，任务分解与全部真机数据见 `docs/design/polygon-terrain-drape-proposal.md`。
  ㉑ @Jin **通用 GeoPackage/OGR CRUD 核心 P1（实验/内部能力，分支 `feature/generic-geopackage-api`，2026-12-02）**：新增 `bridge/gpkg_io.cpp` 与 `bridge_api.h` 的 `gcbridge::gpkgCreate/ListLayers/CreateLayer/DeleteLayer/CreateField/DeleteField/InsertFeature(s)/UpdateFeature/DeleteFeature/ReadFeatures/GetFeature`；要素统一走 GeoJSON，`properties.__fid` 映射 `SetFID`，批量插入使用事务，写操作按路径互斥，二进制字段按 base64，读要素默认重投影到 WGS84。Android/Harmony full/桌面 CMake 已接线；Harmony LITE 在 `lite_gdal_stubs.cpp` 补同名桩（写接口返回中文不支持、读接口空串）。Harmony full/lite 双构建通过，full 含 GDAL/OGR 且未裁剪产物含全部 `gcbridge::gpkg*` 符号，lite GDAL/OGR 动态符号为 0 并保留 `readLiteGeoJsonFile`；HAR 已归档到 `build/ohos-har/`。2026-12-03 在 HarmonyOS NEXT 真机 `5KLBB25911200313` 完成真实 `.gpkg` 闭环：应用沙箱内建库并覆盖建层、批量插、范围读、FID 读写、改几何、删要素、字段增删、纯属性图层增删，24 项检查全过、最终保留 2 条要素、文件 102400 字节。期间修复 OGR 未继承 PROJ 搜索路径导致的 `Cannot find proj.db`（`bridge/srs.cpp` 同步 `OSRSetPROJSearchPaths`），以及空 GPKG 只读打开被 GDAL 拒绝的问题（`openVector` 同时带 RASTER 标志、`gpkgListLayers` 空库回退 update 模式）。新增调试专用 `nativeGpkgSelfTest` NAPI 与 ArkTS `NativeGpkg.selfTest(path)`，仅由 Demo `aa start ... --ps debugAutoTest gpkg-self-test` 触发；正式 P2 CRUD 门面仍未落地，不作为稳定公开 API。回退删除新增源文件、桩、声明、NAPI/ArkTS 自测入口与三处 CMake 条目即可。
  ㉒ @Jin **通用 GeoPackage CRUD 双平台门面（实验/内部能力，2026-12-05）**：Android Kotlin/JNI 与 Harmony ArkTS/NAPI 已接入 14 个同语义操作，统一 `{ok:true,data}` / `{ok:false,error:{code,message}}`；Feature 几何按 RFC 7946 WGS84 与目标层 SRS 互转，顶层 `Feature.id` 用作 FID 并兼容旧 `properties.__fid`，批量插入事务失败整批回滚，删库包含 SQLite sidecar 且幂等。Harmony full/lite HAR 与 Demo HAP 均构建成功；full 真机公开门面自测 21 项全部通过，覆盖 FILE_EXISTS/LAYER_EXISTS/FIELD_EXISTS/FID_CONFLICT/FEATURE_NOT_FOUND/LAYER_NOT_FOUND、EPSG:3857 往返、分页、binary、回滚和删除；内置 `mytest.gpkg` 的 7/7 业务图层在真机加载通过；lite 真机确认返回 `LITE_UNSUPPORTED`。full/lite HAR 归档于工作区 `build/ohos-har/`，命令及逐项状态见 `docs/design/generic-geopackage-facade-api-design.md`。Android Kotlin 与 JNI/C++ 编译单元通过；完整 AAR 链接和 Android 运行回归暂缺 `globecore/src/main/cpp/jniLibs/arm64-v8a/libcurl.a`。诊断自测已从 Harmony `index.d.ts` 与 NAPI 注册表移除；Demo 的 `gpkg-self-test` 直接调用公开门面。此能力仍为 feature 分支实验 API，未发版。
- @Jin **GPKG 子图层与 QGIS 默认样式 P2.1（实验/内部能力，分支 `feature/generic-geopackage-api`，2026-12-03）**：
  `gpkgListLayers` 增加 `geomKind`（point/line/polygon/none）与 `hasDefaultStyle/styleName`；
  新增 `gcbridge::gpkgGetLayerStyle` 解析 `layer_styles` 的 QGIS 默认 SLD（单符号填充/描边/透明度/点大小/标注）；
  `GlobeEngine::addVectorLayer` 末位增加 `layerName`，`VectorReader` 只读指定子图层，使多图层 GPKG 可按子层独立建 index、样式、标注、显隐、绘制顺序与拾取；
  Harmony 新增 `NativeGpkg.listLayers/layerStyle` 与 `NativeMapView.addVectorLayer(..., layerName?)`；Android 增加同名 `NativeGpkg` 门面、JNI 桥接和 `NativeMapView.addVectorLayer(..., layerName="")`。
  真机 `mytest.gpkg`（7 个业务层 + `layer_styles`）验证 7/7 独立加载，河流 `#1F78B4`、县界 `#E77148@32%`、保护区 `#987DB7@51%`、城市点 `#FF9E17` 与 13 个 `NAME` 标注按 QGIS 样式呈现，调试场景 `--ps debugAutoTest gpkg-sublayers`。
  HAR 已按 lite/full 双形态复出并归档到 `build/ohos-har/`：lite 的 GDAL/OGR 动态符号为 0，full 含 `GDALOpen/RegisterOGRLIBKML` 等符号，两版均注册 `nativeGpkgListLayers/LayerStyle`。
  Android JNI 复用 `bridge/gpkg_io.cpp` 的共享实现；验证记录见 `docs/jin-modification-records.md` 第十七节。
  回退：移除 `layerName` 参数与样式读取函数、恢复单样式全层读取即可；Demo 调试场景可独立删除。
  > 维护约定：**每次改动定稿后同步更新本版本说明**（与代码提交同批），未发版工作累积在本条，发版时再改版本号与“当前发布”标记。
- **0.1.4.0（当前发布）**：三项合入——
  ① **GeoPackage 工程读写**：新增 `bridge/geopackage_io.cpp`，OGR GPKG 驱动实现工程文件（七表：tracks / measures / photos / media_groups / survey_plots / project_meta / layer_refs）整体读写，Kotlin/ArkTS 侧以 JSON 跨桥传输；写入整文件 tmp+rename **原子替换**，五张要素表 **SetFID 落盘**使记录 id 持久化（重写不重编号），读侧缺列宽容回退、写侧整文件重建自动升级 schema；
  ② **着色器精度修复**：顶点着色器中 `vNormal`/`vViewDir` 归一化移至顶点阶段，避免 `mediump` varying 插值大数值 ECEF 坐标丢精度，修复真机 3D 光照无明暗过渡问题（模拟器 SwiftShader 不受影响）；
  ③ **瓦片缓存 MBTiles 后端**：`TileCache` baseDir 以 `.mbtiles` 结尾即走 SQLite 单文件后端（WAL、TMS y 翻转、标准 tiles/metadata 表），tiles 表带扩展列 `added_at`（入库时间 Unix 秒，新建即带、老库打开自动 ALTER 补列、旧行 NULL=未知）；目录式 `<z>/<x>_<y>.tile` 旧布局保留可用，双后端按路径后缀分派。
  v0.1.4.0 tag 后追加（未重新打版）：鸿蒙 HAR CMake 补齐 11 个落后引擎源（修复 `libglobecore.so`
  链接缺符号）；`geopackage_io` photos 表新增 `photo_data` BLOB 列（主照片随工程文件入库，
  分享单文件自带照片，文件缺失时读侧回退库内 BLOB）。
- **0.1.3.x**：tif/img 栅格加载专项与稳定性修复——手写 PNG 编码器取代缺失的 GDAL PNG 驱动（栅格瓦片可生成可落盘）、投影栅格 LOCAL_CS 退化修复与四至单一口径（`raster/RasterSrsRepair.h`）、新增 `removeTileLayer` 删层墓碑回收、读带统一 WGS84 VRT 口径；修复图层容器 UI/GL 线程竞争崩溃（`GlobeEngine::layersMtx_`），瓦片加载改「级别最细优先 + 祖先链深度帽」排序（叶子先出图）；另含 RHI 抽象层（GLES2 默认，Vulkan 骨架经 `GLOBECORE_VULKAN_BACKEND` 编译守卫）与 terrain/gltf/MVT/KTX2 模块骨架。技术明细见仓库内 `版本迭代.md`（本地文件）。
- **0.1.2.0**：修复两处 KML/KMZ 渲染色问题——① 无名/非 styleUrl 型 KML/KMZ（ArcGIS、
  MapInfo 导出）按「几何前两个顶点坐标签名」兜底取色，避免要素全无名时按名映射恒空而不按原文件配色；
  ② 图层管理改「整层样式」生效：新增 `hasFillColor`/`hasLineColor` 按通道覆盖标志，仅在整层未显式设该
  通道时才用 KML 源色覆盖，使填充/描边颜色可被整层样式覆盖、线宽统一。改动落在 `vector/`（`KmlStyle`、
  `VectorReader`、`VectorBuilder`、`VectorGeometry`）、`GlobeEngine` 及 JNI/NAPI 桥接与 `VectorStyle` 门面，
  两端共用引擎源同步；Android `com.zys:globecore:0.1.2.0` 与鸿蒙 `@zys/globecore:0.1.2` 一并发版，
  API/ABI/产物兼容 0.1.1.0，三方库版本未变更。
- **0.1.1.1**：Android / HarmonyOS 两端 **demo** 调整（不改库 API/ABI/产物）——删除内置离线基图、默认改高德在线影像；
  演示项按 01 仅 3D（放大/缩小/旋转/仰角按钮）、02 2D/3D 切换、03/04 默认 2D 重排；鸿蒙矢量 demo
  随包 `rawfile/sample.geojson`（解压到 `filesDir`）免推送即可拾取；两端 demo 删除坐标转换演示页（PROJ demo 入口，库 `NativeSrs` 保留），测量叠加层改「顶点标记层 + 几何层」双图层
  （对齐 MobileMap-android），首点即出点给出即时点击反馈。引擎与桥接层零改动。
- **0.1.1.0**：新增 HarmonyOS NEXT 双平台支持（`globecore-harmonyos` 工程 + `build-scripts --target ohos`）；
  Android 侧仅 `Log.h` 平台分派适配，API/ABI/产物与 0.1.0.0 完全兼容；三方库版本未变更。
  GitHub Release tag `v0.1.1.0` 与 Maven `com.zys:globecore:0.1.1.0` 发布随本次改造一并打点
  （当时走 `.github/workflows/publish-maven.yml` 自动发布；该 workflow 现已移除，改为本地手工部署）。
- **0.1.0.0**：Android 单平台首个正式版（AAR + Maven 仓 + prebuilt-libs 产物包）。

## 许可与第三方声明

本项目为**独立实现**，仅参照同类开源地球渲染器的公开行为与概念进行设计，**未使用、未链接、未衍生**任何
第三方渲染引擎源码；本项目与任何第三方开源项目**无任何隶属或背书关系**。
本仓库源码按 MobileMap 项目许可发布。产物 AAR 静态链接以下第三方库，对外分发时须保留其版权声明：

| 库 | 版本 | 许可证 |
|---|---|---|
| GDAL | 3.7.0 | MIT |
| PROJ | 9.0.0 | MIT |
| libkml | 1.3.0 | BSD-3 |
| SQLite | 3.37.2 | public domain |
| expat | 2.4.8 | MIT |
| zlib | 1.2.13 | zlib |
| uriparser | 0.9.8 | MIT |
| minizip | (zlib 附带) | zlib |
| OpenSSL | 1.1.1w | Apache-style 2.0（并入 libcurl.a） |
| libcurl | 8.4.0 | curl |
| boost（仅头文件，libkml 依赖） | — | BSL-1.0 |
