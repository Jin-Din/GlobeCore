import { harTasks } from '@ohos/hvigor-ohos-plugin';
// @Jin 从 hvigor 公共 API 读取命令行 buildMode（-p buildMode=lite|full）。
import { hvigor } from '@ohos/hvigor';
import * as fs from 'fs';
import * as path from 'path';

/**
 * @Jin 解析本次构建形态：
 *   1) 优先 hvigor.getParameter().getExtParam('buildMode')（-p buildMode=... 落在此处）；
 *   2) 兼容旧的 hvigor.getExtraConfig()；
 *   3) 最后从 process.argv 兜底；
 *   4) 缺省按 lite（与历史默认一致）。
 */
function resolveBuildMode(): string {
  let mode = '';
  try {
    const parameter = hvigor.getParameter();
    mode = String(parameter.getExtParam('buildMode') || parameter.getProperty('buildMode') || '');
  } catch (e) {
    // 旧版 hvigor 无该 API 时继续走回退
  }
  if (!mode) {
    try {
      mode = String(hvigor.getExtraConfig().get('buildMode') || '');
    } catch (e) {
      // ignore
    }
  }
  if (!mode) {
    const argv = process.argv.join(' ');
    const matched = argv.match(/buildMode(?:=|\s+)(lite|full|debug|release)/i);
    if (matched) {
      mode = matched[1];
    }
  }
  mode = mode.toLowerCase();
  return mode === 'full' ? 'full' : 'lite';
}

/**
 * @Jin 自定义 buildMode 下若输出目录发生变化，递归查找 assembleHar 产物。
 */
function findBuiltHar(dir: string, name: string): string | undefined {
  if (!fs.existsSync(dir)) {
    return undefined;
  }
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const fullPath = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      const found = findBuiltHar(fullPath, name);
      if (found) {
        return found;
      }
    } else if (entry.name === name) {
      return fullPath;
    }
  }
  return undefined;
}

/**
 * 版本化 HAR 产出插件：在 assembleHar 完成打包（产出 globecore.har）之后，
 * 额外复制一份带版本号的文件名 globecore-<version>.har，
 * 版本号取自本模块 oh-package.json5。对齐 Android 侧 copyVersionedReleaseAar 约定。
 *
 * 触发方式（依赖 assembleHar，会先自动完成打包再执行本任务）：
 *   hvigorw --mode module -p module=globecore@default -p product=default -p buildMode=lite createVersionedHar --no-daemon
 *   hvigorw --mode module -p module=globecore@default -p product=default -p buildMode=full createVersionedHar --no-daemon
 */
function createVersionedHarPlugin(): any {
  return {
    pluginId: 'createVersionedHar',
    apply(node: any): void {
      node.registerTask({
        name: 'createVersionedHar',
        dependencies: ['assembleHar'],
        run: (taskContext: any): void => {
          const moduleDir: string =
            taskContext && taskContext.modulePath
              ? String(taskContext.modulePath)
              : String(node.getNodeDir());
          const moduleName: string =
            taskContext && taskContext.moduleName
              ? String(taskContext.moduleName)
              : String(node.getNodeName());
          // @Jin 输出目录按 target 定位（build/default/outputs/default），与 buildMode 无关；
          // 若后续 hvigor 版本改为 buildMode 参与路径，下面的递归查找会自动兜底。
          let outDir = path.join(moduleDir, 'build', 'default', 'outputs', 'default');
          const pkgRaw = fs.readFileSync(path.join(moduleDir, 'oh-package.json5'), 'utf-8');
          const version = (pkgRaw.match(/"version"\s*:\s*"([^"]+)"/) || [])[1] || 'unknown';
          // hvigor 产出的默认 .har 以模块名命名（globecore.har），非 ohpm 包名
          let srcHar = path.join(outDir, `${moduleName}.har`);
          if (!fs.existsSync(srcHar)) {
            const found = findBuiltHar(path.join(moduleDir, 'build'), `${moduleName}.har`);
            if (!found) {
              console.warn(`[createVersionedHar] 未找到打包产物：${srcHar}`);
              return;
            }
            srcHar = found;
            outDir = path.dirname(found);
          }
          // @Jin 版本化 HAR 交付名固定为 globecore-<version>-<flavor>.har，
          // 不保留 ohpm 包名作用域，避免文件名受 @zys/globecore 包名影响。
          const artifactBase = 'globecore';
          // @Jin 打包约定（AGENTS.md 第 3 节）：分发包文件名必须带构建形态标记 -lite/-full。
          // build-profile 拆成 buildOptionSet 后全文首个 LITE 值已不可靠，改为按实际 buildMode 判定。
          const buildMode = resolveBuildMode();
          const buildFlavor = buildMode === 'full' ? 'full' : 'lite';
          console.log(`[createVersionedHar] 解析 buildMode=${buildMode}，构建形态=${buildFlavor}`);
          const dstHar = path.join(outDir, `${artifactBase}-${version}-${buildFlavor}.har`);
          fs.copyFileSync(srcHar, dstHar);
          console.log(`[createVersionedHar] 已生成版本化 HAR（${buildFlavor}）：${dstHar}`);
        },
      });
    },
  };
}

export default {
  system: harTasks,
  plugins: [createVersionedHarPlugin()],
};
