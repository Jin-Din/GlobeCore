# @Jin upstream（z-gis/GlobeCore）同步评估存档

> 评估日期：2026-11-13。结论：**暂不合并**（用户拍板）。本文件用于下次决定同步时直接复用，避免重复分析。
> 本地方：`main` HEAD `163093c`；fork 父源 remote 名 `upstream` = https://github.com/z-gis/GlobeCore。
> 网络注意：直连 github 443 间歇重置，fetch 需走代理 `git -c http.proxy=http://127.0.0.1:7897 fetch upstream`；upstream push 已禁用（安全）。

## 1. 分叉概况（评估时点）

- 共同祖先 merge-base：`7eb0e4a`（上游 0.1.4 基线）
- 本地 main 领先 **34** 个提交；upstream 领先 **3** 个提交。
- upstream 三个新提交：
  1. `0335594` feat: GeoPackage NAPI 鸿蒙桥 + 共享引擎源 geopackage_core；HAR 升 0.1.4
  2. `3ff3fd4` docs: 移除失效 prebuilt-libs 链接
  3. `90a242c` feat: 0.1.5——引擎版本单一真源（cmake/Version.*、VERSION、NativeVersion）与长按透传，gpkg 备注列/零面积四至修复
- upstream 新增 15 个文件，全部为干净新增、零冲突：
  `VERSION`、`cmake/GlobeCoreVersion*.cmake`、`cmake/globecore_version.h.in`、
  `bridge/geopackage_core.{h,cpp}`、`bridge/tile_migrate.{h,cpp}`、
  `ohos/napi_geopackage.cpp`、`ets/NativeGpkg.ets`、`ets/NativeTiles.ets`、`ets/NativeVersion.ets`、
  `core/Version.{h,cpp}`、`java/.../NativeVersion.kt`。

## 2. 试合并冲突实测（隔离 worktree，只读，已清理）

共 **12 个文件、16 个冲突块**，无灾难性/大面积重写冲突。

### 低难度（机械融合）
| 文件 | 情况 | 解法 |
|---|---|---|
| library/Index.ets | 纯增量导出（本地地形组 vs upstream gpkg 组） | 两边都留 |
| ohos/napi_init.cpp（2 块） | 纯增量 Register 函数 | RegisterTerrainCore 与 RegisterGeoPackage 都留 |
| oh-package.json5 | 版本号 0.1.5-dev vs 0.1.5 | 协商（ohpm 不收四段 semver） |
| BuildProfile.ets | debug/dev vs release 生成物 | 取本地版 |
| README.md、library/README.md | 文档 | 保 @Jin 段 + 补 gpkg/版本说明 |

### 中难度（同一问题双方各改，需人工判定）
- **ohos/napi_util.h（2 块）**：同一 HarmonyOS TypedArray「length 返回字节数」bug，双方各修。
  本地内联 `elemCount`（@Jin，能正确 length/elemSize 归一，兼容 subarray）；upstream 抽 `NapiClampLength` 助手，
  但其只钳到 buffer 容量、**不识别字节口径，subarray 场景会算错**。
  结论：**保留本地归一逻辑**，可借助手函数名统一调用点，禁止简单并列。
- **render/Renderer.cpp**：本地 `GLOBECORE_BUILD_ID` 宏 vs upstream 改为空（转向 Version 单一真源）。两套版本机制需定主次。
- **render/Renderer.h**：本地地形/3D Tiles 大量声明 vs upstream 小改，逐块核对。
- **cpp/CMakeLists.txt（2 块）**：源清单 terrain vs geopackage/tile_migrate；以及 LITE 桩 `${GC_GDAL_SOURCES}` vs upstream 真 GDAL 桥源列表。

### 高难度（必须以本地为主）
- **ohos/XComponentBridge.cpp（2 块）+ ets/MapGestures.ets（1 块）**：
  upstream 也修「双指降单指跳图」，但是简化版；本地 T9 系列（grace 帧 + 35vp 步长拦截 + 基准重建）经真机多轮定稿、更成熟。
  原则：**手势保本地 T9，再吸收 upstream 长按透传**（本地其实已有 postPendingTap/cancelPendingLongPress，长按增量很小）。

## 3. 最大风险：GeoPackage 与 LITE 构建根本冲突

- `geopackage_core.cpp` 直接 `#include "gdal/ogrsf_frmts.h"`，用 OGRFeature/GDALDataset::ExecuteSQL，**强依赖真 GDAL/OGR**。
- 本仓主力交付为 GLOBECORE_LITE=ON（GDAL/PROJ 由 lite_gdal_stubs.cpp 桩替代）。
- lite 直接编入 gpkg 真源 → 缺 GDAL 符号、**链接失败**。两条路线：
  - **方案 A（推荐）**：gpkg 源仅 full（LITE=OFF）编入；lite 下 gpkg 接口补桩，返回中文「lite 构建不支持」，能力降级不崩溃。
  - 方案 B：暂不编入 gpkg，只吸收版本体系/文档/长按，待需要时再开 full 工具链。

## 4. 合并价值与建议（暂缓的依据）

- 真正新能力只有 GeoPackage，且仅 full 包可用；当前主线是 lite，短期用不上。
- 长按透传、TypedArray 修复、捏合防跳三件，本地均已独立实现且版本更优，upstream 无实质增量。
- 版本单一真源体系有工程价值，但需与 GLOBECORE_BUILD_ID 真机核对机制协调，不能直接替换删除。
- 结论：非紧急；但分叉会持续扩大（评估时已 34 vs 3），建议在迭代空档做一次同步消除技术债。

## 5. 日后启动同步的执行清单（届时照做，勿直接动 main）

1. 新建 `feature/sync-upstream-015`，禁止直接在 main merge。
2. 解冲突原则：手势两文件保本地 T9；napi_util 保本地字节归一；文档融合保留 @Jin。
3. gpkg 走方案 A（lite 补桩 / full 真编），先出 lite 包验证链接，llvm-nm 实证 GDAL 符号仍为 0、含 readLiteGeoJsonFile、ELF AArch64。
4. 版本机制：保留 GLOBECORE_BUILD_ID 真机核对能力，对接 upstream Version 真源。
5. 真机回归重点（均在冲突区）：手势 T9 防窜、4490 zoomOffset、地形低空黑块。
6. 定稿更新 README（干条）+ docs/jin-modification-records.md（详档）+ docs/api 两个平台 HTML，再合 main。
