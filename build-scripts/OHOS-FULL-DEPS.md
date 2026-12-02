# HarmonyOS NEXT 全量依赖产物位置（2026-12-02）

> @Jin 本文档记录 OHOS NEXT arm64-v8a 全量静态依赖的编译结果、校验证据与两端落位路径。
> 生成的 `.a`、三方头文件与 `proj.db` 均属构建产物；原始解包目录继续不入版本库，
> 2026-12-02 已压缩归档到 `third_party/ohos-full/arm64-v8a/2026-12-02/` 并提交 Git。

## 1. 结论

- 编译机：麒麟 V10（`10.61.120.62`，x86_64，8 核 / 14GB）。
- 工具链：Linux 版 OpenHarmony Native SDK `6.1.0.47`（`apiVersion=23`，Release），
  目标三元组 `aarch64-linux-ohos`，ABI `arm64-v8a`，C++ 运行时为 libc++ 静态版（`std::__1`）。
- 结果：GDAL/PROJ/libkml 等全部依赖静态编译成功，服务器日志结尾为
  `======== 全部 ABI 构建并落位完成（target=ohos）：/root/ohos-jni-build/out/ohos ========`
- 产物已全量回拷本机；2026-12-02 已通过 `-p buildMode=full` 完成 full HAR 构建与符号验证，
  同时保留 lite HAR。双产物位置见第 6 节。

## 2. 本机落位（CMake 直接引用）

工程 `build-profile.json5` 中：

```
GLOBECORE_THIRD_PARTY_DIR=E:/WorkBuddy/qt_ohos_map_sdk/build/ohos-deps/export
```

CMake 会按 `${GLOBECORE_THIRD_PARTY_DIR}/${OHOS_ARCH}` 查找，且兼容
`<abi>/lib/*.a` 与 `<abi>/*.a` 两种布局；本次使用 `<abi>/lib/*.a`。

| 路径 | 内容 | 大小 |
|---|---|---|
| `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a\lib` | 全部静态库 `.a` | 55.4 MB |
| `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a\include` | 原始安装头（含 boost 头） | 130.6 MB |
| `E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a\share\proj` | `proj.db` / `proj.ini` 等 | 7.9 MB |
| `E:\WorkBuddy\qt_ohos_map_sdk\.workbuddy\tmp\ohos-full-arm64.tar.gz` | 上述 lib/include/share 的打包备份 | 30.5 MB |
| `E:\WorkBuddy\qt_ohos_map_sdk\.workbuddy\tmp\repo-headers.tar.gz` | 工程头与 proj 数据的打包备份 | 2.4 MB |

### 2.1 Git 归档

两个压缩包已复制到仓库归档目录并提交到
`origin/chore/archive-ohos-full-deps`（提交 `fbce203`）：

| 仓库路径 | 字节数 | SHA256 |
|---|---:|---|
| `third_party/ohos-full/arm64-v8a/2026-12-02/ohos-full-arm64.tar.gz` | 30,453,555 | `D1A2E6412B4B558CC9AC38D79D8B6F23F71F838A49FE56C31A1DE2B4CD51D22F` |
| `third_party/ohos-full/arm64-v8a/2026-12-02/repo-headers.tar.gz` | 2,453,840 | `279357A79FBAC0440D44924BC78A0C45B2EE0AAB6274EE7E73FD6D6872375CAD` |

恢复步骤与文件内容见 `third_party/ohos-full/README.md`。远端公共 fork 拒绝上传新的 Git LFS
对象，因此采用普通 Git 二进制提交；原始解包的 `*.a`、三方头与 `proj` 数据仍由 `.gitignore` 排除。

### 2.2 静态库清单

| 库文件 | 字节数 | 来源 |
|---|---:|---|
| `libgdal.a` | 25,321,562 | GDAL 3.7.0 |
| `libproj.a` | 10,414,268 | PROJ 9.0.0 |
| `libsqlite3.a` | 1,930,750 | sqlite-autoconf 3.37.2 |
| `libkmlbase.a` | 354,794 | libkml 1.3.0 |
| `libkmldom.a` | 2,940,670 | libkml 1.3.0 |
| `libkmlengine.a` | 823,212 | libkml 1.3.0 |
| `libkmlxsd.a` | 235,802 | libkml 1.3.0 |
| `libkmlconvenience.a` | 364,492 | libkml 1.3.0 |
| `libkmlregionator.a` | 130,004 | libkml 1.3.0 |
| `libcurl.a` | 6,678,654 | curl 8.4.0（已合并 OpenSSL 目标） |
| `libssl.a` | 1,133,974 | OpenSSL 1.1.1w |
| `libcrypto.a` | 5,392,644 | OpenSSL 1.1.1w |
| `libexpat.a` | 299,712 | expat 2.4.8 |
| `liburiparser.a` | 173,902 | uriparser 0.9.8 |
| `libminizip.a` | 57,008 | zlib contrib minizip |
| `libz.a` | 113,086 | zlib（最终为 libkml 外部工程安装的 1.2.8） |

> 目录中另有旧的 `libmbedtls.a` / `libmbedx509.a` / `libmbedcrypto.a`，属上一版 LITE 产物；
> 本次 `libcurl.a` 走 OpenSSL 后端（mbedtls 未定义符号为 0），这三个库不参与全量链接，保留无副作用。

### 2.3 工程二次落位（源码编译直接包含）

| 路径 | 内容 | 大小 |
|---|---|---|
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\gdal` | GDAL 头（68 个，`gdal_priv.h` / `ogrsf_frmts.h` 等） | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\proj` | PROJ 头（`proj.h` / `proj_experimental.h` 等） | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\sqlite` | `sqlite3.h` / `sqlite3ext.h` | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\curl` | `curl/curl.h` 等 | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\openssl` | OpenSSL 头 | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore\src\main\cpp\include\zlib.h` / `zconf.h` | zlib 头 | 计入下项 |
| `E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore-harmonyos\library\src\main\resources\rawfile\proj` | `proj.db` / `proj.ini` / 基准数据 | 7.9 MB |

`globecore/src/main/cpp/include` 合计约 5.2 MB，由 `build-all.sh` 的 `install_headers`
按 `#include "gdal/..."`、`"proj/..."`、`"sqlite/..."` 约定生成；与原始安装头（2.1 的
`export/.../include`）内容一致，只是目录层级不同。

## 3. 服务器保留位置

| 路径 | 内容 | 大小 |
|---|---|---|
| `/root/ohos-sdk/sdk/native` | Linux 版 OHOS Native SDK（6.1.0.47 / API 23） | 2.7 GB |
| `/root/ohos-sdk/ohos-sdk-6.1.1.tar.gz` | SDK 原始压缩包 | 3.1 GB |
| `/root/ohos-jni-build` | 构建工作区总目录 | 1.1 GB |
| `/root/ohos-jni-build/export/third_party-ohos-arm64-v8a` | 与 2.1 相同的 `lib/include/share` | 233 MB |
| `/root/ohos-jni-build/out/ohos/arm64-v8a` | 14 个核心 `.a` 的平铺副本 | 48 MB |
| `/root/ohos-jni-build/third-party` | 解压后的三方源码与各库构建目录 | 590 MB |
| `/root/ohos-jni-build/pkg-cache` | 源码包缓存（供离线重建） | 200 MB |
| `/root/ohos-jni-build/build.log` | 本次完整构建日志 | — |
| `/root/ohos-jni-build/ohos-full-arm64.tar.gz` | 回拷用产物包 | 30.5 MB |
| `/root/ohos-jni-build/repo-headers.tar.gz` | 回拷用工程头/数据包 | 2.4 MB |
| `/root/ohos-jni-build/run.sh` | 一键重建脚本 | — |

服务器可随时关机；需要重建时执行：

```bash
cd /root/ohos-jni-build
./run.sh
```

`run.sh` 已导出 `TARGET=ohos`、`MAIN_DIR`、`PKG_CACHE`、
`OHOS_NDK_ROOT=/root/ohos-sdk/sdk/native`、`JNI_LIBS_DIR=/root/ohos-jni-build/out/ohos`。
若重新上传仓库脚本，需先 `sed -i 's/\r$//' build-scripts/*.sh`（仓库为 CRLF）。

## 4. 版本矩阵

| 组件 | 版本 | 说明 |
|---|---|---|
| OHOS Native SDK | 6.1.0.47 / API 23 | Linux x64 主机工具链 |
| 目标 | `aarch64-linux-ohos` / `arm64-v8a` | 静态库，libc++ static |
| GDAL | 3.7.0 | `GDAL_USE_LIBKML=ON`、`OGR_ENABLE_DRIVER_LIBKML=ON` |
| PROJ | 9.0.0 | 强制 `BUILD_SHARED_LIBS=OFF`，`HAVE_PTHREAD_MUTEX_RECURSIVE=1` |
| libkml | 1.3.0 | base/dom/engine/xsd/convenience/regionator 六个库 |
| curl | 8.4.0 | OpenSSL 后端，ssl/crypto 已合并进 `libcurl.a` |
| OpenSSL | 1.1.1w | 静态，无 shared |
| sqlite | 3.37.2 | autoconf 源码 |
| expat | 2.4.8 | 关闭文档/示例/测试，避免交叉编译 manpage |
| uriparser | 0.9.8 | 关闭 tests/docs |
| zlib | 1.2.13 → 1.2.8 | libkml 外部工程安装覆盖为 1.2.8，仍为 AArch64 |
| Boost | 1.73 头文件 | 麒麟 `boost-devel`，libkml 仅需头（`intrusive_ptr`/`scoped_ptr`） |

## 5. 校验记录

1. **架构**：逐个抽取 `.a` 首成员执行 `llvm-readelf`，全部为
   `ELF64` + `Machine: AArch64` + `Type: REL`。
2. **符号**：
   - `libgdal.a`：`GDALOpen`、`GDALOpenEx`、`GDALAllRegister`、`OGRRegisterAll`、
     `GDALGetDriverCount` 均为 `T`；`RegisterOGRLIBKML` 为 `T`（真实驱动，非桩）。
   - `libgdal.a` 存在 5 条 `_ZN9kmlengine...` 未定义引用，证明确实链接 libkml。
   - `libproj.a`：`proj_create` / `proj_context_create` / `proj_create_crs_to_crs` 为 `T`。
   - `libkmlengine.a`：270 个 `kmlengine` 已定义符号。
   - `libcurl.a`：`SSL_connect`、`TLS_client_method` 有定义；`mbedtls_*` 未定义引用为 0。
3. **链接冒烟**：用本机 API 24 的 OHOS clang，对全部 14 个核心库执行
   `-shared -Wl,--no-undefined` 链接，两种顺序均成功：
   - `--start-group/--end-group` 包围全部库；
   - 按应用 `CMakeLists.txt` 的现有顺序（curl → mbedtls → gdal → proj → sqlite → kml* → ...）。
   产物 `E:\WorkBuddy\qt_ohos_map_sdk\.workbuddy\tmp\linkprobe\probe.so` 为
   22,841,096 字节的 `ELF64 AArch64 DYN`。

## 6. 与 full HAR 的关系

- 这些库正是 `GLOBECORE_LITE=OFF` 所需的全量依赖；LITE 构建仍可继续使用同一目录
  （CMake 在 LITE 下只定义 curl/sqlite/minizip/expat/z 目标，多余库不参与链接）。
- 当前 `globecore-harmonyos/build-profile.json5` 已声明 `lite`/`full` 构建模式，
  `library/build-profile.json5` 通过 `buildOptionSet` + `buildModeBinder` 切换
  `-DGLOBECORE_LITE=ON/OFF`，无需再手工改参数。
- 已验证产物（2026-12-02）：
  - `globecore-0.1.5-dev-lite.har`：5,377,278 字节；GDAL/OGR/PROJ 动态符号为 0，
    未 strip 产物含 `readLiteGeoJsonFile`。
  - `globecore-0.1.5-dev-full.har`：10,589,054 字节；`llvm-nm -D` 含
    `GDALOpen`、`GDALAllRegister`、`RegisterOGRLIBKML`、`OGRRegisterAll`，
    `llvm-strings` 含 `proj_create`。
  - 两份 HAR 内 `libglobecore.so` 均为 ELF64 / AArch64。
- 产物目录：`vendor/GlobeCore/globecore-harmonyos/library/build/default/outputs/default/`；
  另归档到 `E:/WorkBuddy/qt_ohos_map_sdk/build/ohos-har/`。
- 构建命令：

```bat
cd E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore\globecore-harmonyos
set DEVECO_SDK_HOME=C:\Program Files\Huawei\DevEco Studio\sdk
"C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat" clean --no-daemon
"C:\Program Files\Huawei\DevEco Studio\tools\hvigor\bin\hvigorw.bat" --mode module -p module=globecore@default -p product=default -p buildMode=full createVersionedHar --no-daemon
```

- **注意**：lite/full 切换前必须 `hvigorw clean`。hvigor 的 CMake 缓存按 buildMode 分开，
  但最终 `libglobecore.so` 共用同一输出目录，旧产物时间戳可能导致 Ninja 跳过重新链接。
- 按仓库约定，分发目录/zip 命名必须带 `-full` 后缀
  （`globecore-harmony-next-<version>-full`），并附 `README-integration.md` 声明构建形态。

## 7. 已知差异与注意

- 服务器 SDK 为 API 23，本机 DevEco 为 API 24；两者同为 OHOS musl ABI，
  且已用本机 API 24 工具链完成 `--no-undefined` 链接验证，静态库可直接复用。
- `libssl.a` / `libcrypto.a` 虽在目录中，但 `libcurl.a` 已通过 `-r --whole-archive`
  合并 OpenSSL 目标；应用 CMake 未定义这两个 target，不会重复链接。
- `export/.../include/boost`（123.6 MB）来自麒麟系统 `boost-devel`，仅用于
  未来重建 libkml；应用代码不引用 Boost。
- 本次为跑通 Linux 构建，服务器脚本副本做了三处修正（仓库内脚本尚未改动）：
  1. `build-expat.sh` 增加 `-DEXPAT_BUILD_DOCS=OFF -DEXPAT_BUILD_EXAMPLES=OFF
     -DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_TOOLS=OFF`；
  2. `build-all.sh` 的 `ABIS` 改为仅 `(arm64-v8a)`，并在 GDAL 参数补充
     `-DLIBKML_MINIZIP_LIBRARY`、`-DLIBKML_URIPARSER_LIBRARY`；
  3. 所有 `.sh` 由 CRLF 转为 LF。
