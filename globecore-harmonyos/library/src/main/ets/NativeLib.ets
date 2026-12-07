// NativeLib.ets —— libglobecore.so NAPI 桥接门面（对应 Android NativeLib.kt + NativeSrs/NativeLayerInfo/NativeVector）。
//
// 采用与 Android 一致的「native 句柄」模型：nativeCreate 返回 C++ GlobeEngine 实例地址（number），
// 后续调用透传，避免全局单例、支持多实例。
// 与 Kotlin 版差异（1.1.0 双平台口径）：
//  - GL 生命周期不再透传：surfaceCreated/Changed/drawFrame/releaseGl 由 nativeAttach/nativeDetach
//    + XComponent EGL 渲染线程接管（Android 上由 GLSurfaceView 宿主驱动）；
//  - nativeSetRenderCallback（反射 requestRender）→ nativeRequestRender(handle) 显式刷帧，
//    引擎侧瓦片到位回调已在 MapRenderHost 构造时内部接线（脏标记唤醒渲染线程）；
//  - 数组类型：double[] ↔ Float64Array、ARGB 像素 ↔ Int32Array（napi_util.h 口径），
//    本门面统一做 number[] ↔ TypedArray 归一，宿主只见普通数组；
//  - bridge 三组符号（PROJ/GDAL 元信息/矢量 IO）并入同一模块（Android 分为三个 JNI 门面类）。
import gc from 'libglobecore.so';
import common from '@ohos.app.ability.common';
import fs from '@ohos.file.fs';

// @Jin layer-init-options（实验/可回退）：具名初始化选项，ArkTS 禁止对象字面量作类型，故在底层门面定义、上层再导出。
/**
 * @Jin 瓦片图层初始化选项：crs/tmsY/tileMatrixOffset 同旧位置参数。
 * zoomOffset：单图层地理源选源层级偏置（2026-11-13 由 geoSourceLevelBias 对外更名），仅 crs=EPSG:4326/4490 生效，
 * 选源 s=clamp(z+zoomOffset)，引擎钳 [-2,1]，默认 0；天地图 c 注记层传 -1 可使字号与 3857 直连一致且无 GPU 放大模糊
 * （垂直保留约 1/cos(纬度) 服务固有扁率）；墨卡托图层传入静默忽略；仅建层生效，修改需重建图层。
 */
export interface TileLayerInitOptions {
  crs?: string;
  tmsY?: boolean;
  tileMatrixOffset?: number;
  zoomOffset?: number;
  // @Jin 垂直拉高补偿 [0,1]：1.0 默认各向同性；0.5 减半；0 字形方正（可能接缝轻微重影，仅建议注记层；实验封存默认 1.0）。
  geoVerticalCompensation?: number;
}

/** 3D Tiles 图层初始化选项：heightOffset 垂直高度偏移（米，正上负下），建层即写入、首帧生效。 */
export interface Tileset3DInitOptions {
  heightOffset?: number;
}

const TAG: string = 'globecore';

/// 颜色/像素等 #AARRGGBB 大值（>2^31-1）折算 int32 位模式（napi_get_value_int32 截断语义同 Kotlin Int）
function toInt32(v: number): number {
  return v | 0;
}

function toFloat64Array(v: number[] | undefined | null): Float64Array | null {
  if (v == null) {
    return null;
  }
  return Float64Array.from(v);
}

function toInt32Array(v: number[] | undefined | null): Int32Array | null {
  if (v == null) {
    return null;
  }
  const out = new Int32Array(v.length);
  for (let i = 0; i < v.length; i++) {
    out[i] = toInt32(v[i]);
  }
  return out;
}

function toIntArray(a: Float64Array | null): number[] | null {
  if (a == null) {
    return null;
  }
  return Array.from(a);
}

/**
 * NAPI 桥接入口（模块内部使用；宿主经 NativeMapView / NativeSrs / NativeLayerInfo / NativeVector
 * 门面访问，不直接依赖本文件与 libglobecore.so 类型声明）。
 */
export class NativeLib {
  private static loaded: boolean = false;
  private static loadFailed: boolean = false;

  /** 惰性加载 so；失败仅记录（对齐 Kotlin System.loadLibrary try/catch 口径），后续调用空转 */
  static ensureLoaded(): boolean {
    if (NativeLib.loaded) {
      return true;
    }
    if (NativeLib.loadFailed) {
      return false;
    }
    try {
      // import 顶层绑定即触发 dlopen + napi_module_register；此处触碰一次验证可用
      const ok: boolean = typeof gc.nativeCreate === 'function';
      if (!ok) {
        NativeLib.loadFailed = true;
        console.error(`${TAG}: libglobecore.so nativeCreate 缺失`);
        return false;
      }
      NativeLib.loaded = true;
      return true;
    } catch (e) {
      NativeLib.loadFailed = true;
      console.error(`${TAG}: Failed to load native library 'libglobecore.so': ${e}`);
      return false;
    }
  }

  // ── 生命周期 / GL 宿主 ──

  /** 创建 native GlobeEngine 实例，返回句柄（C++ 对象地址）；失败返回 0 */
  static nativeCreate(): number {
    if (!NativeLib.ensureLoaded()) {
      return 0;
    }
    return gc.nativeCreate();
  }

  /** 销毁 native GlobeEngine 实例（未 detach 的桥由 native 侧安全网先行拆除） */
  static nativeDestroy(handle: number): void {
    if (handle !== 0) {
      gc.nativeDestroy(handle);
    }
  }

  /** 绑定 XComponent surface：用 surfaceId 直建 OHNativeWindow 起渲染线程（不依赖 OnSurfaceCreated） */
  static nativeAttach(handle: number, surfaceId: number, width: number, height: number): boolean {
    if (handle === 0) {
      return false;
    }
    return gc.nativeAttach(handle, surfaceId, width, height);
  }

  /** 解绑 surface：停渲染线程并注销回调，GlobeEngine 数据态保留（可再 attach） */
  static nativeDetach(handle: number): void {
    if (handle !== 0) {
      gc.nativeDetach(handle);
    }
  }

  /** 请求一帧重绘（对应 Kotlin view.requestRender()；surface 未就绪时忽略） */
  static nativeRequestRender(handle: number): void {
    if (handle !== 0) {
      gc.nativeRequestRender(handle);
    }
  }

  // ── 相机 / 视图模式 / 手势 ──

  static nativeSetCamera(handle: number, latitudeDeg: number, longitudeDeg: number,
    altitudeMeters: number, headingDeg: number, tiltDeg: number, rollDeg: number,
    fieldOfViewDeg: number, altitudeMode: number): void {
    if (handle !== 0) {
      gc.nativeSetCamera(handle, latitudeDeg, longitudeDeg, altitudeMeters,
        headingDeg, tiltDeg, rollDeg, fieldOfViewDeg, altitudeMode);
    }
  }

  /** @Jin 在 C++ GL 帧循环中平滑飞到目标相机；durationMs<=0 时由 native 退化为即时 setCamera。 */
  static nativeFlyToCamera(handle: number, latitudeDeg: number, longitudeDeg: number,
    altitudeMeters: number, headingDeg: number, tiltDeg: number, rollDeg: number,
    fieldOfViewDeg: number, altitudeMode: number, durationMs: number): void {
    if (handle !== 0) {
      gc.nativeFlyToCamera(handle, latitudeDeg, longitudeDeg, altitudeMeters,
        headingDeg, tiltDeg, rollDeg, fieldOfViewDeg, altitudeMode, durationMs);
    }
  }

  /** 读回 [lat, lon, alt, heading, tilt, roll, fov, altMode]；句柄已释放返回 null */
  static nativeGetCamera(handle: number): number[] | null {
    if (handle === 0) {
      return null;
    }
    return toIntArray(gc.nativeGetCamera(handle));
  }

  static nativeSetViewMode(handle: number, mode: number): void {
    if (handle !== 0) {
      gc.nativeSetViewMode(handle, mode);
    }
  }

  static nativeGetViewMode(handle: number): number {
    if (handle === 0) {
      return 0;
    }
    return gc.nativeGetViewMode(handle);
  }

  static nativePanBy(handle: number, dxPx: number, dyPx: number): void {
    if (handle !== 0) {
      gc.nativePanBy(handle, dxPx, dyPx);
    }
  }

  static nativeZoomBy(handle: number, factor: number, focusXpx: number, focusYpx: number): void {
    if (handle !== 0) {
      gc.nativeZoomBy(handle, factor, focusXpx, focusYpx);
    }
  }

  static nativeRotateHeading(handle: number, deltaDeg: number): void {
    if (handle !== 0) {
      gc.nativeRotateHeading(handle, deltaDeg);
    }
  }

  static nativeRotateTilt(handle: number, deltaDeg: number): void {
    if (handle !== 0) {
      gc.nativeRotateTilt(handle, deltaDeg);
    }
  }

  // ── 瓦片 / 栅格图层 ──

  static nativeAddTileLayer(handle: number, cacheDir: string, urlTemplate: string,
    maxLevel: number, overlay: boolean): void {
    if (handle !== 0) {
      gc.nativeAddTileLayer(handle, cacheDir, urlTemplate, maxLevel, overlay);
    }
  }

  // @Jin EPSG:4326/4490 地理在线瓦片适配（feature/epsg-4490，实验、可回退）。
  static nativeAddTileLayerWithOptions(handle: number, cacheDir: string, urlTemplate: string,
    maxLevel: number, overlay: boolean, crs: string, tmsY: boolean, tileMatrixOffset: number): void {
    if (handle !== 0) {
      gc.nativeAddTileLayerWithOptions(handle, cacheDir, urlTemplate, maxLevel, overlay, crs, tmsY, tileMatrixOffset);
    }
  }

  // @Jin layer-init-options（实验/可回退）：options 对象形态，字段全可选，缺省与旧 8 参入口同默认值。
  static nativeAddTileLayerWithLayerOptions(handle: number, cacheDir: string, urlTemplate: string,
    maxLevel: number, overlay: boolean,
    options: TileLayerInitOptions): void {
    if (handle !== 0) {
      gc.nativeAddTileLayerWithLayerOptions(handle, cacheDir, urlTemplate, maxLevel, overlay, options);
    }
  }

  static nativeSetLayerVisible(handle: number, index: number, visible: boolean): void {
    if (handle !== 0) {
      gc.nativeSetLayerVisible(handle, index, visible);
    }
  }

  static nativeAddRasterLayer(handle: number, cacheDir: string, path: string): number {
    if (handle === 0) {
      return -1;
    }
    return gc.nativeAddRasterLayer(handle, cacheDir, path);
  }

  /** 移除一个瓦片图源图层（含栅格层，墓碑；index 为 addTileLayer/addRasterLayer 加入次序） */
  static nativeRemoveTileLayer(handle: number, index: number): void {
    if (handle !== 0) {
      gc.nativeRemoveTileLayer(handle, index);
    }
  }

  /** 最近一次 nativeAddRasterLayer 失败原因（中文）；成功或从未失败 null。供宿主 Toast 展示 */
  static nativeGetRasterAddError(handle: number): string | null {
    if (handle === 0) {
      return null;
    }
    return gc.nativeGetRasterAddError(handle);
  }

  /** 添加全幅加载栅格图层（后台整幅直读，独立索引空间）；返回新图层索引，无效 -1 */
  static nativeAddRasterImageLayer(handle: number, cacheDir: string, path: string): number {
    if (handle === 0) {
      return -1;
    }
    return gc.nativeAddRasterImageLayer(handle, cacheDir, path);
  }

  /** 设置指定全幅栅格图层可见性（index 为 nativeAddRasterImageLayer 加入次序） */
  static nativeSetRasterImageVisible(handle: number, index: number, visible: boolean): void {
    if (handle !== 0) {
      gc.nativeSetRasterImageVisible(handle, index, visible);
    }
  }

  /** 可见全幅栅格层是否仍有未完成的整幅加载/纹理上传（纯查询不触发重绘） */
  static nativeHasRasterLoading(handle: number): boolean {
    if (handle === 0) {
      return false;
    }
    return gc.nativeHasRasterLoading(handle);
  }

  /** 取指定全幅栅格层的加载失败原因（中文）；未失败/越界/已成功加载 null */
  static nativeGetRasterImageError(handle: number, index: number): string | null {
    if (handle === 0) {
      return null;
    }
    return gc.nativeGetRasterImageError(handle, index);
  }

  // ── 矢量图层 ──

  /** iconArgb 为 ARGB 像素数组（>2^31 大值经 toInt32 折算，口径同 Kotlin IntArray） */
  static nativeAddVectorLayer(handle: number, path: string,
    fillColor: number, outlineColor: number, outlineWidth: number,
    lineColor: number, lineWidth: number,
    pointColor: number, pointRadiusDp: number,
    fillExplicit: boolean, lineExplicit: boolean,
    labelField: string, labelColor: number, labelSize: number,
    labelOutline: boolean, labelOutlineColor: number,
    featureStyleOverride: string,
    iconArgb: number[] | undefined | null, iconW: number, iconH: number,
    hasExtent: boolean, minLon: number, minLat: number, maxLon: number, maxLat: number,
    // @Jin 第 27 个 NAPI 参数：HarmonyOS NEXT 宿主应用私有矢量缓存目录，在线 GeoJSON 下载后由 native 读取。
    maxFeatures: number, vectorCacheDir: string,
    // @Jin 第 28 个 NAPI 参数：多图层数据源只读指定子图层（空串=全部图层）。
    layerName: string): number {
    if (handle === 0) {
      return -1;
    }
    return gc.nativeAddVectorLayer(handle, path,
      toInt32(fillColor), toInt32(outlineColor), outlineWidth,
      toInt32(lineColor), lineWidth,
      toInt32(pointColor), pointRadiusDp,
      fillExplicit, lineExplicit,
      labelField, toInt32(labelColor), labelSize,
      labelOutline, toInt32(labelOutlineColor),
      featureStyleOverride,
      toInt32Array(iconArgb), iconW, iconH,
      hasExtent, minLon, minLat, maxLon, maxLat, maxFeatures, vectorCacheDir, layerName);
  }

  // @Jin 专用 GeoJSON 入口：url（本地路径/http(s)）与 data（GeoJSON 字符串）互斥，同空/同非空 native 返回 -1。
  static nativeAddGeoJSONLayer(handle: number, url: string, data: string,
    fillColor: number, outlineColor: number, outlineWidth: number,
    lineColor: number, lineWidth: number,
    pointColor: number, pointRadiusDp: number,
    fillExplicit: boolean, lineExplicit: boolean,
    labelField: string, labelColor: number, labelSize: number,
    labelOutline: boolean, labelOutlineColor: number,
    featureStyleOverride: string,
    iconArgb: number[] | undefined | null, iconW: number, iconH: number,
    hasExtent: boolean, minLon: number, minLat: number, maxLon: number, maxLat: number,
    maxFeatures: number, vectorCacheDir: string): number {
    if (handle === 0) {
      return -1;
    }
    return gc.nativeAddGeoJSONLayer(handle, url, data,
      toInt32(fillColor), toInt32(outlineColor), outlineWidth,
      toInt32(lineColor), lineWidth,
      toInt32(pointColor), pointRadiusDp,
      fillExplicit, lineExplicit,
      labelField, toInt32(labelColor), labelSize,
      labelOutline, toInt32(labelOutlineColor),
      featureStyleOverride,
      toInt32Array(iconArgb), iconW, iconH,
      hasExtent, minLon, minLat, maxLon, maxLat, maxFeatures, vectorCacheDir);
  }

  static nativeUpdateVectorExtent(handle: number, index: number, hasExtent: boolean,
    minLon: number, minLat: number, maxLon: number, maxLat: number, maxFeatures: number): void {
    if (handle !== 0) {
      gc.nativeUpdateVectorExtent(handle, index, hasExtent, minLon, minLat, maxLon, maxLat, maxFeatures);
    }
  }

  static nativeHasVectorLoading(handle: number): boolean {
    if (handle === 0) {
      return false;
    }
    return gc.nativeHasVectorLoading(handle);
  }

  static nativeSetVectorLayerVisible(handle: number, index: number, visible: boolean): void {
    if (handle !== 0) {
      gc.nativeSetVectorLayerVisible(handle, index, visible);
    }
  }

  static nativeSetVectorMinLevel(handle: number, index: number, minLevel: number): void {
    if (handle !== 0) {
      gc.nativeSetVectorMinLevel(handle, index, minLevel);
    }
  }

  static nativeGetCameraZoomLevel(handle: number): number {
    if (handle === 0) {
      return 0;
    }
    return gc.nativeGetCameraZoomLevel(handle);
  }

  // @Jin 查询目标瓦片 LOD，用于 Demo 同时展示相机显示级别和实际纹理细分级别。
  static nativeGetTileZoomLevel(handle: number, maxLevel: number): number {
    if (handle === 0) {
      return 0;
    }
    return gc.nativeGetTileZoomLevel(handle, maxLevel);
  }

  static nativeSetTileLodOffset(handle: number, offset: number): void {
    if (handle !== 0) {
      gc.nativeSetTileLodOffset(handle, offset);
    }
  }

  // @Jin 开启/关闭“瓦片 LOD=地图显示级别”的实验模式。
  static nativeSetTileLodAlignDisplay(handle: number, align: boolean): void {
    if (handle !== 0) {
      gc.nativeSetTileLodAlignDisplay(handle, align);
    }
  }

  static nativeRemoveVectorLayer(handle: number, index: number): void {
    if (handle !== 0) {
      gc.nativeRemoveVectorLayer(handle, index);
    }
  }

  // ── 动态叠加层 ──

  static nativeAddOverlayLayer(handle: number,
    fillColor: number, outlineColor: number, outlineWidth: number,
    lineColor: number, lineWidth: number,
    pointColor: number, pointRadiusDp: number,
    labelColor: number, labelSize: number,
    labelOutline: boolean, labelOutlineColor: number,
    iconArgb: number[] | undefined | null, iconW: number, iconH: number): number {
    if (handle === 0) {
      return -1;
    }
    return gc.nativeAddOverlayLayer(handle,
      toInt32(fillColor), toInt32(outlineColor), outlineWidth,
      toInt32(lineColor), lineWidth,
      toInt32(pointColor), pointRadiusDp,
      toInt32(labelColor), labelSize,
      labelOutline, toInt32(labelOutlineColor),
      toInt32Array(iconArgb), iconW, iconH);
  }

  static nativeUpdateOverlayPoints(handle: number, index: number, lonlat: number[],
    fids: number[] | undefined | null, labels: string[] | undefined | null): void {
    if (handle !== 0) {
      gc.nativeUpdateOverlayPoints(handle, index, toFloat64Array(lonlat),
        toFloat64Array(fids), labels);
    }
  }

  static nativeUpdateOverlayLines(handle: number, index: number, lonlat: number[],
    vertexCounts: number[], fids: number[] | undefined | null, labels: string[] | undefined | null): void {
    if (handle !== 0) {
      gc.nativeUpdateOverlayLines(handle, index, toFloat64Array(lonlat),
        toFloat64Array(vertexCounts), toFloat64Array(fids), labels);
    }
  }

  static nativeUpdateOverlayPolygons(handle: number, index: number, lonlat: number[],
    ringVertexCounts: number[], ringsPerFeature: number[],
    fids: number[] | undefined | null, labels: string[] | undefined | null): void {
    if (handle !== 0) {
      gc.nativeUpdateOverlayPolygons(handle, index, toFloat64Array(lonlat),
        toFloat64Array(ringVertexCounts), toFloat64Array(ringsPerFeature),
        toFloat64Array(fids), labels);
    }
  }

  static nativeRemoveOverlayLayer(handle: number, index: number): void {
    if (handle !== 0) {
      gc.nativeRemoveOverlayLayer(handle, index);
    }
  }

  static nativeSetOverlayNoPick(handle: number, index: number, noPick: boolean): void {
    if (handle !== 0) {
      gc.nativeSetOverlayNoPick(handle, index, noPick);
    }
  }

  static nativeClearOverlayLayers(handle: number): void {
    if (handle !== 0) {
      gc.nativeClearOverlayLayers(handle);
    }
  }

  // ── 拾取 / 反算 / 要素几何 ──

  /** 命中返回 [layerIndex, fid]；未命中 null */
  static nativePickVector(handle: number, sxPx: number, syPx: number): number[] | null {
    if (handle === 0) {
      return null;
    }
    return toIntArray(gc.nativePickVector(handle, sxPx, syPx));
  }

  /** 注册单击拾取回调（事件源 native 手势识别，坐标 vp）；传 null 反注册 */
  static nativeSetTapCallback(handle: number, callback: ((x: number, y: number) => void) | null): void {
    if (handle !== 0) {
      gc.nativeSetTapCallback(handle, callback);
    }
  }

  /** 注册长按拾取回调（事件源 native 手势识别，坐标 vp）；传 null 反注册 */
  static nativeSetLongPressCallback(handle: number, callback: ((x: number, y: number) => void) | null): void {
    if (handle !== 0) {
      gc.nativeSetLongPressCallback(handle, callback);
    }
  }

  /** 命中返回 [lon, lat]；视口未就绪 null */
  static nativeScreenToGeo(handle: number, sxPx: number, syPx: number): number[] | null {
    if (handle === 0) {
      return null;
    }
    return toIntArray(gc.nativeScreenToGeo(handle, sxPx, syPx));
  }

  /** 命中返回 [[type], ringCounts, ringsPerFeature, lonlat]（普通数组）；未命中 null */
  static nativeFeatureGeometry(handle: number, layerIndex: number, fid: number): number[][] | null {
    if (handle === 0) {
      return null;
    }
    const res: Float64Array[] | null = gc.nativeFeatureGeometry(handle, layerIndex, fid);
    if (res == null || res.length < 4) {
      return null;
    }
    const out: number[][] = [];
    for (let i = 0; i < 4; i++) {
      out.push(Array.from(res[i]));
    }
    return out;
  }

  // ── 显示 / 标记 / 字体 ──

  static nativeSetDisplayDensity(handle: number, density: number): void {
    if (handle !== 0) {
      gc.nativeSetDisplayDensity(handle, density);
    }
  }

  // @Jin P1（实验性/可回退）：3D 低空操作限制参数化，默认 38.2m/150m，不调用即旧行为。
  static nativeSetMinCameraAltitude(handle: number, meters: number): void {
    if (handle !== 0) {
      gc.nativeSetMinCameraAltitude(handle, meters);
    }
  }

  static nativeSetTerrainClearance(handle: number, meters: number): void {
    if (handle !== 0) {
      gc.nativeSetTerrainClearance(handle, meters);
    }
  }

  // @Jin P2（实验性/可回退）：射线投影平移总开关，false 回退线性近似。
  static nativeSetRaycastPanEnabled(handle: number, enabled: boolean): void {
    if (handle !== 0) {
      gc.nativeSetRaycastPanEnabled(handle, enabled);
    }
  }

  static nativeSetLocationMarker(handle: number, lonDeg: number, latDeg: number,
    visible: boolean, headingDeg: number): void {
    if (handle !== 0) {
      gc.nativeSetLocationMarker(handle, lonDeg, latDeg, visible, headingDeg);
    }
  }

  static nativeSetLocationMarkerIcon(handle: number, iconArgb: number[], iconW: number, iconH: number): void {
    if (handle !== 0) {
      gc.nativeSetLocationMarkerIcon(handle, toInt32Array(iconArgb), iconW, iconH);
    }
  }

  static nativeSetFontPath(handle: number, path: string): void {
    if (handle !== 0) {
      gc.nativeSetFontPath(handle, path);
    }
  }

  /** 设置 HTTPS 校验用 CA 证书包绝对路径（全局）；一般经 initCaBundle 自动传入 */
  static nativeSetCaBundle(path: string): void {
    if (!NativeLib.ensureLoaded()) {
      return;
    }
    gc.nativeSetCaBundle(path);
  }

  /**
   * 初始化 HTTPS CA 证书包：把本 HAR rawfile 的 ca/cacert.pem 拷到沙箱 filesDir 并交给引擎 HttpClient。
   * OHOS 无 Android 系统 CA 目录（/system/etc/security/cacerts），未配置时瓦片 HTTPS 会逐块
   * “校验失败→降级不校验重试”，多一次 TLS 握手、时延翻倍（表现为缩放/旋转后瓦片迟迟不补齐）；
   * 配置后首握手即校验通过。幂等：目标已存在则跳过拷贝。失败仅记日志不抛出——引擎仍会走既有
   * 降级不校验路径，功能不受影响（对齐 Android 首握手即通过的效果）。宿主启动时调一次即可。
   */
  static initCaBundle(context: common.UIAbilityContext): void {
    if (!NativeLib.ensureLoaded()) {
      return;
    }
    try {
      const dest: string = `${context.filesDir}/cacert.pem`;
      if (!fs.accessSync(dest)) {
        const content: Uint8Array = context.resourceManager.getRawFileContentSync('ca/cacert.pem');
        const file = fs.openSync(dest, fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY);
        fs.writeSync(file.fd, content.buffer);
        fs.closeSync(file);
      }
      NativeLib.nativeSetCaBundle(dest);
    } catch (e) {
      console.error(`${TAG}: Failed to init CA bundle: ${e}`);
    }
  }

  // ── 三维地形（feature/terrain-pre）──

  /** @Jin 把 layer.json 交给 C++ 核心解析并返回元数据句柄；解析失败返回 0。 */
  static nativeCesiumTerrainCreate(jsonText: string, fallbackMaxZoom: number): number {
    if (!NativeLib.ensureLoaded()) {
      return 0;
    }
    return gc.nativeCesiumTerrainCreate(jsonText, fallbackMaxZoom);
  }

  /** @Jin 释放 C++ 地形元数据句柄；重复传入 0 不执行 native 调用。 */
  static nativeCesiumTerrainDestroy(handle: number): void {
    if (handle !== 0) {
      gc.nativeCesiumTerrainDestroy(handle);
    }
  }

  /** @Jin 读取 C++ 解析后的有效 maxzoom。 */
  static nativeCesiumTerrainMaxZoom(handle: number): number {
    return handle === 0 ? -1 : gc.nativeCesiumTerrainMaxZoom(handle);
  }

  /** @Jin 读取 C++ 解析后的瓦片 URL 模板。 */
  static nativeCesiumTerrainTileTemplate(handle: number): string {
    return handle === 0 ? '' : gc.nativeCesiumTerrainTileTemplate(handle);
  }

  /** @Jin 获取一个引擎瓦片相交的全部服务 DEM，摊平三元组转回 number[]。 */
  static nativeCesiumTerrainEngineToServiceTiles(handle: number, z: number, x: number, y: number): number[] {
    if (handle === 0) {
      return [];
    }
    const result: Float64Array | null = gc.nativeCesiumTerrainEngineToServiceTiles(handle, z, x, y);
    return result === null ? [] : Array.from(result);
  }

  /** @Jin 获取 C++ 计算的服务瓦片经纬度四至；native 不可用时返回 null。 */
  static nativeCesiumTerrainTileBounds(z: number, x: number, y: number): number[] | null {
    if (!NativeLib.ensureLoaded()) {
      return null;
    }
    const result: Float64Array = gc.nativeCesiumTerrainTileBounds(z, x, y);
    return result.length >= 4 ? Array.from(result) : null;
  }

  /** @Jin 判断服务瓦片是否在 C++ 解析的 available 范围内。 */
  static nativeCesiumTerrainIsAvailable(handle: number, z: number, x: number, y: number): boolean {
    return handle !== 0 && gc.nativeCesiumTerrainIsAvailable(handle, z, x, y);
  }

  /**
   * 注入一块 Cesium quantized-mesh v1.0 地形瓦片。
   *
   * @param z/x/y   【本引擎瓦片网格】编号 —— 渲染时按 tileKey(z,x,y) 查地形缓存，必须与底图
   *                瓦片编号一致，否则查不到（表现为该块仍是平的）。
   * @param bytes   下载的 .terrain 原始字节；传空数组 = 删除该块。
   * @param bbox    [lonMin, latMin, lonMax, latMax] 该块数据真实覆盖的经纬度四至（度）。
   *                标准 quantized-mesh header 不含 bbox，必须由调用方按地形服务的分块方案算出；
   *                当服务网格与引擎网格不同（如 Cesium 地理网格 vs 引擎墨卡托网格）时，
   *                z/x/y 用引擎编号、四至用服务编号算出的真实范围即可正确采样。
   *
   * 线程：可任意线程调用（native 侧只入队，GL 线程下一帧帧首落到地形缓存）。
   * 仅 3D 球体模式消费地形；2D 平面网格不做高度采样。
   */
  static nativeSetTerrainTile(handle: number, z: number, x: number, y: number, bytes: Uint8Array,
    bbox: number[]): void {
    if (handle === 0 || bbox.length < 4) {
      return;
    }
    gc.nativeSetTerrainTile(handle, z, x, y, bytes, bbox[0], bbox[1], bbox[2], bbox[3]);
  }

  /** 清空全部地形缓存（换地形源 / 关闭地形时调用） */
  static nativeClearTerrain(handle: number): void {
    if (handle === 0) {
      return;
    }
    gc.nativeClearTerrain(handle);
  }
  /**
   * @Jin 配置 C++ CesiumTerrainProvider：下载、磁盘缓存、去重、重试与视口调度全部在 native 完成。
   * @Jin headers 只负责数据源策略透传，空对象时 native 使用通用默认请求行为。
   */
  static nativeConfigureTerrainProvider(handle: number, baseUrl: string, cacheDir: string,
    maxZoom: number, concurrency: number, tileRadius: number,
    headers: Record<string, string>): boolean {
    if (handle === 0) {
      return false;
    }
    return gc.nativeConfigureTerrainProvider(handle, baseUrl, cacheDir, maxZoom, concurrency,
      tileRadius, JSON.stringify(headers));
  }

  /** @Jin 开/关 C++ 地形 Provider；关闭时 native 同时清空 DEM。 */
  static nativeSetTerrainProviderEnabled(handle: number, enabled: boolean): boolean {
    return handle !== 0 && gc.nativeSetTerrainProviderEnabled(handle, enabled);
  }

  /** @Jin 请求 C++ Provider 按当前相机视口刷新。 */
  static nativeRefreshTerrainProvider(handle: number): void {
    if (handle !== 0) {
      gc.nativeRefreshTerrainProvider(handle);
    }
  }

  /** @Jin 开关 C++ 地形自动跟随；默认关闭，由宿主按产品体验显式启用。 */
  static nativeSetTerrainProviderAutoFollow(handle: number, enabled: boolean): void {
    if (handle !== 0) {
      gc.nativeSetTerrainProviderAutoFollow(handle, enabled);
    }
  }

  /** @Jin 预取 layer.json 到 C++ 内存与磁盘缓存。 */
  static nativePrefetchTerrainProviderMetadata(handle: number): void {
    if (handle !== 0) {
      gc.nativePrefetchTerrainProviderMetadata(handle);
    }
  }

  /** @Jin 读取 Provider 诊断 JSON。 */
  static nativeTerrainProviderStatus(handle: number): string {
    return handle === 0 ? '{}' : gc.nativeTerrainProviderStatus(handle);
  }

  /** @Jin 注册统一地形事件回调；callback=null 反注册。 */
  static nativeSetTerrainProviderEventCallback(handle: number,
    callback: ((payload: string) => void) | null): void {
    if (handle !== 0) {
      gc.nativeSetTerrainProviderEventCallback(handle, callback);
    }
  }

  // @Jin 3D Tiles/b3dm 倾斜摄影实验入口（feature/3dtiles-b3dm）：成功返回图层 id，失败 -1。
  static nativeAddTileset3D(handle: number, url: string): number {
    return handle !== 0 ? gc.nativeAddTileset3D(handle, url) : -1;
  }

  // @Jin layer-init-options（实验/可回退）：建层即传 heightOffset，首帧带偏移；options.heightOffset 缺省按 0。
  static nativeAddTileset3DWithOptions(handle: number, url: string,
    options: Tileset3DInitOptions): number {
    return handle !== 0 ? gc.nativeAddTileset3DWithOptions(handle, url, options) : -1;
  }

  /** @Jin 切换 3D Tiles 图层显隐；layerId 为 nativeAddTileset3D 返回值。 */
  static nativeSetTileset3DVisible(handle: number, layerId: number, visible: boolean): void {
    if (handle !== 0) {
      gc.nativeSetTileset3DVisible(handle, layerId, visible);
    }
  }

  // @Jin 实验性：3D Tiles 图层垂直高度偏移（米，正上负下，0 为基准），用于倾斜模型与地形高程基准校准。
  static nativeSetTileset3DHeightOffset(handle: number, layerId: number, meters: number): void {
    if (handle !== 0) {
      gc.nativeSetTileset3DHeightOffset(handle, layerId, meters);
    }
  }

  // ── PROJ / GDAL 桥（bridge 导出的直通包装，门面见 NativeSrs/NativeLayerInfo/NativeVector）──

  static nativeGetProjVersion(): number {
    return gc.nativeGetProjVersion();
  }

  static nativeInitProjDataPath(path: string): void {
    gc.nativeInitProjDataPath(path);
  }

  /** 命中返回 [x, y]（目标坐标系）；转换不可用 null */
  static nativeConvert(x: number, y: number, srcCrs: string, tgtCrs: string): number[] | null {
    return toIntArray(gc.nativeConvert(x, y, srcCrs, tgtCrs));
  }
}

