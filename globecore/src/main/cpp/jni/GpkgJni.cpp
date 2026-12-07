// @Jin Android JNI 薄封装：GeoPackage 图层清单和 QGIS 默认样式复用双平台 C++ 核心。
#include <jni.h>

#include <string>

#include "bridge/bridge_api.h"

namespace {

std::string toUtf8(JNIEnv *env, jstring value) {
    if (env == nullptr || value == nullptr) return {};
    const char *chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr) return {};
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

jstring toJavaString(JNIEnv *env, const std::string &value) {
    if (env == nullptr) return nullptr;
    return env->NewStringUTF(value.c_str());
}

} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_zys_globecore_NativeGpkg_listLayers(JNIEnv *env, jobject, jstring path) {
    const std::string pathUtf = toUtf8(env, path);
    if (pathUtf.empty()) return nullptr;
    const std::string result = gcbridge::gpkgListLayers(pathUtf);
    return result.empty() ? nullptr : toJavaString(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_zys_globecore_NativeGpkg_layerStyle(JNIEnv *env, jobject, jstring path, jstring layer) {
    const std::string pathUtf = toUtf8(env, path);
    const std::string layerUtf = toUtf8(env, layer);
    if (pathUtf.empty() || layerUtf.empty()) return nullptr;
    const std::string result = gcbridge::gpkgGetLayerStyle(pathUtf, layerUtf);
    return result.empty() ? nullptr : toJavaString(env, result);
}

// @Jin Stable CRUD facade: JNI only converts the operation and JSON argument envelope.
extern "C" JNIEXPORT jstring JNICALL
Java_com_zys_globecore_NativeGpkg_call(JNIEnv *env, jobject, jstring operation, jstring argsJson) {
    const std::string operationUtf = toUtf8(env, operation);
    const std::string argsUtf = toUtf8(env, argsJson);
    if (operationUtf.empty() || argsUtf.empty()) {
        return toJavaString(env,
                "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"参数不能为空\"}}");
    }
    return toJavaString(env, gcbridge::gpkgFacadeCall(operationUtf, argsUtf));
}
