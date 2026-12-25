// Interactive 3D Cloth Vertex Paint controller for ViceCloth Mesh Cloth.
// Paints Move (green), Fixed (red), and Ignore (grey) attributes directly on 3D mesh vertices
// with a translucent surface brush disc, hover highlight preview, proxy wireframe, and undo stack.
import * as THREE from "three";
import { PAINT_ATTR, autoPaintClothMesh, buildClothProxyMesh } from "./physics.js";

const COLOR_IGNORE = new THREE.Color(0x564e66);
const COLOR_MOVE = new THREE.Color(0x28e858);
const COLOR_FIXED = new THREE.Color(0xff384c);
const COLOR_BRUSH = new THREE.Color(0xffe047);

function makePointCircleTex() {
  const c = document.createElement("canvas");
  c.width = c.height = 64;
  const g = c.getContext("2d");
  g.beginPath();
  g.arc(32, 32, 24, 0, Math.PI * 2);
  g.fillStyle = "#ffffff";
  g.fill();
  g.lineWidth = 6;
  g.strokeStyle = "#161120";
  g.stroke();
  return new THREE.CanvasTexture(c);
}

export class ClothPainter {
  constructor(viewer, { onChange, onExit } = {}) {
    this.viewer = viewer;
    this.onChange = onChange || (() => {});
    this.onExit = onExit || (() => {});

    this.active = false;
    this.mesh = null;
    this.meshName = "";
    this.attrs = null; // Uint8Array(vertCount)
    this.reduction = { simpleDistance: 0.04, shapeDistance: 0.06, maxProxyNodes: 24 };
    this.undoStack = [];

    // Paint HUD settings
    this.paintAttr = PAINT_ATTR.MOVE;
    this.drawPointSize = 0.022;
    this.brushSize = 0.065;
    this.showShape = true;
    this.backfaceCulling = true;
    this.zTest = false;

    this._painting = false;
    this._hoverPoint = null;
    this._hoverNormal = new THREE.Vector3(0, 1, 0);
    this._strokeDirty = false;
    this._ray = new THREE.Raycaster();
    this._ndc = new THREE.Vector2();
    this._pointTex = typeof document !== "undefined" ? makePointCircleTex() : null;

    this.group = new THREE.Group();
    this.group.name = "ViceClothPaintOverlay";
    this.group.renderOrder = 30;
    this.group.visible = false;
    this.viewer?.scene?.add(this.group);

    this.pointsObj = null;
    this.wireObj = null;
    this.brushDisc = null;
    this._buildBrushDisc();
    this._bindDom();
  }

  _buildBrushDisc() {
    const geo = new THREE.CircleGeometry(1, 32);
    const mat = new THREE.MeshBasicMaterial({
      color: 0x3b82f6,
      transparent: true,
      opacity: 0.36,
      side: THREE.DoubleSide,
      depthTest: false,
      depthWrite: false,
    });
    const ringGeo = new THREE.RingGeometry(0.92, 1.0, 32);
    const ringMat = new THREE.MeshBasicMaterial({
      color: 0x93c5fd,
      transparent: true,
      opacity: 0.85,
      side: THREE.DoubleSide,
      depthTest: false,
      depthWrite: false,
    });
    const disc = new THREE.Mesh(geo, mat);
    disc.add(new THREE.Mesh(ringGeo, ringMat));
    disc.renderOrder = 35;
    disc.visible = false;
    this.brushDisc = disc;
    this.group.add(disc);
  }

  _bindDom() {
    const el = this.viewer?.renderer?.domElement;
    if (!el) return;
    this._onDown = (e) => {
      if (!this.active || e.button !== 0 || e.altKey) return;
      const hit = this._raycast(e);
      if (!hit) return;
      e.preventDefault();
      e.stopPropagation();
      this._pushUndo();
      this._painting = true;
      this._strokeDirty = false;
      if (this.viewer.controls) this.viewer.controls.enabled = false;
      this._updateBrush(hit);
      this._applyBrush(hit.point, hit.normal);
    };
    this._onMove = (e) => {
      if (!this.active) return;
      const hit = this._raycast(e);
      if (hit) {
        this._updateBrush(hit);
        if (this._painting) {
          this._applyBrush(hit.point, hit.normal);
        } else {
          this._refreshPointColors();
        }
      } else {
        this._hoverPoint = null;
        if (this.brushDisc) this.brushDisc.visible = false;
        this._refreshPointColors();
      }
    };
    this._onUp = () => {
      if (!this.active || !this._painting) return;
      this._painting = false;
      if (this.viewer.controls) this.viewer.controls.enabled = true;
      if (this._strokeDirty) {
        this._rebuildWireframe();
        this.onChange(this.meshName, this.attrs);
      }
    };
    el.addEventListener("pointerdown", this._onDown, { capture: true });
    window.addEventListener("pointermove", this._onMove);
    window.addEventListener("pointerup", this._onUp);
  }

  _raycast(e) {
    if (!this.mesh || !this.viewer?.camera || !this.viewer?.renderer) return null;
    const rect = this.viewer.renderer.domElement.getBoundingClientRect();
    this._ndc.set(
      ((e.clientX - rect.left) / Math.max(1, rect.width)) * 2 - 1,
      -((e.clientY - rect.top) / Math.max(1, rect.height)) * 2 + 1,
    );
    this._ray.setFromCamera(this._ndc, this.viewer.camera);
    const hits = this._ray.intersectObject(this.mesh, false);
    if (!hits.length) return null;
    const h = hits[0];
    const normal = h.face
      ? h.face.normal.clone().transformDirection(this.mesh.matrixWorld).normalize()
      : new THREE.Vector3(0, 0, 1);
    return { point: h.point.clone(), normal };
  }

  _updateBrush(hit) {
    this._hoverPoint = hit.point;
    this._hoverNormal.copy(hit.normal);
    if (this.brushDisc) {
      this.brushDisc.visible = true;
      this.brushDisc.position.copy(hit.point).addScaledVector(hit.normal, 0.004);
      this.brushDisc.quaternion.setFromUnitVectors(new THREE.Vector3(0, 0, 1), hit.normal);
      this.brushDisc.scale.setScalar(this.brushSize);
    }
  }

  _pushUndo() {
    if (!this.attrs) return;
    this.undoStack.push(new Uint8Array(this.attrs));
    if (this.undoStack.length > 30) this.undoStack.shift();
  }

  _worldPositions() {
    if (!this.mesh?.geometry?.attributes?.position) return null;
    this.mesh.updateMatrixWorld(true);
    const P = this.mesh.geometry.attributes.position;
    const N = this.mesh.geometry.attributes.normal;
    const n = P.count;
    const pos = new Float32Array(n * 3);
    const nrm = N ? new Float32Array(n * 3) : null;
    const v = new THREE.Vector3();
    const nm = new THREE.Matrix3().getNormalMatrix(this.mesh.matrixWorld);
    for (let i = 0; i < n; i++) {
      v.fromBufferAttribute(P, i).applyMatrix4(this.mesh.matrixWorld).toArray(pos, i * 3);
      if (N) v.fromBufferAttribute(N, i).applyMatrix3(nm).normalize().toArray(nrm, i * 3);
    }
    return { pos, nrm, count: n };
  }

  _applyBrush(center, brushNormal) {
    if (!this.mesh || !this.attrs || !this._cachedWorld) return;
    const { pos, nrm, count } = this._cachedWorld;
    const r2 = this.brushSize * this.brushSize;
    const camPos = this.viewer.camera.position;
    let changed = false;
    for (let i = 0; i < count; i++) {
      const dx = pos[i * 3] - center.x;
      const dy = pos[i * 3 + 1] - center.y;
      const dz = pos[i * 3 + 2] - center.z;
      if (dx * dx + dy * dy + dz * dz > r2) continue;
      if (this.backfaceCulling && nrm) {
        const vx = camPos.x - pos[i * 3];
        const vy = camPos.y - pos[i * 3 + 1];
        const vz = camPos.z - pos[i * 3 + 2];
        const frontDot = nrm[i * 3] * vx + nrm[i * 3 + 1] * vy + nrm[i * 3 + 2] * vz;
        const alignDot = nrm[i * 3] * brushNormal.x + nrm[i * 3 + 1] * brushNormal.y + nrm[i * 3 + 2] * brushNormal.z;
        if (frontDot < -0.05 && alignDot < 0.0) continue;
      }
      if (this.attrs[i] !== this.paintAttr) {
        this.attrs[i] = this.paintAttr;
        changed = true;
      }
    }
    if (changed) {
      this._strokeDirty = true;
      this._refreshPointColors();
    }
  }

  _refreshPointColors() {
    if (!this.pointsObj || !this.attrs || !this._cachedWorld) return;
    const colAttr = this.pointsObj.geometry.attributes.color;
    const { pos, count } = this._cachedWorld;
    const hp = this._hoverPoint;
    const r2 = this.brushSize * this.brushSize;
    for (let i = 0; i < count; i++) {
      let c = COLOR_IGNORE;
      const a = this.attrs[i];
      if (a === PAINT_ATTR.MOVE) c = COLOR_MOVE;
      else if (a === PAINT_ATTR.FIXED) c = COLOR_FIXED;
      if (hp) {
        const dx = pos[i * 3] - hp.x;
        const dy = pos[i * 3 + 1] - hp.y;
        const dz = pos[i * 3 + 2] - hp.z;
        if (dx * dx + dy * dy + dz * dz <= r2) c = COLOR_BRUSH;
      }
      colAttr.setXYZ(i, c.r, c.g, c.b);
    }
    colAttr.needsUpdate = true;
  }

  _rebuildPoints() {
    if (this.pointsObj) {
      this.group.remove(this.pointsObj);
      this.pointsObj.geometry.dispose();
      this.pointsObj.material.dispose();
      this.pointsObj = null;
    }
    this._cachedWorld = this._worldPositions();
    if (!this._cachedWorld) return;
    const { pos, count } = this._cachedWorld;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(pos, 3));
    geo.setAttribute("color", new THREE.BufferAttribute(new Float32Array(count * 3), 3));
    const mat = new THREE.PointsMaterial({
      size: this.drawPointSize,
      sizeAttenuation: true,
      vertexColors: true,
      map: this._pointTex,
      alphaTest: 0.35,
      transparent: true,
      depthTest: this.zTest,
      depthWrite: false,
    });
    this.pointsObj = new THREE.Points(geo, mat);
    this.pointsObj.renderOrder = 32;
    this.pointsObj.frustumCulled = false;
    this.group.add(this.pointsObj);
    this._refreshPointColors();
  }

  _rebuildWireframe() {
    if (this.wireObj) {
      this.group.remove(this.wireObj);
      this.wireObj.geometry.dispose();
      this.wireObj.material.dispose();
      this.wireObj = null;
    }
    if (!this.showShape || !this.mesh || !this.attrs) return;
    const proxy = buildClothProxyMesh(this.mesh, this.attrs, this.reduction, null);
    if (!proxy || !proxy.distanceEdges.length) return;
    const pts = [];
    for (const [a, b] of proxy.distanceEdges) {
      const na = proxy.nodes[a];
      const nb = proxy.nodes[b];
      if (!na || !nb) continue;
      pts.push(na.pos[0], na.pos[1], na.pos[2], nb.pos[0], nb.pos[1], nb.pos[2]);
    }
    if (!pts.length) return;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.Float32BufferAttribute(pts, 3));
    const mat = new THREE.LineBasicMaterial({
      color: 0xd9f99d,
      transparent: true,
      opacity: 0.72,
      depthTest: this.zTest,
    });
    this.wireObj = new THREE.LineSegments(geo, mat);
    this.wireObj.renderOrder = 31;
    this.wireObj.frustumCulled = false;
    this.group.add(this.wireObj);
  }

  start(mesh, existingAttrs, reduction = null) {
    if (!mesh?.geometry?.attributes?.position) return false;
    this.mesh = mesh;
    this.meshName = mesh.name || "mesh";
    const count = mesh.geometry.attributes.position.count;
    this.attrs = existingAttrs instanceof Uint8Array && existingAttrs.length === count
      ? new Uint8Array(existingAttrs)
      : new Uint8Array(count);
    if (reduction) this.reduction = { ...this.reduction, ...reduction };
    this.undoStack = [];
    this.active = true;
    this.group.visible = true;
    this._rebuildPoints();
    this._rebuildWireframe();
    return true;
  }

  stop() {
    if (!this.active) return;
    this.active = false;
    this._painting = false;
    this._hoverPoint = null;
    if (this.viewer?.controls) this.viewer.controls.enabled = true;
    if (this.brushDisc) this.brushDisc.visible = false;
    this.group.visible = false;
    this.onExit();
  }

  setSettings({ drawPointSize, brushSize, showShape, backfaceCulling, zTest, paintAttr, reduction } = {}) {
    if (Number.isFinite(drawPointSize)) {
      this.drawPointSize = THREE.MathUtils.clamp(drawPointSize, 0.005, 0.08);
      if (this.pointsObj) this.pointsObj.material.size = this.drawPointSize;
    }
    if (Number.isFinite(brushSize)) {
      this.brushSize = THREE.MathUtils.clamp(brushSize, 0.01, 0.30);
      if (this.brushDisc) this.brushDisc.scale.setScalar(this.brushSize);
    }
    if (typeof showShape === "boolean") {
      this.showShape = showShape;
      this._rebuildWireframe();
    }
    if (typeof backfaceCulling === "boolean") this.backfaceCulling = backfaceCulling;
    if (typeof zTest === "boolean") {
      this.zTest = zTest;
      if (this.pointsObj) this.pointsObj.material.depthTest = zTest;
      if (this.wireObj) this.wireObj.material.depthTest = zTest;
    }
    if (paintAttr !== undefined) this.paintAttr = paintAttr;
    if (reduction) {
      this.reduction = { ...this.reduction, ...reduction };
      this._rebuildWireframe();
    }
  }

  autoSeam(fixedRatio = 0.22) {
    if (!this.mesh) return;
    this._pushUndo();
    this.attrs = autoPaintClothMesh(this.mesh, { fixedTopFraction: fixedRatio });
    this._refreshPointColors();
    this._rebuildWireframe();
    this.onChange(this.meshName, this.attrs);
  }

  fillAll(attr) {
    if (!this.attrs) return;
    this._pushUndo();
    this.attrs.fill(attr);
    this._refreshPointColors();
    this._rebuildWireframe();
    this.onChange(this.meshName, this.attrs);
  }

  applyPaintMapImage(image) {
    if (!this.mesh || !this.attrs || !image) return false;
    const uv = this.mesh.geometry?.attributes?.uv;
    if (!uv) return false;
    const c = document.createElement("canvas");
    c.width = image.width || 256;
    c.height = image.height || 256;
    const g = c.getContext("2d", { willReadFrequently: true });
    g.drawImage(image, 0, 0, c.width, c.height);
    const data = g.getImageData(0, 0, c.width, c.height).data;
    this._pushUndo();
    for (let i = 0; i < this.attrs.length; i++) {
      const u = ((uv.getX(i) % 1) + 1) % 1;
      const v = 1 - (((uv.getY(i) % 1) + 1) % 1);
      const px = Math.min(c.width - 1, Math.max(0, Math.floor(u * c.width)));
      const py = Math.min(c.height - 1, Math.max(0, Math.floor(v * c.height)));
      const o = (py * c.width + px) * 4;
      const r = data[o], gr = data[o + 1];
      if (r >= 128 && r > gr) this.attrs[i] = PAINT_ATTR.FIXED;
      else if (gr >= 128) this.attrs[i] = PAINT_ATTR.MOVE;
      else this.attrs[i] = PAINT_ATTR.IGNORE;
    }
    this._refreshPointColors();
    this._rebuildWireframe();
    this.onChange(this.meshName, this.attrs);
    return true;
  }

  undo() {
    if (!this.undoStack.length || !this.attrs) return false;
    this.attrs = this.undoStack.pop();
    this._refreshPointColors();
    this._rebuildWireframe();
    this.onChange(this.meshName, this.attrs);
    return true;
  }

  stats() {
    if (!this.attrs) return { move: 0, fixed: 0, ignore: 0, total: 0 };
    let move = 0, fixed = 0, ignore = 0;
    for (let i = 0; i < this.attrs.length; i++) {
      if (this.attrs[i] === PAINT_ATTR.MOVE) move++;
      else if (this.attrs[i] === PAINT_ATTR.FIXED) fixed++;
      else ignore++;
    }
    return { move, fixed, ignore, total: this.attrs.length };
  }

  dispose() {
    this.stop();
    const el = this.viewer?.renderer?.domElement;
    if (el && this._onDown) el.removeEventListener("pointerdown", this._onDown, { capture: true });
    if (this._onMove) window.removeEventListener("pointermove", this._onMove);
    if (this._onUp) window.removeEventListener("pointerup", this._onUp);
    this.viewer?.scene?.remove(this.group);
  }
}
