// @Jin GeoPackage/OGR NAPI bridge. The diagnostic self-test is Demo-only;
// stable NativeGpkg CRUD calls go through nativeGpkgCall into the shared C++ facade.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <napi/native_api.h>

#include "bridge/bridge_api.h"
#include "napi_util.h"
#include "util/JsonParser.h"

namespace {

std::string jsonEscape(const std::string &value) {
    std::string out;
    for (unsigned char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

std::string quoted(const std::string &value) {
    return "\"" + jsonEscape(value) + "\"";
}

bool resultOk(const std::string &json) {
    const globecore::JsonValue root = globecore::parseJson(json);
    return root.isObject() && root.at("ok").isBool() && root.at("ok").boolVal;
}

int layerCount(const std::string &json) {
    const globecore::JsonValue root = globecore::parseJson(json);
    return root.isArray() ? static_cast<int>(root.arr.size()) : -1;
}

int featureCount(const std::string &json) {
    const globecore::JsonValue root = globecore::parseJson(json);
    if (!root.isObject() || !root.at("features").isArray()) return -1;
    return static_cast<int>(root.at("features").arr.size());
}

int insertedCount(const std::string &json) {
    const globecore::JsonValue root = globecore::parseJson(json);
    if (!root.isObject() || !root.at("inserted").isNumber()) return -1;
    return static_cast<int>(root.at("inserted").numVal);
}

bool hasLayer(const std::string &json, const std::string &layerName) {
    const globecore::JsonValue root = globecore::parseJson(json);
    if (!root.isArray()) return false;
    for (const globecore::JsonValue &layer : root.arr) {
        if (layer.at("name").isString() && layer.at("name").strVal == layerName) return true;
    }
    return false;
}

bool hasField(const std::string &json, const std::string &layerName,
              const std::string &fieldName) {
    const globecore::JsonValue root = globecore::parseJson(json);
    if (!root.isArray()) return false;
    for (const globecore::JsonValue &layer : root.arr) {
        if (!layer.at("name").isString() || layer.at("name").strVal != layerName) continue;
        const globecore::JsonValue &fields = layer.at("fields");
        if (!fields.isArray()) return false;
        for (const globecore::JsonValue &field : fields.arr) {
            if (field.at("name").isString() && field.at("name").strVal == fieldName) return true;
        }
    }
    return false;
}

bool featureMatches(const std::string &json, long long fid, const std::string &name,
                    bool checkCoords, double lon, double lat) {
    const globecore::JsonValue root = globecore::parseJson(json);
    if (!root.isObject()) return false;
    // @Jin getFeature 返回单个 Feature，readFeatures 返回 FeatureCollection；
    // 自测断言需同时支持两种形态，否则会把命中的 FID 误判为失败。
    std::vector<const globecore::JsonValue *> candidates;
    if (root.at("features").isArray()) {
        for (const globecore::JsonValue &feature : root.at("features").arr) {
            candidates.push_back(&feature);
        }
    } else if (root.at("geometry").isObject()) {
        candidates.push_back(&root);
    }
    for (const globecore::JsonValue *feature : candidates) {
        const globecore::JsonValue &id = feature->at("id");
        if (!id.isNumber() || static_cast<long long>(id.numVal) != fid) continue;
        if (!name.empty() && feature->at("properties").at("name").strVal != name) return false;
        if (checkCoords) {
            const globecore::JsonValue &coords = feature->at("geometry").at("coordinates");
            if (!coords.isArray() || coords.arr.size() < 2) return false;
            if (!coords.at(0).isNumber() || !coords.at(1).isNumber()) return false;
            if (std::fabs(coords.at(0).numVal - lon) > 1e-6 ||
                std::fabs(coords.at(1).numVal - lat) > 1e-6) return false;
        }
        return true;
    }
    return false;
}

long long fileSizeBytes(const std::string &path) {
    std::ifstream probe(path, std::ios::binary | std::ios::ate);
    if (!probe.good()) return -1;
    return static_cast<long long>(probe.tellg());
}

struct Check {
    std::string name;
    bool ok;
    std::string detail;
};

void addCheck(std::vector<Check> &checks, const std::string &name, bool ok,
              const std::string &detail = "") {
    checks.push_back({name, ok, detail});
}

std::string checksJson(const std::vector<Check> &checks) {
    std::string out = "[";
    for (size_t i = 0; i < checks.size(); ++i) {
        if (i) out += ',';
        out += "{\"name\":" + quoted(checks[i].name);
        out += ",\"ok\":";
        out += checks[i].ok ? "true" : "false";
        if (!checks[i].detail.empty()) {
            out += ",\"detail\":" + quoted(checks[i].detail);
        }
        out += '}';
    }
    out += ']';
    return out;
}

std::string stagesJson(const std::vector<std::pair<std::string, std::string>> &stages) {
    std::string out = "{";
    for (size_t i = 0; i < stages.size(); ++i) {
        if (i) out += ',';
        out += quoted(stages[i].first) + ":" + quoted(stages[i].second);
    }
    out += '}';
    return out;
}

napi_value NativeGpkgSelfTest(napi_env env, napi_callback_info info) {
    napi_value args[1];
    gcohos::NapiGetArgs(env, info, 1, args);
    const std::string path = gcohos::NapiGetString(env, args[0]);
    if (path.empty()) {
        return gcohos::NapiMakeString(
                env, "{\"ok\":false,\"error\":\"path 不能为空\"}");
    }

    const std::string layer = "places";
    const std::string fields =
            "[{\"name\":\"name\",\"type\":\"string\",\"width\":128},"
            "{\"name\":\"population\",\"type\":\"int\"}]";
    const std::string batch =
            "{\"type\":\"FeatureCollection\",\"features\":["
            "{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
            "\"coordinates\":[108.94,34.34]},"
            "\"properties\":{\"name\":\"西安\",\"population\":13000000}},"
            "{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
            "\"coordinates\":[107.78,33.96]},"
            "\"properties\":{\"name\":\"太白山\",\"population\":0}},"
            "{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\","
            "\"coordinates\":[109.62,32.58]},"
            "\"properties\":{\"name\":\"小岛\",\"population\":1,\"__fid\":101}}"
            "]}";
    const std::string update =
            "{\"type\":\"Feature\",\"properties\":{\"name\":\"小岛-更新\","
            "\"population\":2},\"geometry\":{\"type\":\"Point\","
            "\"coordinates\":[109.63,32.59]}}";
    const double nan = std::numeric_limits<double>::quiet_NaN();

    std::vector<std::pair<std::string, std::string>> stages;
    std::vector<Check> checks;
    auto stage = [&stages](const std::string &name, const std::string &value) {
        stages.push_back({name, value});
        return value;
    };

    const std::string create = stage("create", gcbridge::gpkgCreate(path, true));
    const std::string listEmpty = stage("listEmpty", gcbridge::gpkgListLayers(path));
    const std::string createLayer =
            stage("createLayer", gcbridge::gpkgCreateLayer(path, layer, "point", 4326, fields));
    const std::string listCreated = stage("listCreated", gcbridge::gpkgListLayers(path));
    const std::string insert =
            stage("insert", gcbridge::gpkgInsertFeatures(path, layer, batch));
    const std::string readInitial =
            stage("readInitial", gcbridge::gpkgReadFeatures(path, layer, nan, nan, nan, nan, 0, 0));
    const std::string readBbox =
            stage("readBbox", gcbridge::gpkgReadFeatures(path, layer, 108.50, 34.00, 109.20, 34.70, 0, 0));
    const std::string get101 =
            stage("get101", gcbridge::gpkgGetFeature(path, layer, 101));
    const std::string update101 =
            stage("update101", gcbridge::gpkgUpdateFeature(path, layer, 101, update));
    const std::string readUpdated =
            stage("readUpdated", gcbridge::gpkgReadFeatures(path, layer, nan, nan, nan, nan, 0, 0));
    const std::string delete101 =
            stage("delete101", gcbridge::gpkgDeleteFeature(path, layer, 101));
    const std::string readAfterDelete =
            stage("readAfterDelete", gcbridge::gpkgReadFeatures(path, layer, nan, nan, nan, nan, 0, 0));
    const std::string createField =
            stage("createField", gcbridge::gpkgCreateField(path, layer, "note", "string", 64));
    const std::string listAfterField =
            stage("listAfterField", gcbridge::gpkgListLayers(path));
    const std::string deleteField =
            stage("deleteField", gcbridge::gpkgDeleteField(path, layer, "note"));
    const std::string listAfterFieldDelete =
            stage("listAfterFieldDelete", gcbridge::gpkgListLayers(path));
    const std::string createTemp =
            stage("createTemp", gcbridge::gpkgCreateLayer(path, "temp_attr", "none", 0, "[]"));
    const std::string listWithTemp =
            stage("listWithTemp", gcbridge::gpkgListLayers(path));
    const std::string deleteTemp =
            stage("deleteTemp", gcbridge::gpkgDeleteLayer(path, "temp_attr"));
    const std::string listFinal =
            stage("listFinal", gcbridge::gpkgListLayers(path));
    const std::string readFinal =
            stage("readFinal", gcbridge::gpkgReadFeatures(path, layer, nan, nan, nan, nan, 0, 0));

    addCheck(checks, "create", resultOk(create), create);
    addCheck(checks, "listEmpty", layerCount(listEmpty) == 0,
             "layers=" + std::to_string(layerCount(listEmpty)));
    addCheck(checks, "createLayer", resultOk(createLayer), createLayer);
    addCheck(checks, "listCreatedHasPlaces", hasLayer(listCreated, layer), listCreated);
    addCheck(checks, "insertBatch", resultOk(insert) && insertedCount(insert) == 3,
             "inserted=" + std::to_string(insertedCount(insert)));
    addCheck(checks, "readInitialCount3", featureCount(readInitial) == 3,
             "features=" + std::to_string(featureCount(readInitial)));
    addCheck(checks, "readBboxCount1", featureCount(readBbox) == 1,
             "features=" + std::to_string(featureCount(readBbox)));
    addCheck(checks, "getFid101", featureMatches(get101, 101, "小岛", false, 0.0, 0.0), get101);
    addCheck(checks, "updateFid101", resultOk(update101), update101);
    addCheck(checks, "readUpdatedFid101",
             featureCount(readUpdated) == 3 &&
             featureMatches(readUpdated, 101, "小岛-更新", true, 109.63, 32.59),
             "features=" + std::to_string(featureCount(readUpdated)));
    addCheck(checks, "deleteFid101", resultOk(delete101), delete101);
    addCheck(checks, "readAfterDeleteCount2", featureCount(readAfterDelete) == 2,
             "features=" + std::to_string(featureCount(readAfterDelete)));
    addCheck(checks, "fid101Deleted",
             !featureMatches(readAfterDelete, 101, "", false, 0.0, 0.0), "fid=101");
    addCheck(checks, "createField", resultOk(createField), createField);
    addCheck(checks, "listAfterFieldHasNote", hasField(listAfterField, layer, "note"), listAfterField);
    addCheck(checks, "deleteField", resultOk(deleteField), deleteField);
    addCheck(checks, "noteRemoved", !hasField(listAfterFieldDelete, layer, "note"),
             listAfterFieldDelete);
    addCheck(checks, "createTemp", resultOk(createTemp), createTemp);
    addCheck(checks, "listWithTemp", hasLayer(listWithTemp, "temp_attr"), listWithTemp);
    addCheck(checks, "deleteTemp", resultOk(deleteTemp), deleteTemp);
    addCheck(checks, "finalLayerPlaces", hasLayer(listFinal, layer), listFinal);
    addCheck(checks, "finalTempRemoved", !hasLayer(listFinal, "temp_attr"), listFinal);
    addCheck(checks, "readFinalCount2", featureCount(readFinal) == 2,
             "features=" + std::to_string(featureCount(readFinal)));
    const long long size = fileSizeBytes(path);
    addCheck(checks, "fileNonEmpty", size > 0, "bytes=" + std::to_string(size));

    bool allOk = true;
    for (const Check &check : checks) allOk = allOk && check.ok;

    std::string report = "{";
    report += "\"ok\":";
    report += allOk ? "true" : "false";
    report += ",\"path\":" + quoted(path);
    report += ",\"sizeBytes\":" + std::to_string(size);
    report += ",\"checks\":" + checksJson(checks);
    report += ",\"stages\":" + stagesJson(stages);
    report += ",\"readFinal\":" + (readFinal.empty() ? "null" : readFinal);
    report += "}";
    return gcohos::NapiMakeString(env, report);
}

// @Jin 通用 GPKG P2：图层清单（JSON 数组）与 QGIS 默认样式（SLD 单符号子集）。
// 仅做参数/字符串转换，核心逻辑在 bridge/gpkg_io.cpp；LITE 构建由同名桩返回空串/中文错误。
napi_value NativeGpkgListLayers(napi_env env, napi_callback_info info) {
    napi_value args[1];
    gcohos::NapiGetArgs(env, info, 1, args);
    const std::string path = gcohos::NapiGetString(env, args[0]);
    if (path.empty()) return gcohos::NapiMakeString(env, "");
    return gcohos::NapiMakeString(env, gcbridge::gpkgListLayers(path));
}

napi_value NativeGpkgLayerStyle(napi_env env, napi_callback_info info) {
    napi_value args[2];
    gcohos::NapiGetArgs(env, info, 2, args);
    const std::string path = gcohos::NapiGetString(env, args[0]);
    const std::string layer = gcohos::NapiGetString(env, args[1]);
    if (path.empty() || layer.empty()) {
        return gcohos::NapiMakeString(env, "{\"ok\":false,\"error\":\"path/layer 不能为空\"}");
    }
    return gcohos::NapiMakeString(env, gcbridge::gpkgGetLayerStyle(path, layer));
}

// @Jin All stable NativeGpkg methods share one dispatcher and one result contract.
napi_value NativeGpkgCall(napi_env env, napi_callback_info info) {
    napi_value args[2];
    gcohos::NapiGetArgs(env, info, 2, args);
    const std::string operation = gcohos::NapiGetString(env, args[0]);
    const std::string payload = gcohos::NapiGetString(env, args[1]);
    return gcohos::NapiMakeString(env, gcbridge::gpkgFacadeCall(operation, payload));
}

} // namespace

namespace gcohos {

napi_value RegisterGpkgIo(napi_env env, napi_value exports) {
    napi_property_descriptor desc[] = {
        {"nativeGpkgListLayers", nullptr, NativeGpkgListLayers, nullptr, nullptr, nullptr,
         napi_default, nullptr},
        {"nativeGpkgLayerStyle", nullptr, NativeGpkgLayerStyle, nullptr, nullptr, nullptr,
         napi_default, nullptr},
        {"nativeGpkgCall", nullptr, NativeGpkgCall, nullptr, nullptr, nullptr,
         napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
    return exports;
}

} // namespace gcohos
