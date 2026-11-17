# GeoPackage 工程文件表结构设计（@Jin）

> 最后更新：2026-11-17
> 对应实现：`globecore/src/main/cpp/bridge/geopackage_io.cpp`（写入 `writeGeoPackage`、读取 `readGeoPackage`）
> 引入版本：0.1.4.0（photos.photo_data BLOB 为该版本 tag 后追加）
> 构建约束：依赖 GDAL/OGR 的 GPKG 驱动，**仅 full 构建可用**；LITE 构建无真 GDAL，相关接口为桩实现

## 1. 总体设计

- `.gpkg` 本质是 SQLite 单文件，遵循 OGC GeoPackage 标准；空间表由 GDAL GPKG 驱动创建，标准元数据表（`gpkg_*`、`rtree_*`）由驱动自动维护，业务代码不直接读写。
- 库内共 **7 张业务表**，按 MobileMap 工程模型自定义：5 张要素表（含 1 张非空间表 `media_groups`）+ 2 张纯属性表。
- 跨 JNI/NAPI 桥以 Project JSON 传输：JSON 用驼峰键（如 `lineWidth`、`groupId`），落库列名为蛇形（`line_width`、`group_id`），映射关系在本文各表列出。
- 全部空间数据使用 **EPSG:4326 / WGS84**，轴顺序经纬度（`OAMS_TRADITIONAL_GIS_ORDER`），几何带 Z（海拔），点序列格式 `[[lon,lat,alt],...]`。
- 几何列由 GDAL 默认命名为 `geom`，内容为 GeoPackage 二进制 WKB（含 GeoPackage 头）。
- 布尔统一以 INTEGER 0/1 存储；空字符串视为未设置，落库为 NULL。

### 业务表总览

| 表名 | 类型 | 几何类型 | 用途 |
|---|---|---|---|
| `tracks` | 空间表 | LineString (Z) | 轨迹记录 |
| `measures` | 空间表 | 混合 Point/Line/Polygon (Z) | 测量记录，由 `type` 列区分形态 |
| `photos` | 空间表 | Point (Z) | 照片点位，含照片本体 BLOB |
| `media_groups` | 非空间表（wkbNone） | — | 照片分组，fid 即业务 id |
| `survey_plots` | 空间表 | 混合 Point/Polygon (Z) | 调查样地，扩展属性存 JSON 列 |
| `project_meta` | 非空间表（wkbNone） | — | 工程级键值元数据 |
| `layer_refs` | 非空间表（wkbNone） | — | 外部图层路径引用 |

## 2. `tracks`（轨迹）

空间表，`wkbLineString`，WGS84。创建位置：`geopackage_io.cpp` 中 `CreateLayer("tracks", ...)`。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | `id` | 业务 id，`SetFID` 显式落盘（id>0 时） |
| `geom` | LineString | BLOB | — | `points` | 轨迹线，点列 `[[lon,lat,alt],...]` |
| `name` | OFTString | TEXT | 256 | `name` | 轨迹名称 |
| `date` | OFTString | TEXT | 64 | `date` | 日期字符串 |
| `color` | OFTString | TEXT | 16 | `color` | 颜色值（字符串） |
| `hidden` | OFTInteger | INTEGER | — | `hidden` | 是否隐藏，0/1 |
| `line_width` | OFTInteger | INTEGER | — | `lineWidth` | 线宽，读取缺列/缺省回退 3 |

## 3. `measures`（测量记录）

空间表，`wkbUnknown`（同表混装多种几何），WGS84。几何形态由 `type` 列在写入时决定：

- `type == "point"` 且至少 1 个点 → `OGRPoint`
- `type == "area"` 或 `"polygon"` → `OGRPolygon`（外环自动闭合）
- 其余（`distance` / `line` / `angle` 等）→ `OGRLineString`

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | `id` | 业务 id，`SetFID` 落盘 |
| `geom` | Point/Line/Polygon | BLOB | — | `points` | 读取时 Polygon 只输出外环并去掉闭合重复点 |
| `name` | OFTString | TEXT | 256 | `name` | 记录名称 |
| `date` | OFTString | TEXT | 64 | `date` | 日期字符串 |
| `type` | OFTString | TEXT | 64 | `type` | 业务类型：point/distance/line/angle/area/polygon |
| `result` | OFTString | TEXT | 512 | `result` | 测量结果文本 |
| `color` | OFTString | TEXT | 16 | `color` | 颜色值 |
| `hidden` | OFTInteger | INTEGER | — | `hidden` | 是否隐藏，0/1 |
| `closed` | OFTInteger | INTEGER | — | `closed` | 是否闭合，0/1 |
| `line_width` | OFTInteger | INTEGER | — | `lineWidth` | 线宽，缺省回退 3 |

## 4. `photos`（照片点）

空间表，`wkbPoint`，WGS84，几何为 `OGRPoint(lon, lat, alt)`。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | `id` | 业务 id，`SetFID` 落盘；照片 BLOB 按 fid 惰性读取 |
| `geom` | Point (Z) | BLOB | — | `lon`/`lat`/`alt` | 读取时从几何拆出三个显式 JSON 字段 |
| `name` | OFTString | TEXT | 256 | `name` | 照片名称 |
| `photo_path` | OFTString | TEXT | 不限宽 | （取自 attachments[0].path） | 主照片路径，供 QGIS 等工具直接查看 |
| `photo_data` | OFTBinary | BLOB | — | — | 主照片二进制本体，随工程入库实现单文件自包含 |
| `timestamp` | OFTInteger64 | INTEGER | — | `timestamp` | 拍摄时间戳 |
| `attachments` | OFTString | TEXT | 不限宽 | `attachments` | 附件数组整体序列化的 JSON 字符串，格式见第 9 节 |
| `visible` | OFTInteger | INTEGER | — | `visible` | 是否可见，0/1，缺省回退 1（true） |
| `group_id` | OFTInteger64 | INTEGER | — | `groupId` | 所属 `media_groups` 分组 id，缺省 -1 |

`photo_data` 写入优先级：`photo_path` 文件存在则读文件入 BLOB；文件缺失则从替换前的旧库同 fid 继承 BLOB；两者皆无为 NULL。打开工程不读 BLOB，仅在显示照片回退时经 `nativeReadPhotoBlob` 按 fid 单独读取，避免整库大 IO。

## 5. `media_groups`（照片分组，非空间表）

`wkbNone` 普通属性表，无几何列，不注册到 `gpkg_geometry_columns`。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | `id` | 分组 id，`SetFID` 落盘，fid 即 id |
| `name` | OFTString | TEXT | 256 | `name` | 分组名称 |
| `created_time` | OFTInteger64 | INTEGER | — | `createdTime` | 创建时间戳 |
| `visible` | OFTInteger | INTEGER | — | `visible` | 是否可见，0/1，缺省回退 1 |

## 6. `survey_plots`（调查样地）

空间表，`wkbUnknown`，WGS84。几何选择：`plot_type == "point"` 且至少 1 个点 → `OGRPoint`；否则 → `OGRPolygon`。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | `id` | 业务 id，`SetFID` 落盘 |
| `geom` | Point/Polygon (Z) | BLOB | — | `points` | 样地点位或范围面 |
| `name` | OFTString | TEXT | 256 | `name` | 样地名称 |
| `plot_type` | OFTString | TEXT | 64 | `plotType` | 样地类型，point 或面类型 |
| `attributes` | OFTString | TEXT | 4096 | `attributes` | 扩展属性对象的 JSON 字符串；读取时原样反序列化嵌入（非转义字符串） |

## 7. `project_meta`（工程元数据，非空间表）

`wkbNone` 键值表，每行一个键。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | 说明 |
|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | 自增，无业务含义 |
| `key` | OFTString | TEXT | 256 | 元数据键名，取值见下 |
| `value` | OFTString | TEXT | 4096 | 元数据值，统一以字符串存储 |

固定键：`name`（工程名）、`description`（描述）、`srs`（坐标系标识）、`createTime`、`updateTime`（时间戳以整数字符串存储，读取时 `strtoll` 还原）。空值键不写行。

## 8. `layer_refs`（外部图层引用，非空间表）

`wkbNone`，每行一个外部图层路径。

| 列名 | OGR 类型 | SQLite 类型 | 宽度 | JSON 键 | 说明 |
|---|---|---|---|---|---|
| `fid` | 整型主键 | INTEGER PRIMARY KEY | — | — | 自增 |
| `layer_path` | OFTString | TEXT | 4096 | `layerRefs[]` | 外部图层文件路径；空串行跳过不写，读取时空值不输出 |

## 9. JSON 列格式约定

- `photos.attachments`：附件数组的 JSON 字符串，元素形如 `{"name":"文件名","path":"/abs/path.jpg","time":1715000000000}`；`photo_path` 列取首个元素的 `path`。读取时若该列为空但 `photo_path` 非空，自动回退生成单元素数组。
- `survey_plots.attributes`：任意 JSON 对象的字符串化存储，读取侧校验首字符为 `{` 才原样嵌入输出。
- 点序列统一为 `[[lon,lat,alt],...]`，输出精度：经纬度 `%.8f`、高程 `%.3f`。

## 10. GDAL 自动维护的标准表（非业务自定义）

以下表由 GPKG 驱动在建库/建图层时自动创建与更新，业务代码无显式 SQL：

| 标准表 | 作用 |
|---|---|
| `gpkg_contents` | 每个图层一行：表名、数据类型（features/attributes）、SRS id、四至范围 |
| `gpkg_spatial_ref_sys` | 坐标系定义，本库写入 WGS84（EPSG:4326） |
| `gpkg_geometry_columns` | 空间表的几何列名、几何类型、SRS、Z/M 标志 |
| `rtree_<表>_<几何列>` | 各空间表的 R*Tree 空间索引虚拟表 |
| `sqlite_sequence` 等 | SQLite 自增主键簿记表 |

非空间表（`media_groups`/`project_meta`/`layer_refs`）以 `wkbNone` 创建，仅出现在 `gpkg_contents`（attributes 类型），不进 `gpkg_geometry_columns`。

## 11. 写入与兼容机制

- **原子写**：先写 `<path>.tmp`，全部成功后 `rename` 替换正式文件；失败只留 `.tmp` 残片，正式工程文件不受影响。
- **整库重建即 schema 升级**：每次保存都新建库重写七表，新增列随新版本自动生效，无需手写 ALTER。
- **id 持久化**：5 张带业务 id 的表（tracks/measures/photos/media_groups/survey_plots）在 id>0 时 `SetFID` 落盘，重写不重编号，保证 `group_id` 等跨表引用与按 id 命名的 Media 目录稳定。
- **读侧宽容回退**：图层不存在则输出空数组；列缺失走默认值（`line_width`→3、`visible`→1、`group_id`→-1），兼容旧版 gpkg。
- **几何读取**：Point 输出单点；Line 输出点列；Polygon 只取外环并剔除与首点重合的闭合末点。

## 12. 与 MBTiles 瓦片缓存的区别

二者都是 SQLite 单文件但用途与 schema 完全不同：

- 工程 `.gpkg`：本文件七表结构，存业务矢量/照片/元数据，走 OGR GPKG 驱动。
- 瓦片缓存 `.mbtiles`：标准 `tiles`/`metadata` 表（TMS y 翻转、WAL，`tiles` 带扩展列 `added_at`），走 `TileCache` 的 SQLite 后端，与 GeoPackage 互不读写。

## 13. 制作与验收

- 应用内：组装同构 Project JSON 后调 `GeoPackageWriter.nativeWriteGeoPackage(path, json)`（仅 full 构建）。
- 离线制作：Python osgeo（`ogr.GetDriverByName('GPKG')`）或 `ogr2ogr -f GPKG`，表名/列名必须与本文严格一致，否则读侧 `GetLayerByName` 取不到表，仅得到空工程且不报错。
- 验收：`ogrinfo project.gpkg` 核对图层与字段；QGIS 打开核对几何；`sqlite3` 查 `gpkg_contents`/`gpkg_geometry_columns` 确认注册；交换文件需在 full 构建的 App 中做读写回归。
