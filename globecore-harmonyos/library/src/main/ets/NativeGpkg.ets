// @Jin Generic GeoPackage CRUD facade; method names and JSON result contracts match Android.
import gc from 'libglobecore.so';

export interface GpkgBbox {
  minLon: number;
  minLat: number;
  maxLon: number;
  maxLat: number;
}

// @Jin ArkTS forbids untyped object literals, so all dispatcher arguments share this explicit shape.
interface GpkgNativeArgs {
  path: string;
  overwrite?: boolean;
  layer?: string;
  geomType?: string;
  epsg?: number;
  fieldsJson?: string;
  name?: string;
  type?: string;
  width?: number;
  featureJson?: string;
  featureCollectionJson?: string;
  fid?: number;
  bbox?: GpkgBbox | null;
  limit?: number;
  offset?: number;
}

export class NativeGpkg {
  private static invoke(operation: string, args: GpkgNativeArgs): string {
    if (typeof gc.nativeGpkgCall !== 'function') {
      return '{"ok":false,"error":{"code":"LITE_UNSUPPORTED","message":"GeoPackage CRUD 不可用"}}';
    }
    return gc.nativeGpkgCall(operation, JSON.stringify(args));
  }

  /** @Jin Create an empty GeoPackage; overwrite defaults to false. */
  static create(path: string, overwrite: boolean = false): string {
    return NativeGpkg.invoke('create', { path, overwrite });
  }

  /** @Jin Delete the database and SQLite sidecars; deleting a missing file is idempotent. */
  static deleteDatabase(path: string): string {
    return NativeGpkg.invoke('deleteDatabase', { path });
  }

  /** @Jin List layers and their schema. */
  static listLayers(path: string): string {
    return NativeGpkg.invoke('listLayers', { path });
  }

  /** @Jin Read the default QGIS SLD subset for one layer. */
  static layerStyle(path: string, layer: string): string {
    return NativeGpkg.invoke('layerStyle', { path, layer });
  }

  /** @Jin Create a spatial layer or attribute-only table. fieldsJson is an array of field definitions. */
  static createLayer(path: string, layer: string, geomType: string,
    epsg: number = 4326, fieldsJson: string = '[]'): string {
    return NativeGpkg.invoke('createLayer', { path, layer, geomType, epsg, fieldsJson });
  }

  /** @Jin Delete one sublayer without deleting the database. */
  static deleteLayer(path: string, layer: string): string {
    return NativeGpkg.invoke('deleteLayer', { path, layer });
  }

  /** @Jin Add a typed attribute field. */
  static createField(path: string, layer: string, name: string,
    type: string, width: number = 0): string {
    return NativeGpkg.invoke('createField', { path, layer, name, type, width });
  }

  /** @Jin Remove an attribute field. */
  static deleteField(path: string, layer: string, name: string): string {
    return NativeGpkg.invoke('deleteField', { path, layer, name });
  }

  /** @Jin Insert one RFC 7946 GeoJSON Feature. */
  static insertFeature(path: string, layer: string, featureJson: string): string {
    return NativeGpkg.invoke('insertFeature', { path, layer, featureJson });
  }

  /** @Jin Insert a FeatureCollection atomically. */
  static insertFeatures(path: string, layer: string, featureCollectionJson: string): string {
    return NativeGpkg.invoke('insertFeatures', { path, layer, featureCollectionJson });
  }

  /** @Jin Update a feature by FID; input coordinates use WGS84. */
  static updateFeature(path: string, layer: string, fid: number, featureJson: string): string {
    return NativeGpkg.invoke('updateFeature', { path, layer, fid, featureJson });
  }

  /** @Jin Delete one feature by FID. */
  static deleteFeature(path: string, layer: string, fid: number): string {
    return NativeGpkg.invoke('deleteFeature', { path, layer, fid });
  }

  /** @Jin Read features in an optional WGS84 bbox with limit/offset pagination. */
  static readFeatures(path: string, layer: string, bbox: GpkgBbox | null = null,
    limit: number = 0, offset: number = 0): string {
    return NativeGpkg.invoke('readFeatures', { path, layer, bbox, limit, offset });
  }

  /** @Jin Read one feature; a missing FID returns ok=true,data=null. */
  static getFeature(path: string, layer: string, fid: number): string {
    return NativeGpkg.invoke('getFeature', { path, layer, fid });
  }
}
