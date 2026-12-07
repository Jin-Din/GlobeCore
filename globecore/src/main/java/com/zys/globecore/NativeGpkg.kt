package com.zys.globecore

/** @Jin WGS84 bounding box used by the cross-platform GeoPackage facade. */
data class GpkgBbox(
    val minLon: Double,
    val minLat: Double,
    val maxLon: Double,
    val maxLat: Double,
)

/**
 * @Jin Generic GeoPackage CRUD facade. Results are JSON strings using
 * {ok:true,data:...} or {ok:false,error:{code,message}} on Android and Harmony.
 */
object NativeGpkg {
    init {
        System.loadLibrary("globecore")
    }

    private external fun call(operation: String, argsJson: String): String

    private fun quote(value: String): String = buildString {
        append('"')
        value.forEach { ch ->
            when (ch) {
                '"' -> append("\\\"")
                '\\' -> append("\\\\")
                '\b' -> append("\\b")
                '\u000c' -> append("\\f")
                '\n' -> append("\\n")
                '\r' -> append("\\r")
                '\t' -> append("\\t")
                else -> if (ch.code < 0x20) append("\\u%04x".format(ch.code)) else append(ch)
            }
        }
        append('"')
    }

    private fun args(vararg values: Pair<String, String?>): String = buildString {
        append('{')
        values.forEachIndexed { index, (key, value) ->
            if (index > 0) append(',')
            append(quote(key)).append(':').append(value ?: "null")
        }
        append('}')
    }

    private fun s(value: String) = quote(value)

    /** @Jin Create a GeoPackage; overwrite is explicit and defaults to false. */
    fun create(path: String, overwrite: Boolean = false): String =
        call("create", args("path" to s(path), "overwrite" to overwrite.toString()))

    /** @Jin Delete the database and SQLite WAL/SHM sidecars; deleting a missing file is idempotent. */
    fun deleteDatabase(path: String): String = call("deleteDatabase", args("path" to s(path)))

    /** @Jin List layers and their schema; a valid empty database returns data=[]. */
    fun listLayers(path: String): String = call("listLayers", args("path" to s(path)))

    /** @Jin Read the default QGIS SLD subset for one layer. */
    fun layerStyle(path: String, layer: String): String =
        call("layerStyle", args("path" to s(path), "layer" to s(layer)))

    /** @Jin Create a spatial layer or an attribute-only table. fieldsJson is an array of field definitions. */
    fun createLayer(
        path: String,
        layer: String,
        geomType: String,
        epsg: Int = 4326,
        fieldsJson: String = "[]",
    ): String = call("createLayer", args(
        "path" to s(path), "layer" to s(layer), "geomType" to s(geomType),
        "epsg" to epsg.toString(), "fieldsJson" to s(fieldsJson),
    ))

    /** @Jin Delete a layer without deleting the GeoPackage itself. */
    fun deleteLayer(path: String, layer: String): String =
        call("deleteLayer", args("path" to s(path), "layer" to s(layer)))

    /** @Jin Add a typed attribute field. */
    fun createField(path: String, layer: String, name: String, type: String, width: Int = 0): String =
        call("createField", args(
            "path" to s(path), "layer" to s(layer), "name" to s(name),
            "type" to s(type), "width" to width.toString(),
        ))

    /** @Jin Remove an attribute field. */
    fun deleteField(path: String, layer: String, name: String): String =
        call("deleteField", args("path" to s(path), "layer" to s(layer), "name" to s(name)))

    /** @Jin Insert one RFC 7946 GeoJSON Feature. */
    fun insertFeature(path: String, layer: String, featureJson: String): String =
        call("insertFeature", args(
            "path" to s(path), "layer" to s(layer), "featureJson" to s(featureJson),
        ))

    /** @Jin Insert a FeatureCollection atomically; any failed feature rolls back the batch. */
    fun insertFeatures(path: String, layer: String, featureCollectionJson: String): String =
        call("insertFeatures", args(
            "path" to s(path), "layer" to s(layer),
            "featureCollectionJson" to s(featureCollectionJson),
        ))

    /** @Jin Update an existing feature by FID. Input coordinates use WGS84. */
    fun updateFeature(path: String, layer: String, fid: Long, featureJson: String): String =
        call("updateFeature", args(
            "path" to s(path), "layer" to s(layer), "fid" to fid.toString(),
            "featureJson" to s(featureJson),
        ))

    /** @Jin Delete a feature by FID. */
    fun deleteFeature(path: String, layer: String, fid: Long): String =
        call("deleteFeature", args("path" to s(path), "layer" to s(layer), "fid" to fid.toString()))

    /** @Jin Read features in an optional WGS84 bbox with limit/offset pagination. */
    fun readFeatures(
        path: String,
        layer: String,
        bbox: GpkgBbox? = null,
        limit: Int = 0,
        offset: Int = 0,
    ): String {
        val bboxJson = bbox?.let {
            "{\"minLon\":${it.minLon},\"minLat\":${it.minLat}," +
                "\"maxLon\":${it.maxLon},\"maxLat\":${it.maxLat}}"
        }
        return call("readFeatures", args(
            "path" to s(path), "layer" to s(layer), "bbox" to bboxJson,
            "limit" to limit.toString(), "offset" to offset.toString(),
        ))
    }

    /** @Jin Read one feature; a missing FID is a successful response with data=null. */
    fun getFeature(path: String, layer: String, fid: Long): String =
        call("getFeature", args("path" to s(path), "layer" to s(layer), "fid" to fid.toString()))
}
