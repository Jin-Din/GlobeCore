// @Jin 通用 GeoPackage/OGR 矢量 CRUD 核心（提案 P1）
// 与 MobileMap 七表业务模型解耦：这里只认 path / layer / FID / GeoJSON。
// 写操作统一返回 JSON 结果串；读操作返回空串表示数据源打不开。
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <fstream>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "gdal/cpl_conv.h"
#include "gdal/cpl_error.h"
#include "gdal/gdal_priv.h"
#include "gdal/ogr_spatialref.h"
#include "gdal/ogrsf_frmts.h"

#include "bridge_api.h"
#include "util/JsonParser.h"
#include "util/Log.h"

using globecore::JsonValue;
using globecore::parseJson;

namespace {

// @Jin GPKG 底层是 SQLite 单写者；按 path 串行化写操作。
std::mutex g_pathMutexesMutex;
std::unordered_map<std::string, std::shared_ptr<std::mutex>> g_pathMutexes;

std::shared_ptr<std::mutex> mutexForPath(const std::string &path) {
    std::error_code pathError;
    const std::filesystem::path absolutePath = std::filesystem::absolute(path, pathError);
    const std::string key = pathError ? path : absolutePath.lexically_normal().string();
    std::lock_guard<std::mutex> lock(g_pathMutexesMutex);
    auto &entry = g_pathMutexes[key];
    if (!entry) entry = std::make_shared<std::mutex>();
    return entry;
}

void jsonEscape(std::string &out, const std::string &value) {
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
}

void writeJsonValue(std::string &out, const JsonValue &value) {
    switch (value.type) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += value.boolVal ? "true" : "false";
            break;
        case JsonValue::Type::Number: {
            char buf[48];
            if (std::isfinite(value.numVal) && value.numVal == std::floor(value.numVal) &&
                std::fabs(value.numVal) < 1e15) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value.numVal));
            } else {
                std::snprintf(buf, sizeof(buf), "%.15g", value.numVal);
            }
            out += buf;
            break;
        }
        case JsonValue::Type::String:
            out += '"';
            jsonEscape(out, value.strVal);
            out += '"';
            break;
        case JsonValue::Type::Array:
            out += '[';
            for (size_t i = 0; i < value.arr.size(); ++i) {
                if (i) out += ',';
                writeJsonValue(out, value.arr[i]);
            }
            out += ']';
            break;
        case JsonValue::Type::Object: {
            out += '{';
            bool first = true;
            for (const auto &entry : value.obj) {
                if (!first) out += ',';
                first = false;
                out += '"';
                jsonEscape(out, entry.first);
                out += "\":";
                writeJsonValue(out, entry.second);
            }
            out += '}';
            break;
        }
    }
}

std::string okJson() {
    return "{\"ok\":true}";
}

std::string okFidJson(long long fid) {
    return "{\"ok\":true,\"fid\":" + std::to_string(fid) + "}";
}

std::string errorJson(const std::string &error) {
    std::string out = "{\"ok\":false,\"error\":\"";
    jsonEscape(out, error);
    out += "\"}";
    return out;
}

std::string jsonQuoted(const std::string &value) {
    std::string out = "\"";
    jsonEscape(out, value);
    out += '"';
    return out;
}

std::string lastError(const std::string &fallback) {
    const char *msg = CPLGetLastErrorMsg();
    return (msg != nullptr && *msg != '\0') ? std::string(msg) : fallback;
}

bool fileExists(const std::string &path) {
    std::ifstream probe(path, std::ios::binary);
    return probe.good();
}

GDALDataset *openVector(const std::string &path, bool update) {
    GDALAllRegister();
    CPLErrorReset();
    const unsigned int ioFlag = update ? GDAL_OF_UPDATE : GDAL_OF_READONLY;
    GDALDataset *ds = static_cast<GDALDataset *>(
            GDALOpenEx(path.c_str(), GDAL_OF_VECTOR | ioFlag, nullptr, nullptr, nullptr));
    if (ds == nullptr) {
        // @Jin 仅带 GDAL_OF_VECTOR 时，GDAL 会拒绝打开「还没有任何图层」的空 GPKG；
        // 失败后再带上 RASTER 能力重试。保持 VECTOR 优先，避免 shp 等纯矢量驱动
        // 因同时要求 RASTER 能力而被跳过。
        CPLErrorReset();
        ds = static_cast<GDALDataset *>(
                GDALOpenEx(path.c_str(), GDAL_OF_RASTER | GDAL_OF_VECTOR | ioFlag,
                           nullptr, nullptr, nullptr));
    }
    return ds;
}

int findLayerIndex(GDALDataset *ds, const std::string &layerName) {
    if (ds == nullptr) return -1;
    for (int i = 0; i < ds->GetLayerCount(); ++i) {
        OGRLayer *layer = ds->GetLayer(i);
        if (layer != nullptr && layerName == layer->GetName()) return i;
    }
    return -1;
}

std::string lowerCopy(const std::string &value) {
    std::string out = value;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool isReservedFieldName(const std::string &name) {
    const std::string lower = lowerCopy(name);
    return lower == "fid" || lower == "geom";
}

std::string fieldTypeName(OGRFieldType type) {
    switch (type) {
        case OFTInteger: return "int";
        case OFTInteger64: return "int64";
        case OFTReal: return "real";
        case OFTBinary: return "binary";
        case OFTDate:
        case OFTTime:
        case OFTDateTime: return "date";
        default: return "string";
    }
}

bool fieldTypeFromName(const std::string &raw, OGRFieldType &type) {
    const std::string name = lowerCopy(raw);
    if (name == "string" || name == "text") type = OFTString;
    else if (name == "int" || name == "integer" || name == "bool" || name == "boolean") type = OFTInteger;
    else if (name == "int64" || name == "long") type = OFTInteger64;
    else if (name == "real" || name == "double" || name == "float") type = OFTReal;
    else if (name == "binary" || name == "blob") type = OFTBinary;
    else if (name == "date" || name == "datetime" || name == "time") type = OFTDateTime;
    else return false;
    return true;
}

bool geomTypeFromName(const std::string &raw, OGRwkbGeometryType &type) {
    const std::string name = lowerCopy(raw);
    if (name == "none") type = wkbNone;
    else if (name == "point") type = wkbPoint25D;
    else if (name == "linestring" || name == "line") type = wkbLineString25D;
    else if (name == "polygon") type = wkbPolygon25D;
    else if (name == "multipoint") type = wkbMultiPoint25D;
    else if (name == "multilinestring" || name == "multiline") type = wkbMultiLineString25D;
    else if (name == "multipolygon") type = wkbMultiPolygon25D;
    else return false;
    return true;
}

std::string geomTypeName(OGRwkbGeometryType type) {
    const OGRwkbGeometryType flat = wkbFlatten(type);
    if (flat == wkbNone) return "None";
    const char *name = OGRGeometryTypeToName(flat);
    return (name != nullptr && *name != '\0') ? std::string(name) : "Unknown";
}

/// @Jin 稳定的几何大类（point/line/polygon/none），避免宿主解析 OGR 带空格的类型名。
std::string geomKindName(OGRwkbGeometryType type) {
    switch (wkbFlatten(type)) {
        case wkbPoint:
        case wkbMultiPoint:
        case wkbPoint25D:
        case wkbMultiPoint25D: return "point";
        case wkbLineString:
        case wkbMultiLineString:
        case wkbLineString25D:
        case wkbMultiLineString25D: return "line";
        case wkbPolygon:
        case wkbMultiPolygon:
        case wkbPolygon25D:
        case wkbMultiPolygon25D: return "polygon";
        case wkbNone: return "none";
        default: return "unknown";
    }
}

// ── @Jin QGIS layer_styles SLD 子集解析（Single symbol）──
// GPKG 的 layer_styles 由 QGIS 写入 styleQML/styleSLD；QML 体量大且含大量符号层，
// SDK 先解析 SLD 的常用单符号字段（填充/描边/透明度/点大小/标注），覆盖绝大多数默认配图。

std::string trimText(const std::string &value) {
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return value.substr(begin, end - begin);
}

/// 查找标签起始位置，兼容带命名空间前缀（se:PolygonSymbolizer / ogc:PropertyName）。
size_t findXmlElementStart(const std::string &xml, const std::string &tag, std::string &qualifiedName) {
    const std::string suffix = ":" + tag;
    size_t pos = 0;
    while ((pos = xml.find('<', pos)) != std::string::npos) {
        const size_t nameStart = pos + 1;
        if (nameStart >= xml.size()) return std::string::npos;
        const char first = xml[nameStart];
        if (first == '/' || first == '!' || first == '?') {
            pos = nameStart;
            continue;
        }
        const size_t nameEnd = xml.find_first_of(" \t\r\n>/", nameStart);
        if (nameEnd == std::string::npos) return std::string::npos;
        const std::string local = xml.substr(nameStart, nameEnd - nameStart);
        if (local == tag ||
            (local.size() > suffix.size() &&
             local.compare(local.size() - suffix.size(), suffix.size(), suffix) == 0)) {
            qualifiedName = local;
            return pos;
        }
        pos = nameEnd;
    }
    return std::string::npos;
}

bool extractXmlBlock(const std::string &xml, const std::string &tag, std::string &block) {
    std::string qualifiedName;
    const size_t start = findXmlElementStart(xml, tag, qualifiedName);
    if (start == std::string::npos) return false;
    const size_t openEnd = xml.find('>', start);
    if (openEnd == std::string::npos) return false;
    if (openEnd > start && xml[openEnd - 1] == '/') {
        block.clear();
        return true;
    }
    const std::string closeTag = "</" + qualifiedName + ">";
    const size_t close = xml.find(closeTag, openEnd + 1);
    if (close == std::string::npos) return false;
    block = xml.substr(openEnd + 1, close - openEnd - 1);
    return true;
}

/// 取 <...SvgParameter name="xxx">value</...> 的 value（QGIS SLD 的通用参数写法）。
std::string xmlParamValue(const std::string &block, const std::string &name) {
    std::string needle = "name=\"" + name + "\"";
    size_t pos = block.find(needle);
    if (pos == std::string::npos) {
        needle = "name='" + name + "'";
        pos = block.find(needle);
    }
    if (pos == std::string::npos) return std::string();
    const size_t gt = block.find('>', pos);
    if (gt == std::string::npos) return std::string();
    const size_t lt = block.find('<', gt + 1);
    if (lt == std::string::npos) return std::string();
    return trimText(block.substr(gt + 1, lt - gt - 1));
}

std::string xmlTagText(const std::string &block, const std::string &tag) {
    std::string inner;
    if (!extractXmlBlock(block, tag, inner)) return std::string();
    return trimText(inner);
}

double parseDoubleOr(const std::string &value, double fallback) {
    if (value.empty()) return fallback;
    char *end = nullptr;
    const double parsed = std::strtod(value.c_str(), &end);
    if (end == value.c_str() || *end != '\0' || !std::isfinite(parsed)) return fallback;
    return parsed;
}

std::string jsonNumber(double value) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.6g", value);
    return std::string(buf);
}

std::string sqlQuoted(const std::string &value) {
    std::string out = "'";
    for (char c : value) {
        if (c == '\'') out += "''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string buildLayerStyleJson(const std::string &layerName, const std::string &geomType,
                                const std::string &geomKind,
                                const std::string &styleName, const std::string &sld) {
    std::string out = "{\"ok\":true,\"found\":true,\"layer\":\"";
    jsonEscape(out, layerName);
    out += "\",\"geomType\":\"";
    jsonEscape(out, geomType);
    out += "\",\"geomKind\":\"";
    jsonEscape(out, geomKind);
    out += "\",\"styleName\":\"";
    jsonEscape(out, styleName);
    out += "\",\"renderer\":\"single\"";

    std::string symbolBlock;
    std::string fill;
    std::string stroke;
    double fillOpacity = 1.0;
    double strokeOpacity = 1.0;
    double strokeWidth = 0.0;
    double pointSize = 0.0;
    const bool lineGeometry = geomKind == "line";
    const bool pointGeometry = geomKind == "point";
    const char *symbolTag = lineGeometry ? "LineSymbolizer"
                            : pointGeometry ? "PointSymbolizer" : "PolygonSymbolizer";
    if (extractXmlBlock(sld, symbolTag, symbolBlock)) {
        fill = xmlParamValue(symbolBlock, "fill");
        stroke = xmlParamValue(symbolBlock, "stroke");
        fillOpacity = parseDoubleOr(xmlParamValue(symbolBlock, "fill-opacity"), 1.0);
        strokeOpacity = parseDoubleOr(xmlParamValue(symbolBlock, "stroke-opacity"), 1.0);
        strokeWidth = parseDoubleOr(xmlParamValue(symbolBlock, "stroke-width"), 0.0);
        if (pointGeometry) {
            pointSize = parseDoubleOr(xmlTagText(symbolBlock, "Size"), 0.0);
        }
    }

    std::string labelField;
    std::string labelColor;
    double labelSize = 0.0;
    std::string textBlock;
    if (extractXmlBlock(sld, "TextSymbolizer", textBlock)) {
        labelField = xmlTagText(textBlock, "PropertyName");
        labelColor = xmlParamValue(textBlock, "fill");
        labelSize = parseDoubleOr(xmlParamValue(textBlock, "font-size"), 0.0);
    }

    if (!fill.empty()) {
        out += ",\"fill\":\"";
        jsonEscape(out, fill);
        out += "\",\"fillOpacity\":" + jsonNumber(fillOpacity);
    }
    if (!stroke.empty()) {
        out += ",\"stroke\":\"";
        jsonEscape(out, stroke);
        out += "\",\"strokeWidth\":" + jsonNumber(strokeWidth);
        out += ",\"strokeOpacity\":" + jsonNumber(strokeOpacity);
    }
    if (pointGeometry && pointSize > 0.0) {
        out += ",\"pointSize\":" + jsonNumber(pointSize);
    }
    if (!labelField.empty()) {
        out += ",\"labelField\":\"";
        jsonEscape(out, labelField);
        out += "\",\"labelSize\":" + jsonNumber(labelSize);
        if (!labelColor.empty()) {
            out += ",\"labelColor\":\"";
            jsonEscape(out, labelColor);
            out += "\"";
        }
    }
    out += "}";
    return out;
}

bool jsonToInt64(const JsonValue &value, long long &out, std::string &error) {
    if (value.isNumber()) {
        out = static_cast<long long>(value.numVal);
        return true;
    }
    if (value.isBool()) {
        out = value.boolVal ? 1 : 0;
        return true;
    }
    if (value.isString()) {
        char *end = nullptr;
        errno = 0;
        const long long parsed = std::strtoll(value.strVal.c_str(), &end, 10);
        if (errno == 0 && end != value.strVal.c_str() && *end == '\0') {
            out = parsed;
            return true;
        }
    }
    error = "字段值不是有效整数";
    return false;
}

bool jsonToDouble(const JsonValue &value, double &out, std::string &error) {
    if (value.isNumber()) {
        out = value.numVal;
        return true;
    }
    if (value.isBool()) {
        out = value.boolVal ? 1.0 : 0.0;
        return true;
    }
    if (value.isString()) {
        char *end = nullptr;
        errno = 0;
        const double parsed = std::strtod(value.strVal.c_str(), &end);
        if (errno == 0 && end != value.strVal.c_str() && *end == '\0') {
            out = parsed;
            return true;
        }
    }
    error = "字段值不是有效数字";
    return false;
}

const char kBase64Alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const GByte *data, int size) {
    if (data == nullptr || size <= 0) return "";
    std::string out;
    out.reserve(static_cast<size_t>((size + 2) / 3) * 4);
    for (int i = 0; i < size; i += 3) {
        const int b0 = data[i];
        const int b1 = (i + 1 < size) ? data[i + 1] : 0;
        const int b2 = (i + 2 < size) ? data[i + 2] : 0;
        out += kBase64Alphabet[(b0 >> 2) & 0x3f];
        out += kBase64Alphabet[((b0 & 0x03) << 4) | ((b1 >> 4) & 0x0f)];
        out += (i + 1 < size)
                ? kBase64Alphabet[((b1 & 0x0f) << 2) | ((b2 >> 6) & 0x03)]
                : '=';
        out += (i + 2 < size) ? kBase64Alphabet[b2 & 0x3f] : '=';
    }
    return out;
}

bool base64Decode(const std::string &text, std::vector<GByte> &out) {
    out.clear();
    if (text.empty()) return true;
    int bits = 0;
    int bitCount = 0;
    for (char c : text) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        if (c == '=') break;
        const char *pos = std::strchr(kBase64Alphabet, c);
        if (pos == nullptr) return false;
        bits = (bits << 6) | static_cast<int>(pos - kBase64Alphabet);
        bitCount += 6;
        if (bitCount >= 8) {
            bitCount -= 8;
            out.push_back(static_cast<GByte>((bits >> bitCount) & 0xff));
        }
    }
    return true;
}

bool setFieldFromJson(OGRFeature *feature, int fieldIndex, OGRFieldDefn *defn,
                      const JsonValue &value, std::string &error) {
    if (value.type == JsonValue::Type::Null) {
        feature->SetFieldNull(fieldIndex);
        return true;
    }

    switch (defn->GetType()) {
        case OFTString: {
            if (value.isString()) {
                feature->SetField(fieldIndex, value.strVal.c_str());
            } else {
                std::string text;
                writeJsonValue(text, value);
                feature->SetField(fieldIndex, text.c_str());
            }
            return true;
        }
        case OFTInteger: {
            long long parsed = 0;
            if (!jsonToInt64(value, parsed, error)) return false;
            feature->SetField(fieldIndex, static_cast<int>(parsed));
            return true;
        }
        case OFTInteger64: {
            long long parsed = 0;
            if (!jsonToInt64(value, parsed, error)) return false;
            feature->SetField(fieldIndex, static_cast<GIntBig>(parsed));
            return true;
        }
        case OFTReal: {
            double parsed = 0.0;
            if (!jsonToDouble(value, parsed, error)) return false;
            feature->SetField(fieldIndex, parsed);
            return true;
        }
        case OFTBinary: {
            if (!value.isString()) {
                error = "二进制字段要求 base64 字符串";
                return false;
            }
            std::vector<GByte> bytes;
            if (!base64Decode(value.strVal, bytes)) {
                error = "二进制字段 base64 解码失败";
                return false;
            }
            if (bytes.empty()) {
                feature->SetFieldNull(fieldIndex);
            } else {
                feature->SetField(fieldIndex, static_cast<int>(bytes.size()),
                                  bytes.data());
            }
            return true;
        }
        case OFTDate:
        case OFTTime:
        case OFTDateTime: {
            if (!value.isString()) {
                error = "日期字段要求字符串";
                return false;
            }
            feature->SetField(fieldIndex, value.strVal.c_str());
            return true;
        }
        default:
            error = "暂不支持该 OGR 字段类型: " +
                    std::string(OGRFieldDefn::GetFieldTypeName(defn->GetType()));
            return false;
    }
}

bool applyProperties(OGRLayer *layer, OGRFeature *feature, const JsonValue &properties,
                     std::string &error) {
    if (!properties.isObject()) {
        error = "properties 必须是 JSON 对象";
        return false;
    }
    OGRFeatureDefn *defn = layer->GetLayerDefn();
    for (const auto &entry : properties.obj) {
        if (entry.first == "__fid") continue;
        const int fieldIndex = defn->GetFieldIndex(entry.first.c_str());
        if (fieldIndex < 0) {
            error = "字段不存在: " + entry.first;
            return false;
        }
        if (!setFieldFromJson(feature, fieldIndex, defn->GetFieldDefn(fieldIndex),
                              entry.second, error)) {
            error = entry.first + ": " + error;
            return false;
        }
    }
    return true;
}

// @Jin RFC 7946 inputs are WGS84; transform before storing in a layer's native SRS.
bool applyGeometry(OGRLayer *layer, OGRFeature *feature, const JsonValue &featureJson,
                   std::string &error) {
    auto it = featureJson.obj.find("geometry");
    if (it == featureJson.obj.end()) return true;
    if (it->second.type == JsonValue::Type::Null) {
        feature->SetGeometryDirectly(nullptr);
        return true;
    }
    if (!it->second.isObject()) {
        error = "geometry 必须是 GeoJSON geometry 对象或 null";
        return false;
    }
    std::string geometryJson;
    writeJsonValue(geometryJson, it->second);
    OGRGeometry *geometry = static_cast<OGRGeometry *>(
            OGR_G_CreateGeometryFromJson(geometryJson.c_str()));
    if (geometry == nullptr) {
        error = "GeoJSON geometry 解析失败";
        return false;
    }
    OGRSpatialReference sourceSrs;
    if (sourceSrs.importFromEPSG(4326) != OGRERR_NONE) {
        OGRGeometryFactory::destroyGeometry(geometry);
        error = "WGS84 源坐标系初始化失败";
        return false;
    }
    sourceSrs.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    const OGRSpatialReference *targetSrs = layer != nullptr ? layer->GetSpatialRef() : nullptr;
    if (targetSrs != nullptr) {
        OGRSpatialReference *mutableTarget = targetSrs->Clone();
        if (mutableTarget == nullptr) {
            OGRGeometryFactory::destroyGeometry(geometry);
            error = "目标图层坐标系复制失败";
            return false;
        }
        mutableTarget->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
        OGRCoordinateTransformation *transform =
                OGRCreateCoordinateTransformation(&sourceSrs, mutableTarget);
        if (transform == nullptr || geometry->transform(transform) != OGRERR_NONE) {
            if (transform != nullptr) OCTDestroyCoordinateTransformation(transform);
            mutableTarget->Release();
            OGRGeometryFactory::destroyGeometry(geometry);
            error = lastError("WGS84 到图层坐标系转换失败");
            return false;
        }
        OCTDestroyCoordinateTransformation(transform);
        geometry->assignSpatialReference(mutableTarget);
        mutableTarget->Release();
    } else {
        geometry->assignSpatialReference(&sourceSrs);
    }
    feature->SetGeometryDirectly(geometry);
    return true;
}

// @Jin Prefer RFC 7946 Feature.id while accepting the historical __fid migration field.
bool featureFid(const JsonValue &featureJson, long long &fid, bool &specified,
                std::string &error) {
    specified = false;
    fid = 0;
    const JsonValue &idValue = featureJson.at("id");
    const JsonValue &properties = featureJson.at("properties");
    const JsonValue &legacyValue = properties.isObject()
            ? properties.at("__fid") : JsonValue();
    long long id = 0;
    long long legacy = 0;
    const bool hasId = idValue.type != JsonValue::Type::Null;
    const bool hasLegacy = legacyValue.type != JsonValue::Type::Null;
    if (hasId && !jsonToInt64(idValue, id, error)) return false;
    if (hasLegacy && !jsonToInt64(legacyValue, legacy, error)) return false;
    if (hasId && hasLegacy && id != legacy) {
        error = "Feature.id 与 properties.__fid 冲突";
        return false;
    }
    specified = hasId || hasLegacy;
    fid = hasId ? id : legacy;
    if (specified && fid <= 0) {
        error = "FID 必须为正数";
        return false;
    }
    return true;
}

OGRFeature *buildFeatureFromJson(OGRLayer *layer, const JsonValue &featureJson,
                                 std::string &error) {
    if (!featureJson.isObject()) {
        error = "Feature 必须是 JSON 对象";
        return nullptr;
    }
    OGRFeature *feature = OGRFeature::CreateFeature(layer->GetLayerDefn());
    const JsonValue &properties = featureJson.at("properties");
    if (properties.type != JsonValue::Type::Null && !properties.isObject()) {
        OGRFeature::DestroyFeature(feature);
        error = "properties 必须是 JSON 对象";
        return nullptr;
    }

    long long fid = 0;
    bool fidSpecified = false;
    if (!featureFid(featureJson, fid, fidSpecified, error)) {
        OGRFeature::DestroyFeature(feature);
        return nullptr;
    }
    if (fidSpecified) feature->SetFID(static_cast<GIntBig>(fid));

    if (properties.isObject() && !applyProperties(layer, feature, properties, error)) {
        OGRFeature::DestroyFeature(feature);
        return nullptr;
    }
    if (!applyGeometry(layer, feature, featureJson, error)) {
        OGRFeature::DestroyFeature(feature);
        return nullptr;
    }
    return feature;
}

long long insertFeatureOnLayer(OGRLayer *layer, const JsonValue &featureJson,
                               std::string &error) {
    CPLErrorReset();
    OGRFeature *feature = buildFeatureFromJson(layer, featureJson, error);
    if (feature == nullptr) return -1;
    const OGRErr result = layer->CreateFeature(feature);
    if (result != OGRERR_NONE) {
        error = lastError("CreateFeature 失败");
        OGRFeature::DestroyFeature(feature);
        return -1;
    }
    const long long fid = static_cast<long long>(feature->GetFID());
    OGRFeature::DestroyFeature(feature);
    return fid;
}

bool createFieldsFromJson(OGRLayer *layer, const JsonValue &fields, std::string &error) {
    if (fields.type == JsonValue::Type::Null) return true;
    if (!fields.isArray()) {
        error = "fields 必须是 JSON 数组";
        return false;
    }
    OGRFeatureDefn *defn = layer->GetLayerDefn();
    for (const JsonValue &field : fields.arr) {
        if (!field.isObject()) {
            error = "fields 元素必须是 JSON 对象";
            return false;
        }
        const JsonValue &nameValue = field.at("name");
        const JsonValue &typeValue = field.at("type");
        if (!nameValue.isString() || nameValue.strVal.empty()) {
            error = "字段 name 缺失";
            return false;
        }
        if (!typeValue.isString()) {
            error = "字段 type 缺失";
            return false;
        }
        if (isReservedFieldName(nameValue.strVal) ||
            defn->GetFieldIndex(nameValue.strVal.c_str()) >= 0) {
            error = "字段名非法或重复: " + nameValue.strVal;
            return false;
        }
        OGRFieldType type = OFTString;
        if (!fieldTypeFromName(typeValue.strVal, type)) {
            error = "未知字段类型: " + typeValue.strVal;
            return false;
        }
        OGRFieldDefn fieldDefn(nameValue.strVal.c_str(), type);
        const JsonValue &widthValue = field.at("width");
        if (widthValue.isNumber() && widthValue.numVal > 0) {
            fieldDefn.SetWidth(static_cast<int>(widthValue.numVal));
        }
        if (layer->CreateField(&fieldDefn) != OGRERR_NONE) {
            error = lastError("CreateField 失败: " + nameValue.strVal);
            return false;
        }
    }
    return true;
}

OGRSpatialReference *makeSrs(int epsg, std::string &error) {
    OGRSpatialReference *srs = new OGRSpatialReference();
    srs->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    if (srs->importFromEPSG(epsg) != OGRERR_NONE) {
        error = lastError("EPSG 解析失败: " + std::to_string(epsg));
        srs->Release();
        return nullptr;
    }
    return srs;
}

OGRSpatialReference *cloneLayerSrs(OGRLayer *layer) {
    const OGRSpatialReference *srs = layer->GetSpatialRef();
    if (srs == nullptr) return nullptr;
    OGRSpatialReference *clone = srs->Clone();
    clone->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    return clone;
}

OGRCoordinateTransformation *makeToWgs84(OGRSpatialReference *source) {
    if (source == nullptr) return nullptr;
    OGRSpatialReference target;
    target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    target.SetWellKnownGeogCS("WGS84");
    return OGRCreateCoordinateTransformation(source, &target);
}

bool validFilter(double minLon, double minLat, double maxLon, double maxLat) {
    return std::isfinite(minLon) && std::isfinite(minLat) &&
           std::isfinite(maxLon) && std::isfinite(maxLat) &&
           minLon <= maxLon && minLat <= maxLat;
}

void applySpatialFilter(OGRLayer *layer, OGRSpatialReference *source,
                        double minLon, double minLat, double maxLon, double maxLat) {
    if (!validFilter(minLon, minLat, maxLon, maxLat)) return;
    if (source == nullptr) {
        layer->SetSpatialFilterRect(minLon, minLat, maxLon, maxLat);
        return;
    }

    OGRSpatialReference wgs84;
    wgs84.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    wgs84.SetWellKnownGeogCS("WGS84");
    if (source->IsGeographic() && source->IsSameGeogCS(&wgs84)) {
        layer->SetSpatialFilterRect(minLon, minLat, maxLon, maxLat);
        return;
    }

    OGRPolygon bbox;
    OGRLinearRing ring;
    ring.addPoint(minLon, minLat);
    ring.addPoint(maxLon, minLat);
    ring.addPoint(maxLon, maxLat);
    ring.addPoint(minLon, maxLat);
    ring.addPoint(minLon, minLat);
    bbox.addRing(&ring);

    OGRCoordinateTransformation *toSource =
            OGRCreateCoordinateTransformation(&wgs84, source);
    if (toSource == nullptr || bbox.transform(toSource) != OGRERR_NONE) {
        LOGW("GPKG 空间过滤坐标系转换失败，退化为全图层读取");
        if (toSource != nullptr) OGRCoordinateTransformation::DestroyCT(toSource);
        return;
    }
    OGRCoordinateTransformation::DestroyCT(toSource);

    OGREnvelope envelope;
    bbox.getEnvelope(&envelope);
    layer->SetSpatialFilterRect(envelope.MinX, envelope.MinY, envelope.MaxX, envelope.MaxY);
}

void appendJsonProperty(std::string &out, OGRFeature *feature, int fieldIndex,
                        OGRFieldDefn *defn) {
    out += '"';
    jsonEscape(out, defn->GetNameRef());
    out += "\":";
    switch (defn->GetType()) {
        case OFTInteger:
        case OFTInteger64: {
            out += std::to_string(static_cast<long long>(
                    feature->GetFieldAsInteger64(fieldIndex)));
            break;
        }
        case OFTReal: {
            const double value = feature->GetFieldAsDouble(fieldIndex);
            if (!std::isfinite(value)) {
                out += "null";
            } else {
                char buf[48];
                std::snprintf(buf, sizeof(buf), "%.15g", value);
                out += buf;
            }
            break;
        }
        case OFTBinary: {
            int size = 0;
            GByte *data = feature->GetFieldAsBinary(fieldIndex, &size);
            out += '"';
            jsonEscape(out, base64Encode(data, size));
            out += '"';
            break;
        }
        default: {
            out += '"';
            jsonEscape(out, feature->GetFieldAsString(fieldIndex));
            out += '"';
            break;
        }
    }
}

void appendFeatureJson(std::string &out, OGRFeature *feature,
                       OGRCoordinateTransformation *toWgs84) {
    out += "{\"type\":\"Feature\",\"id\":";
    out += std::to_string(static_cast<long long>(feature->GetFID()));
    out += ",\"geometry\":";

    OGRGeometry *geometry = feature->GetGeometryRef();
    if (geometry == nullptr) {
        out += "null";
    } else {
        OGRGeometry *clone = geometry->clone();
        if (toWgs84 != nullptr && clone != nullptr &&
            clone->transform(toWgs84) != OGRERR_NONE) {
            LOGW("GPKG 要素几何重投影到 WGS84 失败");
        }
        char *geometryJson = clone == nullptr ? nullptr : OGR_G_ExportToJson(clone);
        if (geometryJson == nullptr) {
            out += "null";
        } else {
            out += geometryJson;
            CPLFree(geometryJson);
        }
        if (clone != nullptr) OGRGeometryFactory::destroyGeometry(clone);
    }

    out += ",\"properties\":{";
    OGRFeatureDefn *defn = feature->GetDefnRef();
    bool first = true;
    for (int i = 0; i < defn->GetFieldCount(); ++i) {
        if (!feature->IsFieldSet(i) || feature->IsFieldNull(i)) continue;
        if (!first) out += ',';
        first = false;
        appendJsonProperty(out, feature, i, defn->GetFieldDefn(i));
    }
    out += "}}";
}

} // namespace

namespace gcbridge {

std::string gpkgCreate(const std::string &path, bool overwrite) {
    if (path.empty()) return errorJson("path 不能为空");
    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);

    GDALAllRegister();
    CPLErrorReset();
    GDALDriver *driver = GetGDALDriverManager()->GetDriverByName("GPKG");
    // @Jin 先确认驱动可用，避免 overwrite 删掉旧库后才发现环境缺驱动。
    if (driver == nullptr) return errorJson("GPKG 驱动未注册");

    if (fileExists(path)) {
        if (!overwrite) return errorJson("GeoPackage 已存在: " + path);
        if (std::remove(path.c_str()) != 0 && fileExists(path)) {
            return errorJson("已有 GeoPackage 删除失败: " + path);
        }
    }
    for (const std::string &suffix : {std::string("-wal"), std::string("-shm")}) {
        const std::string sidecar = path + suffix;
        if (fileExists(sidecar) && std::remove(sidecar.c_str()) != 0 && fileExists(sidecar)) {
            return errorJson("旧 GeoPackage sidecar 删除失败: " + sidecar);
        }
    }

    GDALDataset *ds = driver->Create(path.c_str(), 0, 0, 0, GDT_Unknown, nullptr);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 创建失败"));
    GDALClose(ds);
    return okJson();
}

std::string gpkgListLayers(const std::string &path) {
    GDALDataset *ds = openVector(path, false);
    // @Jin GDAL 的只读 GDALOpenEx 会直接拒绝“零图层零波段”的空 GPKG（且不设置错误信息），
    // 导致刚建库就列图层失败。列表是短操作，允许退化为 update 模式再试一次，枚举后立即关闭。
    if (ds == nullptr) ds = openVector(path, true);
    if (ds == nullptr) {
        // @Jin 空库/异常打开失败时保留诊断信息，避免只返回空串导致无法定位原因。
        LOGW("gpkgListLayers: 打开失败 path=%s err=%s", path.c_str(), CPLGetLastErrorMsg());
        return "";
    }

    // @Jin 预读 layer_styles 默认样式表：多图层 GPKG 可直接判断哪些子层带 QGIS 配图，
    // @Jin 供宿主决定是否调用 gpkgGetLayerStyle 并逐层套用。表缺失时静默跳过（普通 GPKG 合法）。
    std::unordered_map<std::string, std::string> defaultStyleNames;
    {
        OGRLayer *styleLayer = ds->ExecuteSQL(
                "SELECT f_table_name, styleName FROM layer_styles WHERE useAsDefault = 1",
                nullptr, nullptr);
        if (styleLayer != nullptr) {
            OGRFeature *feature = nullptr;
            while ((feature = styleLayer->GetNextFeature()) != nullptr) {
                const char *tableName = feature->GetFieldAsString("f_table_name");
                const char *styleName = feature->GetFieldAsString("styleName");
                if (tableName != nullptr) {
                    defaultStyleNames[tableName] = styleName != nullptr ? styleName : "";
                }
                OGRFeature::DestroyFeature(feature);
            }
            ds->ReleaseResultSet(styleLayer);
        } else {
            CPLErrorReset();
        }
    }

    std::string out = "[";
    bool firstLayer = true;
    for (int i = 0; i < ds->GetLayerCount(); ++i) {
        OGRLayer *layer = ds->GetLayer(i);
        if (layer == nullptr) continue;
        if (!firstLayer) out += ',';
        firstLayer = false;

        int epsg = 0;
        const OGRSpatialReference *srs = layer->GetSpatialRef();
        if (srs != nullptr) {
            const char *authority = srs->GetAuthorityCode(nullptr);
            if (authority != nullptr) epsg = std::atoi(authority);
        }

        out += "{\"name\":\"";
        jsonEscape(out, layer->GetName());
        out += "\",\"geomType\":\"";
        jsonEscape(out, geomTypeName(layer->GetGeomType()));
        out += "\",\"geomKind\":\"";
        jsonEscape(out, geomKindName(layer->GetGeomType()));
        out += "\",\"epsg\":";
        out += std::to_string(epsg);
        out += ",\"featureCount\":";
        out += std::to_string(static_cast<long long>(layer->GetFeatureCount(TRUE)));
        const auto defaultStyle = defaultStyleNames.find(layer->GetName());
        out += ",\"hasDefaultStyle\":";
        out += defaultStyle != defaultStyleNames.end() ? "true" : "false";
        if (defaultStyle != defaultStyleNames.end()) {
            out += ",\"styleName\":\"";
            jsonEscape(out, defaultStyle->second);
            out += "\"";
        }
        out += ",\"fields\":[";

        OGRFeatureDefn *defn = layer->GetLayerDefn();
        for (int fieldIndex = 0; fieldIndex < defn->GetFieldCount(); ++fieldIndex) {
            if (fieldIndex > 0) out += ',';
            OGRFieldDefn *field = defn->GetFieldDefn(fieldIndex);
            out += "{\"name\":\"";
            jsonEscape(out, field->GetNameRef());
            out += "\",\"type\":\"";
            jsonEscape(out, fieldTypeName(field->GetType()));
            out += "\",\"width\":";
            out += std::to_string(field->GetWidth());
            out += '}';
        }
        out += "]}";
    }
    out += "]";
    GDALClose(ds);
    return out;
}

std::string gpkgGetLayerStyle(const std::string &path, const std::string &layerName) {
    if (path.empty() || layerName.empty()) return errorJson("path/layer 不能为空");
    GDALDataset *ds = openVector(path, false);
    if (ds == nullptr) return errorJson("GeoPackage 打开失败: " + path);

    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    const std::string geomType = geomTypeName(layer->GetGeomType());
    const std::string geomKind = geomKindName(layer->GetGeomType());

    // @Jin QGIS 默认样式优先；没有 useAsDefault=1 时回退到该图层最新一条样式记录。
    const std::string baseSql = "SELECT styleName, styleSLD FROM layer_styles WHERE f_table_name = " +
                                sqlQuoted(layerName);
    auto queryStyle = [ds](const std::string &sql, std::string &styleName, std::string &sld) -> bool {
        OGRLayer *styleLayer = ds->ExecuteSQL(sql.c_str(), nullptr, nullptr);
        if (styleLayer == nullptr) {
            CPLErrorReset();
            return false;
        }
        OGRFeature *feature = styleLayer->GetNextFeature();
        const bool found = feature != nullptr;
        if (found) {
            const char *name = feature->GetFieldAsString("styleName");
            const char *style = feature->GetFieldAsString("styleSLD");
            styleName = name != nullptr ? name : "";
            sld = style != nullptr ? style : "";
            OGRFeature::DestroyFeature(feature);
        }
        ds->ReleaseResultSet(styleLayer);
        return found;
    };

    std::string styleName;
    std::string sld;
    const bool foundDefault = queryStyle(baseSql + " AND useAsDefault = 1 LIMIT 1", styleName, sld);
    if (!foundDefault || sld.empty()) {
        std::string fallbackName;
        std::string fallbackSld;
        if (queryStyle(baseSql + " ORDER BY id DESC LIMIT 1", fallbackName, fallbackSld)) {
            styleName = fallbackName;
            sld = fallbackSld;
        }
    }
    GDALClose(ds);

    if (sld.empty()) {
        std::string out = "{\"ok\":true,\"found\":false,\"layer\":\"";
        jsonEscape(out, layerName);
        out += "\",\"geomType\":\"";
        jsonEscape(out, geomType);
        out += "\",\"geomKind\":\"";
        jsonEscape(out, geomKind);
        out += "\"}";
        return out;
    }
    return buildLayerStyleJson(layerName, geomType, geomKind, styleName, sld);
}

std::string gpkgCreateLayer(const std::string &path, const std::string &layerName,
                            const std::string &geometryTypeName, int epsg,
                            const std::string &fieldsJson) {
    if (path.empty() || layerName.empty()) return errorJson("path/layer 不能为空");
    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);

    OGRwkbGeometryType geometryType = wkbNone;
    if (!geomTypeFromName(geometryTypeName, geometryType)) {
        return errorJson("未知几何类型: " + geometryTypeName);
    }

    JsonValue fields;
    if (!fieldsJson.empty()) {
        fields = parseJson(fieldsJson);
        if (fields.type == JsonValue::Type::Null) {
            return errorJson("fields JSON 解析失败");
        }
    }

    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    if (findLayerIndex(ds, layerName) >= 0) {
        GDALClose(ds);
        return errorJson("图层已存在: " + layerName);
    }

    OGRSpatialReference *srs = nullptr;
    if (geometryType != wkbNone) {
        const int resolvedEpsg = epsg > 0 ? epsg : 4326;
        std::string srsError;
        srs = makeSrs(resolvedEpsg, srsError);
        if (srs == nullptr) {
            GDALClose(ds);
            return errorJson(srsError);
        }
    }

    const int layerIndex = ds->GetLayerCount();
    CPLErrorReset();
    OGRLayer *layer = ds->CreateLayer(layerName.c_str(), srs, geometryType, nullptr);
    if (srs != nullptr) srs->Release();
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson(lastError("图层创建失败: " + layerName));
    }

    std::string fieldError;
    if (!createFieldsFromJson(layer, fields, fieldError)) {
        ds->DeleteLayer(layerIndex);
        GDALClose(ds);
        return errorJson(fieldError);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgDeleteLayer(const std::string &path, const std::string &layerName) {
    if (path.empty() || layerName.empty()) return errorJson("path/layer 不能为空");
    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);

    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    const int layerIndex = findLayerIndex(ds, layerName);
    if (layerIndex < 0) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    CPLErrorReset();
    const OGRErr result = ds->DeleteLayer(layerIndex);
    if (result != OGRERR_NONE) {
        const std::string error = lastError("图层删除失败: " + layerName);
        GDALClose(ds);
        return errorJson(error);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgCreateField(const std::string &path, const std::string &layerName,
                            const std::string &fieldName, const std::string &fieldType,
                            int width) {
    if (path.empty() || layerName.empty() || fieldName.empty()) {
        return errorJson("path/layer/name 不能为空");
    }
    if (isReservedFieldName(fieldName)) return errorJson("字段名为 GPKG 保留名: " + fieldName);
    OGRFieldType type = OFTString;
    if (!fieldTypeFromName(fieldType, type)) return errorJson("未知字段类型: " + fieldType);

    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);
    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    if (layer->GetLayerDefn()->GetFieldIndex(fieldName.c_str()) >= 0) {
        GDALClose(ds);
        return errorJson("字段已存在: " + fieldName);
    }

    OGRFieldDefn fieldDefn(fieldName.c_str(), type);
    if (width > 0) fieldDefn.SetWidth(width);
    CPLErrorReset();
    const OGRErr result = layer->CreateField(&fieldDefn);
    if (result != OGRERR_NONE) {
        const std::string error = lastError("字段创建失败: " + fieldName);
        GDALClose(ds);
        return errorJson(error);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgDeleteField(const std::string &path, const std::string &layerName,
                            const std::string &fieldName) {
    if (path.empty() || layerName.empty() || fieldName.empty()) {
        return errorJson("path/layer/name 不能为空");
    }
    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);

    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    const int fieldIndex = layer->GetLayerDefn()->GetFieldIndex(fieldName.c_str());
    if (fieldIndex < 0) {
        GDALClose(ds);
        return errorJson("字段不存在: " + fieldName);
    }
    CPLErrorReset();
    const OGRErr result = layer->DeleteField(fieldIndex);
    if (result != OGRERR_NONE) {
        const std::string error = lastError("字段删除失败: " + fieldName);
        GDALClose(ds);
        return errorJson(error);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgInsertFeature(const std::string &path, const std::string &layerName,
                              const std::string &featureJson) {
    if (path.empty() || layerName.empty()) return errorJson("path/layer 不能为空");
    const JsonValue feature = parseJson(featureJson);
    if (!feature.isObject()) return errorJson("Feature JSON 解析失败");

    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);
    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    std::string error;
    const long long fid = insertFeatureOnLayer(layer, feature, error);
    GDALClose(ds);
    return fid < 0 ? errorJson(error) : okFidJson(fid);
}

std::string gpkgInsertFeatures(const std::string &path, const std::string &layerName,
                               const std::string &featureCollectionJson) {
    if (path.empty() || layerName.empty()) return errorJson("path/layer 不能为空");
    const JsonValue root = parseJson(featureCollectionJson);
    const JsonValue *features = nullptr;
    if (root.isObject() && root.at("features").isArray()) {
        features = &root.at("features");
    } else if (root.isArray()) {
        features = &root;
    }
    if (features == nullptr) return errorJson("FeatureCollection JSON 解析失败");

    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);
    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }

    CPLErrorReset();
    if (ds->StartTransaction() != OGRERR_NONE) {
        const std::string error = lastError("批量写事务启动失败");
        GDALClose(ds);
        return errorJson(error);
    }

    int inserted = 0;
    std::string error;
    for (const JsonValue &feature : features->arr) {
        if (insertFeatureOnLayer(layer, feature, error) < 0) {
            ds->RollbackTransaction();
            GDALClose(ds);
            return errorJson("第 " + std::to_string(inserted + 1) +
                             " 个要素写入失败: " + error);
        }
        ++inserted;
    }

    if (ds->CommitTransaction() != OGRERR_NONE) {
        const std::string commitError = lastError("批量写事务提交失败");
        ds->RollbackTransaction();
        GDALClose(ds);
        return errorJson(commitError);
    }
    GDALClose(ds);
    return "{\"ok\":true,\"inserted\":" + std::to_string(inserted) + "}";
}

std::string gpkgUpdateFeature(const std::string &path, const std::string &layerName,
                              long long fid, const std::string &featureJson) {
    if (path.empty() || layerName.empty() || fid <= 0) {
        return errorJson("path/layer/fid 非法");
    }
    const JsonValue featureJsonValue = parseJson(featureJson);
    if (!featureJsonValue.isObject()) return errorJson("Feature JSON 解析失败");
    long long requestedFid = 0;
    bool fidSpecified = false;
    std::string fidError;
    if (!featureFid(featureJsonValue, requestedFid, fidSpecified, fidError)) {
        return errorJson(fidError);
    }
    if (fidSpecified && requestedFid != fid) {
        return errorJson("Feature.id 与更新参数 fid 冲突");
    }

    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);
    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    OGRFeature *feature = layer->GetFeature(static_cast<GIntBig>(fid));
    if (feature == nullptr) {
        GDALClose(ds);
        return errorJson("要素不存在: fid=" + std::to_string(fid));
    }

    std::string error;
    const JsonValue &properties = featureJsonValue.at("properties");
    if (properties.type != JsonValue::Type::Null &&
        !applyProperties(layer, feature, properties, error)) {
        OGRFeature::DestroyFeature(feature);
        GDALClose(ds);
        return errorJson(error);
    }
    if (!applyGeometry(layer, feature, featureJsonValue, error)) {
        OGRFeature::DestroyFeature(feature);
        GDALClose(ds);
        return errorJson(error);
    }

    CPLErrorReset();
    const OGRErr result = layer->SetFeature(feature);
    OGRFeature::DestroyFeature(feature);
    if (result != OGRERR_NONE) {
        const std::string updateError = lastError("要素更新失败");
        GDALClose(ds);
        return errorJson(updateError);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgDeleteFeature(const std::string &path, const std::string &layerName,
                              long long fid) {
    if (path.empty() || layerName.empty() || fid <= 0) {
        return errorJson("path/layer/fid 非法");
    }
    auto pathMutex = mutexForPath(path);
    std::lock_guard<std::mutex> lock(*pathMutex);

    GDALDataset *ds = openVector(path, true);
    if (ds == nullptr) return errorJson(lastError("GeoPackage 打开失败: " + path));
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }
    // @Jin GDAL drivers differ on deleting a missing FID; enforce one facade contract here.
    OGRFeature *existing = layer->GetFeature(static_cast<GIntBig>(fid));
    if (existing == nullptr) {
        GDALClose(ds);
        return errorJson("要素不存在: fid=" + std::to_string(fid));
    }
    OGRFeature::DestroyFeature(existing);
    CPLErrorReset();
    const OGRErr result = layer->DeleteFeature(static_cast<GIntBig>(fid));
    if (result != OGRERR_NONE) {
        const std::string error = lastError("要素删除失败: fid=" + std::to_string(fid));
        GDALClose(ds);
        return errorJson(error);
    }
    GDALClose(ds);
    return okJson();
}

std::string gpkgReadFeatures(const std::string &path, const std::string &layerName,
                             double minLon, double minLat, double maxLon, double maxLat,
                             int limit, int offset) {
    GDALDataset *ds = openVector(path, false);
    if (ds == nullptr) return "";
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return errorJson("图层不存在: " + layerName);
    }

    OGRSpatialReference *source = cloneLayerSrs(layer);
    OGRCoordinateTransformation *toWgs84 = makeToWgs84(source);
    applySpatialFilter(layer, source, minLon, minLat, maxLon, maxLat);
    layer->ResetReading();

    const long long total = static_cast<long long>(layer->GetFeatureCount(TRUE));
    const int resolvedOffset = offset > 0 ? offset : 0;

    std::string out = "{\"type\":\"FeatureCollection\",\"features\":[";
    bool first = true;
    long long seen = 0;
    int emitted = 0;
    OGRFeature *feature = nullptr;
    while ((feature = layer->GetNextFeature()) != nullptr) {
        if (seen++ < resolvedOffset) {
            OGRFeature::DestroyFeature(feature);
            continue;
        }
        if (limit > 0 && emitted >= limit) {
            OGRFeature::DestroyFeature(feature);
            break;
        }
        if (!first) out += ',';
        first = false;
        appendFeatureJson(out, feature, toWgs84);
        OGRFeature::DestroyFeature(feature);
        ++emitted;
    }
    out += "],\"total\":";
    out += std::to_string(total < 0 ? 0 : total);
    out += '}';

    if (toWgs84 != nullptr) OGRCoordinateTransformation::DestroyCT(toWgs84);
    if (source != nullptr) source->Release();
    GDALClose(ds);
    return out;
}

std::string gpkgGetFeature(const std::string &path, const std::string &layerName,
                           long long fid) {
    if (path.empty() || layerName.empty() || fid <= 0) return "";
    GDALDataset *ds = openVector(path, false);
    if (ds == nullptr) return "";
    OGRLayer *layer = ds->GetLayerByName(layerName.c_str());
    if (layer == nullptr) {
        GDALClose(ds);
        return "";
    }
    OGRFeature *feature = layer->GetFeature(static_cast<GIntBig>(fid));
    if (feature == nullptr) {
        GDALClose(ds);
        return "";
    }

    OGRSpatialReference *source = cloneLayerSrs(layer);
    OGRCoordinateTransformation *toWgs84 = makeToWgs84(source);
    std::string out;
    appendFeatureJson(out, feature, toWgs84);

    OGRFeature::DestroyFeature(feature);
    if (toWgs84 != nullptr) OGRCoordinateTransformation::DestroyCT(toWgs84);
    if (source != nullptr) source->Release();
    GDALClose(ds);
    return out;
}

// @Jin Cross-platform facade: dispatch one JSON operation to the shared GeoPackage core.
std::string gpkgFacadeCall(const std::string &operation, const std::string &argsJson) {
    const JsonValue args = parseJson(argsJson);
    if (!args.isObject()) {
        return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"参数必须是 JSON 对象\"}}";
    }
    auto stringArg = [&args](const char *name) -> std::string {
        const JsonValue &value = args.at(name);
        return value.isString() ? value.strVal : std::string();
    };
    auto numberArg = [&args](const char *name, double fallback) -> double {
        const JsonValue &value = args.at(name);
        return value.isNumber() ? value.numVal : fallback;
    };
    const std::string path = stringArg("path");
    const std::string layer = stringArg("layer");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::string raw;

    if (path.empty())
        return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"path 不能为空\"}}";
    if (operation != "create" && operation != "deleteDatabase" &&
        operation != "listLayers" && layer.empty())
        return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"layer 不能为空\"}}";

    if (operation == "create") {
        const JsonValue &overwriteValue = args.at("overwrite");
        const bool overwrite = overwriteValue.isBool() && overwriteValue.boolVal;
        raw = gpkgCreate(path, overwrite);
        if (raw.find("\"ok\":true") != std::string::npos) {
            return "{\"ok\":true,\"data\":{\"path\":" + jsonQuoted(path) + "}}";
        }
    } else if (operation == "deleteDatabase") {
        if (path.empty()) raw = errorJson("path 不能为空");
        else {
            auto pathMutex = mutexForPath(path);
            std::lock_guard<std::mutex> lock(*pathMutex);
            bool deleted = false;
            for (const std::string &suffix : {std::string(), std::string("-wal"), std::string("-shm")}) {
                const std::string target = path + suffix;
                if (!fileExists(target)) continue;
                if (std::remove(target.c_str()) != 0 && fileExists(target)) {
                    raw = errorJson("GeoPackage 删除失败: " + target);
                    break;
                }
                if (suffix.empty()) deleted = true;
            }
            if (raw.empty()) {
                return "{\"ok\":true,\"data\":{\"path\":" + jsonQuoted(path) +
                       ",\"deleted\":" + (deleted ? "true" : "false") + "}}";
            }
        }
    } else if (operation == "listLayers") {
        raw = gpkgListLayers(path);
    } else if (operation == "layerStyle") {
        raw = gpkgGetLayerStyle(path, layer);
    } else if (operation == "createLayer") {
        raw = gpkgCreateLayer(path, layer, stringArg("geomType"),
                static_cast<int>(numberArg("epsg", 4326)), stringArg("fieldsJson"));
    } else if (operation == "deleteLayer") {
        raw = gpkgDeleteLayer(path, layer);
    } else if (operation == "createField") {
        raw = gpkgCreateField(path, layer, stringArg("name"), stringArg("type"),
                static_cast<int>(numberArg("width", 0)));
    } else if (operation == "deleteField") {
        raw = gpkgDeleteField(path, layer, stringArg("name"));
    } else if (operation == "insertFeature") {
        raw = gpkgInsertFeature(path, layer, stringArg("featureJson"));
    } else if (operation == "insertFeatures") {
        raw = gpkgInsertFeatures(path, layer, stringArg("featureCollectionJson"));
    } else if (operation == "updateFeature") {
        raw = gpkgUpdateFeature(path, layer,
                static_cast<long long>(numberArg("fid", 0)), stringArg("featureJson"));
    } else if (operation == "deleteFeature") {
        raw = gpkgDeleteFeature(path, layer,
                static_cast<long long>(numberArg("fid", 0)));
    } else if (operation == "readFeatures") {
        const JsonValue &bbox = args.at("bbox");
        const bool hasBbox = bbox.isObject();
        auto bboxNumber = [&bbox](const char *name) {
            const JsonValue &value = bbox.at(name);
            return value.isNumber() ? value.numVal : std::numeric_limits<double>::quiet_NaN();
        };
        if (hasBbox) {
            const double minLon = bboxNumber("minLon");
            const double minLat = bboxNumber("minLat");
            const double maxLon = bboxNumber("maxLon");
            const double maxLat = bboxNumber("maxLat");
            if (!std::isfinite(minLon) || !std::isfinite(minLat) ||
                !std::isfinite(maxLon) || !std::isfinite(maxLat) ||
                minLon > maxLon || minLat > maxLat || minLon < -180.0 ||
                maxLon > 180.0 || minLat < -90.0 || maxLat > 90.0) {
                return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"bbox 必须是有效的 WGS84 经纬度范围\"}}";
            }
        }
        raw = gpkgReadFeatures(path, layer,
                hasBbox ? bboxNumber("minLon") : nan,
                hasBbox ? bboxNumber("minLat") : nan,
                hasBbox ? bboxNumber("maxLon") : nan,
                hasBbox ? bboxNumber("maxLat") : nan,
                static_cast<int>(numberArg("limit", 0)),
                static_cast<int>(numberArg("offset", 0)));
    } else if (operation == "getFeature") {
        const long long fid = static_cast<long long>(numberArg("fid", 0));
        if (fid <= 0)
            return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"fid 必须为正数\"}}";
        raw = gpkgGetFeature(path, layer, fid);
        if (raw.empty()) {
            GDALDataset *ds = openVector(path, false);
            if (ds == nullptr) raw = errorJson("GeoPackage 打开失败: " + path);
            else if (ds->GetLayerByName(layer.c_str()) == nullptr) {
                GDALClose(ds);
                raw = errorJson("图层不存在: " + layer);
            } else {
                GDALClose(ds);
                return "{\"ok\":true,\"data\":null}";
            }
        }
    } else {
        return "{\"ok\":false,\"error\":{\"code\":\"INVALID_ARGUMENT\",\"message\":\"未知 GeoPackage 操作\"}}";
    }

    if (raw.empty()) {
        const std::string code = !fileExists(path) ? "FILE_NOT_FOUND" : "FILE_OPEN_FAILED";
        return "{\"ok\":false,\"error\":{\"code\":\"" + code +
               "\",\"message\":\"GeoPackage 打开失败\"}}";
    }
    const JsonValue value = parseJson(raw);
    if (value.isArray()) return "{\"ok\":true,\"data\":" + raw + "}";
    if (value.isObject() && value.at("ok").isBool() && !value.at("ok").boolVal) {
        const JsonValue &messageValue = value.at("error");
        const std::string message = messageValue.isString() ? messageValue.strVal : "OGR 操作失败";
        std::string code = "OGR_ERROR";
        if (message.find("path") != std::string::npos || message.find("非法") != std::string::npos)
            code = "INVALID_ARGUMENT";
        else if (message.find("字段已存在") != std::string::npos)
            code = "FIELD_EXISTS";
        else if (message.find("图层已存在") != std::string::npos) code = "LAYER_EXISTS";
        else if (message.find("GeoPackage 已存在") != std::string::npos) code = "FILE_EXISTS";
        else if (message.find("图层不存在") != std::string::npos) code = "LAYER_NOT_FOUND";
        else if (message.find("字段不存在") != std::string::npos) code = "FIELD_NOT_FOUND";
        else if (message.find("要素不存在") != std::string::npos) code = "FEATURE_NOT_FOUND";
        else if (message.find("驱动") != std::string::npos) code = "DRIVER_UNAVAILABLE";
        else if (message.find("GeoPackage 打开失败") != std::string::npos) code = "FILE_OPEN_FAILED";
        else if (message.find("FID") != std::string::npos || message.find("冲突") != std::string::npos)
            code = "FID_CONFLICT";
        else if (message.find("不支持") != std::string::npos || message.find("未实现") != std::string::npos)
            code = "UNSUPPORTED_OPERATION";
        else if (message.find("字段值") != std::string::npos || message.find("base64") != std::string::npos)
            code = "INVALID_FIELD_VALUE";
        else if (message.find("字段") != std::string::npos || message.find("几何类型") != std::string::npos)
            code = "INVALID_SCHEMA";
        else if (message.find("GeoJSON") != std::string::npos || message.find("Feature") != std::string::npos)
            code = "INVALID_GEOJSON";
        std::string escaped;
        jsonEscape(escaped, message);
        if (code == "FILE_OPEN_FAILED" && !fileExists(path)) code = "FILE_NOT_FOUND";
        return "{\"ok\":false,\"error\":{\"code\":\"" + code +
               "\",\"message\":\"" + escaped + "\"}}";
    }
    if (value.isObject()) {
        const JsonValue &ok = value.at("ok");
        if (ok.isBool() && ok.boolVal) {
            if (operation == "createLayer")
                return "{\"ok\":true,\"data\":{\"layer\":" + jsonQuoted(layer) + "}}";
            if (operation == "deleteLayer")
                return "{\"ok\":true,\"data\":{\"layer\":" + jsonQuoted(layer) + ",\"deleted\":true}}";
            if (operation == "createField")
                return "{\"ok\":true,\"data\":{\"layer\":" + jsonQuoted(layer) +
                       ",\"field\":" + jsonQuoted(stringArg("name")) + "}}";
            if (operation == "deleteField")
                return "{\"ok\":true,\"data\":{\"layer\":" + jsonQuoted(layer) +
                       ",\"field\":" + jsonQuoted(stringArg("name")) + ",\"deleted\":true}}";
            if (operation == "updateFeature")
                return "{\"ok\":true,\"data\":{\"fid\":" +
                       std::to_string(static_cast<long long>(numberArg("fid", 0))) +
                       ",\"updated\":true}}";
            if (operation == "deleteFeature")
                return "{\"ok\":true,\"data\":{\"fid\":" +
                       std::to_string(static_cast<long long>(numberArg("fid", 0))) +
                       ",\"deleted\":true}}";
            std::string data = "{";
            bool first = true;
            for (const auto &entry : value.obj) {
                if (entry.first == "ok") continue;
                if (!first) data += ',';
                first = false;
                data += "\"";
                jsonEscape(data, entry.first);
                data += "\":";
                writeJsonValue(data, entry.second);
            }
            data += '}';
            return "{\"ok\":true,\"data\":" + data + "}";
        }
    }
    return "{\"ok\":true,\"data\":" + raw + "}";
}

} // namespace gcbridge
