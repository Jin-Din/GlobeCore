# HarmonyOS NEXT full 依赖归档（@Jin）

> 归档日期：2026-12-02
> 来源：麒麟 V10 构建机 `10.61.120.62`
> 目标：OpenHarmony Native SDK 6.1.0.47 / API 23，`aarch64-linux-ohos` / `arm64-v8a`
> 用途：`GLOBECORE_LITE=OFF` 的全量 HAR 构建

本目录保存的是普通 Git 二进制压缩归档。两个包合计约 33 MB，已确认低于 Git 单文件限制；
归档只用于保存和恢复 full 构建依赖，不参与源码编译与日常 diff。

## 文件清单

| 文件 | 字节数 | SHA256 | 内容 |
|---|---:|---|---|
| `arm64-v8a/2026-12-02/ohos-full-arm64.tar.gz` | 30,453,555 | `D1A2E6412B4B558CC9AC38D79D8B6F23F71F838A49FE56C31A1DE2B4CD51D22F` | `lib/` 静态库、`include/` 三方头、`share/proj/` PROJ 数据 |
| `arm64-v8a/2026-12-02/repo-headers.tar.gz` | 2,453,840 | `279357A79FBAC0440D44924BC78A0C45B2EE0AAB6274EE7E73FD6D6872375CAD` | 工程二次落位头 `globecore/src/main/cpp/include/` 与 `rawfile/proj/` |

`ohos-full-arm64.tar.gz` 内含 16 个核心静态库：
`libgdal.a`、`libproj.a`、`libsqlite3.a`、libkml 六个库、`libcurl.a`、
`libssl.a`、`libcrypto.a`、`libexpat.a`、`liburiparser.a`、`libminizip.a`、`libz.a`。

## 恢复方式

在仓库根目录执行（PowerShell）：

```powershell
$export = 'E:\WorkBuddy\qt_ohos_map_sdk\build\ohos-deps\export\arm64-v8a'
New-Item -ItemType Directory -Force $export | Out-Null
tar -xzf third_party\ohos-full\arm64-v8a\2026-12-02\ohos-full-arm64.tar.gz -C $export
tar -xzf third_party\ohos-full\arm64-v8a\2026-12-02\repo-headers.tar.gz -C E:\WorkBuddy\qt_ohos_map_sdk\vendor\GlobeCore
```

恢复后 `build-profile.json5` 的
`GLOBECORE_THIRD_PARTY_DIR=E:/WorkBuddy/qt_ohos_map_sdk/build/ohos-deps/export`
即可直接用于 full 构建；工程头与 `rawfile/proj` 会回到仓库对应目录。

## 校验

```powershell
Get-FileHash -Algorithm SHA256 third_party\ohos-full\arm64-v8a\2026-12-02\ohos-full-arm64.tar.gz
Get-FileHash -Algorithm SHA256 third_party\ohos-full\arm64-v8a\2026-12-02\repo-headers.tar.gz
```

哈希应与上表一致。详细版本矩阵、符号核验与 full HAR 结果见
`build-scripts/OHOS-FULL-DEPS.md`。

## 说明

- 这些文件是构建产物，平时不进入源码编译路径；仅在首次搭建 full 构建环境或重建构建机时恢复。
- 归档保留 `include/boost` 以便将来重新编译 libkml；应用本身不直接引用 Boost。
- 不要直接在归档目录解压后提交解包结果，`.gitignore` 继续忽略 `*.a`、三方头与 `proj` 数据。
- 选择普通 Git 而非 LFS：远端是公共 fork，GitHub 拒绝向 fork 上传新的 LFS 对象。
