// The 3D view: the original model, the fitted one, the game skeleton for comparison, and bone markers.
import * as THREE from "three";
import { OrbitControls } from "three/addons/controls/OrbitControls.js";
import { TransformControls } from "three/addons/controls/TransformControls.js";
import { RoomEnvironment } from "three/addons/environments/RoomEnvironment.js";
import { rest } from "./skeleton.js";
import { gameMaterial } from "./look.js";

// A text label that always faces the camera: TEXT in COLOR, about 0.1 m tall in the scene.
function label(text, color) {
  const c = document.createElement("canvas");
  c.width = 256;
  c.height = 64;
  const g = c.getContext("2d");
  g.font = "600 34px Segoe UI, sans-serif";
  g.textBaseline = "middle";
  g.shadowColor = "rgba(23, 18, 31, .8)";
  g.shadowBlur = 6;
  g.fillStyle = color;
  g.fillText(text, 8, 32);
  const t = new THREE.CanvasTexture(c);
  t.colorSpace = THREE.SRGBColorSpace;
  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: t, depthTest: false, transparent: true }));
  sprite.scale.set(0.4, 0.1, 1);
  sprite.center.set(0, 0.5);
  sprite.renderOrder = 12;
  return sprite;
}

// A round dot with a dark edge, for the joints.
function dotTexture() {
  const c = document.createElement("canvas");
  c.width = c.height = 64;
  const g = c.getContext("2d");
  g.beginPath();
  g.arc(32, 32, 26, 0, Math.PI * 2);
  g.fillStyle = "#fff";
  g.fill();
  g.lineWidth = 8;
  g.strokeStyle = "#17121f";
  g.stroke();
  return new THREE.CanvasTexture(c);
}

export function lineMaterial(color, opacity) {
  return new THREE.LineBasicMaterial({ color, transparent: true, opacity, depthTest: false });
}

const RIG_PANEL = 280; // how much of the view's left side the rigging panel covers, in pixels (index.html)

export class Viewer {
  constructor(container) {
    this.container = container;
    const r = (this.renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true, preserveDrawingBuffer: true }));
    r.setClearColor(0, 0); // the sunset behind the models is the page's (#scene)
    r.setPixelRatio(Math.min(window.devicePixelRatio, 2));
    r.outputColorSpace = THREE.SRGBColorSpace;
    r.toneMapping = THREE.NeutralToneMapping; // ACES washes colours out
    r.toneMappingExposure = 1.0;
    container.appendChild(r.domElement);

    const scene = (this.scene = new THREE.Scene());
    const pmrem = new THREE.PMREMGenerator(r);
    scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
    scene.environmentIntensity = 0.6;
    scene.add(new THREE.HemisphereLight(0xffffff, 0x3a3d46, 0.5));
    const key = new THREE.DirectionalLight(0xffffff, 1.4);
    key.position.set(1.5, 3, 4);
    scene.add(key);
    // Rim lights from behind: pink on the left, aqua on the right. Off (L) for neutral light to judge colors.
    this.rims = [new THREE.DirectionalLight(0xff6a98, 1.5), new THREE.DirectionalLight(0x5fd6cc, 1.3)];
    this.rims[0].position.set(-3, 2, -2.5);
    this.rims[1].position.set(3, 1.5, -2.5);
    scene.add(...this.rims);

    this.camera = new THREE.PerspectiveCamera(35, 1, 0.01, 500);
    this.controls = new OrbitControls(this.camera, r.domElement);
    this.controls.enableDamping = true;
    this.controls.addEventListener("start", () => (this.flight = null)); // turning the view by hand stops a flight
    // How big what's shown is, in metres: the view, the floor and the spacing follow it.
    this.size = { height: 1.83, half: 0.9 };

    this.floorY = -1.04;
    this.grid = new THREE.GridHelper(12, 24, 0xffb79a, 0xffb79a);
    this.grid.material.transparent = true;
    this.grid.material.opacity = 0.16;
    scene.add(this.grid);

    this.originalHolder = new THREE.Group();
    this.fittedHolder = new THREE.Group();
    scene.add(this.originalHolder, this.fittedHolder);

    this.gameLines = null;
    this.fittedLines = null;
    this.physicsOverlay = null;
    this._physOverlayItems = [];
    this._physLinkLines = null;
    this._physOverlayOpts = { showColliders: false, showLinks: false, selectedColliderId: "" };
    this.showGame = false;
    this.showBones = true;
    this.mode = "both";
    this.gameLook = true;
    this.looks = new Map();

    const dot = (color) => {
      const m = new THREE.Mesh(new THREE.SphereGeometry(0.018, 16, 12), new THREE.MeshBasicMaterial({ color, depthTest: false }));
      m.renderOrder = 10;
      m.visible = false;
      scene.add(m);
      return m;
    };
    // Every joint as a dot to click, and the arrows that move the one picked (see setPlacing).
    this.joints = new THREE.Points(
      new THREE.BufferGeometry(),
      new THREE.PointsMaterial({ size: 11, sizeAttenuation: false, map: dotTexture(), vertexColors: true, transparent: true, depthTest: false }),
    );
    this.joints.renderOrder = 9;
    this.joints.frustumCulled = false;
    this.joints.visible = false;
    scene.add(this.joints);
    this.handle = new THREE.Object3D();
    scene.add(this.handle);
    this.gizmo = new TransformControls(this.camera, r.domElement);
    this.gizmo.setMode("translate");
    this.gizmo.setSize(0.8);
    this.gizmo.getHelper().renderOrder = 20;
    scene.add(this.gizmo.getHelper());
    this.gizmo.addEventListener("dragging-changed", (e) => {
      this.controls.enabled = !e.value;
      if (e.value) this.flight = null;
      else if (this.placing) this.placing.onMoved(this.handlePlace());
    });
    this.gizmo.addEventListener("objectChange", () => this.placing && this.placing.onMoving(this.handlePlace()));
    this.setupPicking(r.domElement);

    this.markOriginal = dot(0xffbf8f);
    this.markFitted = dot(0xffbf8f);
    this.markBone = { original: null, fitted: null };

    this.tickers = [];
    this.clock = new THREE.Clock();
    new ResizeObserver(() => this.resize()).observe(container);
    this.resize();
    this.frame();
    r.setAnimationLoop(() => this.render());
  }

  // Pink and aqua rim lights on, or off for neutral light.
  setNeon(on) {
    for (const r of this.rims) r.visible = on;
  }

  resize() {
    const w = Math.max(1, this.container.clientWidth);
    const h = Math.max(1, this.container.clientHeight);
    this.renderer.setSize(w, h, false);
    this.camera.aspect = w / h;
    // The rigging and textures panels cover the left of the view: the model stands in the middle of the rest.
    const side = this.rigging ? RIG_PANEL : this.side || 0;
    this.covered = side ? Math.min(side, w / 2) / w : 0;
    if (this.covered) this.camera.setViewOffset(w, h, (-this.covered * w) / 2, 0, w, h);
    else this.camera.clearViewOffset();
    this.camera.updateProjectionMatrix();
  }

  setFloor(y) {
    this.floorY = y;
    this.grid.position.y = y;
  }

  // Fast: fewer pixels than the screen has.
  setFast(on) {
    this.renderer.setPixelRatio(on ? 0.6 : Math.min(window.devicePixelRatio, 2));
  }

  // HEIGHT and HALF its width of what's shown, in metres.
  setSize(height, half) {
    this.size = { height: Math.max(0.01, height || 1.83), half: Math.max(0.005, half || 0.9) };
    const h = this.size.height;
    // The floor's squares are 25 cm for a person, and grow or shrink by whole tens with the model.
    this.grid.scale.setScalar(10 ** Math.round(Math.log10(Math.max(h, this.size.half) / 1.83)));
    this.camera.near = Math.min(0.01, h / 180);
    this.camera.updateProjectionMatrix();
    this.controls.minDistance = h / 100;
    this.layout();
  }

  // How far apart the two models stand from the middle.
  get apart() {
    return Math.max(this.size.half * 1.1, this.size.height * 0.2);
  }

  frame() {
    const both = !!(!this.rigging && this.mode === "both" && this.originalHolder.children.length && this.fittedHolder.children.length);
    this.flight = null;
    const { height, half } = this.size;
    const target = new THREE.Vector3(0, this.floorY + height * 0.52, 0);
    const tan = Math.tan(THREE.MathUtils.degToRad(this.camera.fov / 2));
    // Room for the ruler too, which stands to the right of the fitted model with its labels.
    const k = height / 1.83, ruler = this.ruler && this.ruler.visible ? Math.min(0.55 * k, half + 0.05 * k) + 0.36 * k : 0;
    const wide = both ? this.apart + Math.max(half * 1.05, ruler) : Math.max(half * 1.1, ruler);
    const far = Math.max((height * 0.62) / tan, wide / (tan * this.camera.aspect * (1 - this.covered))) + half * 0.5;
    this.controls.target.copy(target);
    this.camera.position.set(0, target.y + height * 0.08, far);
    this.controls.update();
  }

  // Flies the camera to a joint: P in the scene, NEAR how much of the model to show around it (share of its height).
  focus(p, near) {
    const tan = Math.tan(THREE.MathUtils.degToRad(this.camera.fov / 2));
    const dir = this.camera.position.clone().sub(this.controls.target);
    if (dir.lengthSq() < 1e-12) dir.set(0, 0, 1);
    const far = Math.max((this.size.height * near) / 2 / tan, this.camera.near * 6);
    this.flight = {
      t: 0,
      from: [this.controls.target.clone(), this.camera.position.clone()],
      to: [p.clone(), p.clone().addScaledVector(dir.normalize(), far)],
    };
  }

  // A joint of the fitted model (game bone name) or, when that isn't shown, of the original: where it is in the scene.
  jointPlace(originalBone, fittedName) {
    const f = this.fittedHolder.visible && this.fitted && this.fitted.bones.get(fittedName);
    const o = f || (this.originalHolder.visible && originalBone);
    if (!o) return null;
    o.updateWorldMatrix(true, false);
    return o.getWorldPosition(new THREE.Vector3());
  }

  // ---------- placing joints by hand ----------
  // PLACING: null, or { joints: [{ id, name, color }], onPick(id), onMoving(p), onMoved(p) } with places in the fitted
  // model's own space. SELECTED: the id the arrows sit on.
  setPlacing(placing, selected) {
    this.placing = placing;
    this.picked = placing && placing.joints.find((j) => j.id === selected);
    this.gizmo.detach();
    this.joints.visible = !!placing;
    if (!placing) return;
    const n = placing.joints.length;
    const color = new THREE.Color();
    const colors = new Float32Array(n * 3);
    placing.joints.forEach((j, i) => color.set(j === this.picked ? 0xffffff : j.color).toArray(colors, i * 3));
    this.joints.geometry.dispose();
    this.joints.geometry = new THREE.BufferGeometry()
      .setAttribute("position", new THREE.BufferAttribute(new Float32Array(n * 3), 3))
      .setAttribute("color", new THREE.BufferAttribute(colors, 3));
    this.followJoints();
    const at = this.picked && this.jointPlace(null, this.picked.name);
    if (!at) return;
    this.handle.position.copy(at);
    this.gizmo.attach(this.handle);
  }

  followJoints() {
    const attr = this.joints.geometry.attributes.position;
    const v = new THREE.Vector3();
    this.placing.joints.forEach((j, i) => {
      const b = this.fitted && this.fitted.bones.get(j.name);
      if (j === this.picked && this.gizmo.dragging) this.handle.position.toArray(attr.array, i * 3);
      else if (b) b.getWorldPosition(v).toArray(attr.array, i * 3);
    });
    attr.needsUpdate = true;
  }

  handlePlace() {
    return this.handle.position.clone().sub(this.fittedHolder.position);
  }

  // Moves the arrows to P, in the fitted model's own space.
  setHandle(p) {
    this.handle.position.copy(p).add(this.fittedHolder.position);
  }

  // Clicking (not dragging) a joint's dot picks it.
  setupPicking(el) {
    let down = null;
    const nearest = (e) => {
      const box = el.getBoundingClientRect();
      const v = new THREE.Vector3();
      let best = null;
      const at = this.joints.geometry.attributes.position;
      this.placing.joints.forEach((j, i) => {
        v.fromBufferAttribute(at, i).project(this.camera);
        if (v.z > 1) return;
        const d = Math.hypot((v.x * 0.5 + 0.5) * box.width + box.left - e.clientX, (0.5 - v.y * 0.5) * box.height + box.top - e.clientY);
        if (d < 18 && (!best || d < best.d)) best = { j, d };
      });
      return best && best.j;
    };
    const ready = () => this.placing && this.fittedHolder.visible;
    // A press on an arrow moves the joint and nothing else: keep it from turning the view as well.
    this.container.addEventListener("pointerdown", () => ready() && this.gizmo.axis && (this.controls.enabled = false), true);
    window.addEventListener("pointerup", () => (this.controls.enabled = true));
    el.addEventListener("pointerdown", (e) => (down = ready() && e.button === 0 && !this.gizmo.axis ? [e.clientX, e.clientY] : null));
    el.addEventListener("pointerup", (e) => {
      if (!down || !ready() || Math.hypot(e.clientX - down[0], e.clientY - down[1]) > 4) return;
      const j = nearest(e);
      if (j) this.placing.onPick(j.id);
    });
    el.addEventListener("pointermove", (e) => {
      if (e.buttons || !this.container) return;
      const j = ready() && !this.gizmo.axis ? nearest(e) : null;
      el.style.cursor = j ? "pointer" : "";
      el.title = j ? j.label : "";
    });
  }

  // The models with the looks they get in the game, or with everything their file says.
  setGameLook(on) {
    this.gameLook = on;
  }

  // A panel covers PX pixels of the view's left side.
  setSide(px) {
    this.side = px;
    this.resize();
  }

  // Lights up the parts with the material called NAME, or none (null).
  setFlash(name) {
    this.flash = name;
  }

  // The models keep their own materials (the export needs them); the game's look is only put on to draw.
  draw() {
    const worn = [];
    if (this.gameLook) {
      for (const holder of [this.originalHolder, this.fittedHolder]) {
        if (!holder.visible) continue;
        holder.traverse((o) => {
          if (!o.isMesh || !o.material) return;
          worn.push([o, o.material]);
          o.material = Array.isArray(o.material) ? o.material.map((m) => this.lookOf(m, o.name)) : this.lookOf(o.material, o.name);
        });
      }
    }
    const lit = new Map();
    if (this.flash !== null && this.flash !== undefined)
      for (const holder of [this.originalHolder, this.fittedHolder])
        holder.traverse((o) => {
          if (!o.isMesh) return;
          for (const m of [].concat(o.material)) if (m?.emissive && m.name === this.flash && !lit.has(m)) lit.set(m, [m.emissive.getHex(), m.emissiveIntensity]);
        });
    for (const m of lit.keys()) m.emissive.setHex(0xff7aa2), (m.emissiveIntensity = 0.35);
    try {
      this.renderer.render(this.scene, this.camera);
    } finally {
      for (const [m, [hex, k]] of lit) m.emissive.setHex(hex), (m.emissiveIntensity = k);
      for (const [o, m] of worn) o.material = m;
    }
  }

  lookOf(m, meshName) {
    if (!m) return m;
    const key = `${m.uuid} ${meshName}`;
    let look = this.looks.get(key);
    if (!look) {
      this.looks.set(key, (look = gameMaterial(m, meshName)));
      m.addEventListener("dispose", () => {
        look.dispose();
        this.looks.delete(key);
      });
    }
    return look;
  }

  invalidateLooks() {
    for (const look of this.looks.values()) look.dispose();
    this.looks.clear();
  }

  setOriginal(obj) {
    this.originalHolder.clear();
    if (obj) this.originalHolder.add(obj);
    this.layout();
  }

  setFitted(fitted) {
    this._restoreFpMeshes();
    this._disposePhysicsOverlay();
    this.fittedHolder.clear();
    this.fitted = fitted;
    if (this.fittedLines) {
      this.scene.remove(this.fittedLines);
      this.fittedLines.geometry.dispose();
      this.fittedLines = null;
    }
    if (fitted) {
      this.fittedHolder.add(fitted.root);
      const pairs = [];
      for (const b of fitted.bones.values()) {
        if (!/^SKEL_/.test(b.name) || b.name === "SKEL_ROOT") continue;
        let p = b.parent;
        while (p && p.isBone && !/^SKEL_/.test(p.name)) p = p.parent;
        if (p && p.isBone && p.name !== "SKEL_ROOT") pairs.push([p, b]);
      }
      const geo = new THREE.BufferGeometry();
      geo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(pairs.length * 6), 3));
      this.fittedLines = new THREE.LineSegments(geo, lineMaterial(0xff7aa2, 0.95));
      this.fittedLines.renderOrder = 5;
      this.fittedLines.userData.pairs = pairs;
      this.fittedLines.frustumCulled = false;
      this.scene.add(this.fittedLines);
      if (this.fpPreview) this._applyFpMeshes(fitted);
    }
    this.layout();
  }

  _restoreFpMeshes() {
    if (!this._fpMeshes?.length) return;
    for (const rec of this._fpMeshes) {
      rec.geo.setIndex(rec.origIndex);
      rec.geo.clearGroups();
      for (const g of rec.origGroups) rec.geo.addGroup(g.start, g.count, g.materialIndex);
      rec.tempIndex?.dispose?.();
    }
    this._fpMeshes = [];
  }

  _applyFpMeshes(fitted) {
    this._restoreFpMeshes();
    if (!fitted?.root) return;
    this._fpMeshes = [];
    fitted.root.traverse((o) => {
      if (!o.isSkinnedMesh || !o.geometry) return;
      const geo = o.geometry;
      const fpAttr = geo.attributes._VICEPEDS_FP_HIDE;
      if (!fpAttr) return;
      const origIndex = geo.index;
      const origGroups = geo.groups.map((g) => ({ ...g }));
      const total = origIndex ? origIndex.count : geo.attributes.position.count;
      const groups = origGroups.length ? origGroups : [{ start: 0, count: total, materialIndex: 0 }];
      const kept = [];
      const newGroups = [];
      for (const g of groups) {
        const gStart = kept.length;
        const end = Math.min(g.start + g.count, total);
        for (let k = g.start; k + 2 < end; k += 3) {
          const a = origIndex ? origIndex.getX(k) : k;
          const b = origIndex ? origIndex.getX(k + 1) : k + 1;
          const c = origIndex ? origIndex.getX(k + 2) : k + 2;
          const score = fpAttr.getX(a) + fpAttr.getX(b) + fpAttr.getX(c);
          if (score < 2.0) kept.push(a, b, c);
        }
        if (origGroups.length) newGroups.push({ start: gStart, count: kept.length - gStart, materialIndex: g.materialIndex });
      }
      const arr = geo.attributes.position.count > 65535 ? new Uint32Array(kept) : new Uint16Array(kept);
      const tempIndex = new THREE.BufferAttribute(arr, 1);
      geo.setIndex(tempIndex);
      geo.clearGroups();
      for (const g of newGroups) geo.addGroup(g.start, g.count, g.materialIndex);
      this._fpMeshes.push({ geo, origIndex, origGroups, tempIndex });
    });
  }

  // Live First-Person camera preview: hides _VICEPEDS_FP_HIDE == 1 triangles and positions
  // the viewport camera at the character's eye midpoint looking slightly downward at torso/hands/feet.
  setFirstPersonPreview(on, fitted = this.fitted) {
    const active = !!on && !!fitted;
    if (active === !!this.fpPreview && (!active || this._fpMeshes?.length)) return;
    if (active) {
      if (!this._fpSaved) {
        this._fpSaved = {
          pos: this.camera.position.clone(),
          target: this.controls.target.clone(),
          fov: this.camera.fov,
          near: this.camera.near,
        };
      }
      this.fpPreview = true;
      this.flight = null;
      this._applyFpMeshes(fitted);
      this.layout();
      this.scene.updateMatrixWorld(true);
      const eyeL = fitted.bones?.get("FB_L_Eyeball");
      const eyeR = fitted.bones?.get("FB_R_Eyeball");
      const head = fitted.bones?.get("SKEL_Head");
      const eye = new THREE.Vector3(this.fittedHolder.position.x, this.floorY + this.size.height * 0.91, 0.05);
      if (eyeL && eyeR) {
        eyeL.getWorldPosition(eye).add(eyeR.getWorldPosition(new THREE.Vector3())).multiplyScalar(0.5);
      } else if (head) {
        head.getWorldPosition(eye);
        eye.y += 0.07 * (this.size.height / 1.83);
        eye.z += 0.05 * (this.size.height / 1.83);
      }
      const fpMeta = fitted.firstPerson || {};
      eye.y += (Number(fpMeta.eyeOffsetYCm) || 0) * 0.01;
      eye.z += (Number(fpMeta.eyeOffsetZCm) || 0) * 0.01 + 0.03;
      this.camera.fov = 68;
      this.camera.near = Math.min(0.008, this.size.height / 240);
      this.camera.updateProjectionMatrix();
      this.camera.position.copy(eye);
      this.controls.target.set(eye.x, this.floorY + this.size.height * 0.38, eye.z + 0.52 * (this.size.height / 1.83));
      this.controls.update();
    } else {
      this.fpPreview = false;
      this._restoreFpMeshes();
      if (this._fpSaved) {
        this.camera.fov = this._fpSaved.fov;
        this.camera.near = this._fpSaved.near;
        this.camera.updateProjectionMatrix();
        this.camera.position.copy(this._fpSaved.pos);
        this.controls.target.copy(this._fpSaved.target);
        this.controls.update();
        this._fpSaved = null;
      }
      this.layout();
    }
  }

  // A height ruler beside the fitted model: a tick every 10 cm (longer every 50), its height in pink and the game
  // character's in cyan. Shown with the bones.
  setRuler(height) {
    if (this.ruler) {
      this.scene.remove(this.ruler);
      this.ruler.traverse((o) => {
        o.geometry?.dispose();
        o.material?.map?.dispose();
        o.material?.dispose();
      });
      this.ruler = null;
    }
    if (!height) return;
    const g = (this.ruler = new THREE.Group());
    // A tick every 10 cm for a person, every metre for a giant, every cm for a mouse.
    const k = height / 1.83, x = Math.min(0.55 * k, this.size.half + 0.05 * k), pts = [];
    const both = !!this.targetHeight && this.targetHeight < height * 3; // beside a mouse, the game's height is off the view
    const top = Math.max(height, both ? this.targetHeight : 0) + 0.05 * k;
    const step = 0.1 * 10 ** Math.round(Math.log10(k));
    pts.push(x, 0, 0, x, top, 0);
    for (let n = 0; n * step <= top; n++) {
      const len = (n % 5 === 0 ? 0.06 : 0.03) * k;
      pts.push(x, n * step, 0, x - len, n * step, 0);
    }
    const lines = new THREE.LineSegments(new THREE.BufferGeometry().setAttribute("position", new THREE.Float32BufferAttribute(pts, 3)), lineMaterial(0xf7efe9, 0.55));
    lines.renderOrder = 11;
    g.add(lines);
    const mark = (h, color, text, dy) => {
      const m = new THREE.LineSegments(new THREE.BufferGeometry().setAttribute("position", new THREE.Float32BufferAttribute([x - 0.12 * k, h, 0, x + 0.02 * k, h, 0], 3)), lineMaterial(color, 1));
      m.renderOrder = 11;
      const l = label(text, "#" + color.toString(16).padStart(6, "0"));
      l.position.set(x + 0.04 * k, h + dy * k, 0);
      l.scale.multiplyScalar(k);
      g.add(m, l);
    };
    mark(height, 0xff7aa2, `${height.toFixed(2)} m`, 0.03);
    if (both) mark(this.targetHeight, 0x7fd8d0, `game ${this.targetHeight.toFixed(2)} m`, -0.03);
    g.position.y = this.floorY;
    this.scene.add(g);
    this.layout();
  }

  setGameSkeleton(target) {
    this.targetHeight = target.height;
    if (this.gameLines) {
      this.scene.remove(this.gameLines);
      this.gameLines.geometry.dispose();
    }
    const R = rest(target);
    const pts = [];
    target.bones.forEach((b, i) => {
      if (!/^SKEL_/.test(b.n) || b.n === "SKEL_ROOT") return;
      let p = b.p;
      while (p >= 0 && !/^SKEL_/.test(target.bones[p].n)) p = target.bones[p].p;
      if (p < 0 || target.bones[p].n === "SKEL_ROOT") return;
      pts.push(R.pos[p], R.pos[i]);
    });
    const geo = new THREE.BufferGeometry().setFromPoints(pts);
    this.gameLines = new THREE.LineSegments(geo, lineMaterial(0x7fd8d0, 0.75));
    this.gameLines.renderOrder = 4;
    this.scene.add(this.gameLines);
    this.layout();
  }

  setMode(mode) {
    this.mode = mode;
    this.layout();
    this.frame();
  }

  // The rigging screen shows the original alone.
  setRigging(on) {
    this.rigging = on;
    this.resize();
    this.layout();
  }

  layout() {
    const hasO = this.originalHolder.children.length > 0;
    const hasF = !this.rigging && this.fittedHolder.children.length > 0;
    const both = !this.fpPreview && this.mode === "both" && hasO && hasF;
    this.originalHolder.visible = !this.fpPreview && hasO && (this.mode !== "fitted" || !hasF);
    this.fittedHolder.visible = hasF && (this.fpPreview || this.mode !== "original" || !hasO);
    this.originalHolder.position.x = both ? -this.apart : 0;
    this.fittedHolder.position.x = both ? this.apart : 0;
    if (this.gameLines) {
      this.gameLines.visible = !this.fpPreview && this.showGame && this.fittedHolder.visible;
      this.gameLines.position.x = this.fittedHolder.position.x;
    }
    if (this.fittedLines) this.fittedLines.visible = !this.fpPreview && this.showBones && this.fittedHolder.visible;
    if (this.ruler) {
      this.ruler.visible = !this.fpPreview && this.showBones && this.fittedHolder.visible;
      this.ruler.position.x = this.fittedHolder.position.x;
      this.ruler.position.y = this.floorY;
    }
    if (this.physicsOverlay) {
      this.physicsOverlay.visible = !this.fpPreview && this.fittedHolder.visible && (this._physOverlayOpts.showColliders || this._physOverlayOpts.showLinks);
    }
  }

  _disposePhysicsOverlay() {
    if (!this.physicsOverlay) return;
    this.scene.remove(this.physicsOverlay);
    this.physicsOverlay.traverse((o) => {
      o.geometry?.dispose?.();
      if (Array.isArray(o.material)) o.material.forEach((m) => m?.dispose?.());
      else o.material?.dispose?.();
    });
    this.physicsOverlay = null;
    this._physOverlayItems = [];
    this._physLinkLines = null;
  }

  // Draws translucent 3D wireframes for VicePhysics body colliders (tapered capsules, spheres, boxes, planes;
  // cyan/yellow = Outside, magenta = Inside) and pink lines for cloth/XPBD links, updated live every frame.
  setPhysicsOverlay(fitted, colliders = [], boneConstraints = [], opts = {}) {
    this._disposePhysicsOverlay();
    this._physOverlayOpts = {
      showColliders: !!opts.showColliders,
      showLinks: !!opts.showLinks,
      selectedColliderId: opts.selectedColliderId || "",
    };
    if (!fitted?.bones || (!this._physOverlayOpts.showColliders && !this._physOverlayOpts.showLinks)) return;

    fitted.root.updateMatrixWorld(true);
    const group = (this.physicsOverlay = new THREE.Group());
    group.renderOrder = 8;
    this._physOverlayItems = [];

    const makeTaperedCapsuleGeo = (rA, rB, len) => {
      const halfL = Math.max(0.005, len * 0.5);
      if (Math.abs(rA - rB) < 0.001) return new THREE.CapsuleGeometry(rA, halfL * 2, 6, 12);
      const pts = [];
      const capSegs = 6;
      for (let i = 0; i <= capSegs; i++) {
        const a = -Math.PI * 0.5 + (Math.PI * 0.5 * i) / capSegs;
        pts.push(new THREE.Vector2(Math.max(0.001, Math.cos(a) * rA), -halfL + Math.sin(a) * rA));
      }
      for (let i = 0; i <= capSegs; i++) {
        const a = (Math.PI * 0.5 * i) / capSegs;
        pts.push(new THREE.Vector2(Math.max(0.001, Math.cos(a) * rB), halfL + Math.sin(a) * rB));
      }
      return new THREE.LatheGeometry(pts, 12);
    };

    if (this._physOverlayOpts.showColliders && colliders?.length) {
      const upY = new THREE.Vector3(0, 1, 0);
      for (const c of colliders) {
        const bone = fitted.bones.get(c.bone);
        if (!bone) continue;
        const selected = c.id && c.id === this._physOverlayOpts.selectedColliderId;
        const isInside = c.bound === "inside" || !!c.limitOuter;
        const color = selected
          ? 0xff7aa2
          : isInside
            ? 0xe879f9
            : c.type === "sphere" || c.type === "capsule"
              ? 0xfacc15
              : 0x7fd8d0;
        const mat = new THREE.MeshBasicMaterial({
          color,
          wireframe: true,
          transparent: true,
          opacity: selected ? 0.88 : 0.44,
          depthTest: false,
        });
        let mesh = null;
        const radius = Math.max(0.01, Number(c.radius) || 0.08);
        const radiusEnd = Number.isFinite(Number(c.radiusEnd)) ? Math.max(0.01, Number(c.radiusEnd)) : radius;
        const len = Math.max(0, Number(c.length) || 0);
        const axis = new THREE.Vector3(...(c.axis || [0, 1, 0])).normalize();
        const localAlignQ = new THREE.Quaternion().setFromUnitVectors(upY, axis.lengthSq() > 1e-6 ? axis : upY);

        if (c.type === "sphere") {
          mesh = new THREE.Mesh(new THREE.SphereGeometry(radius, 14, 10), mat);
        } else if (c.type === "capsule") {
          mesh = new THREE.Mesh(makeTaperedCapsuleGeo(radius, radiusEnd, len), mat);
        } else if (c.type === "box") {
          const ex = c.extent || [0.1, 0.1, 0.1];
          mesh = new THREE.Mesh(new THREE.BoxGeometry(ex[0] * 2, ex[1] * 2, ex[2] * 2), mat);
          localAlignQ.identity();
        } else if (c.type === "planar") {
          const planeGeo = new THREE.PlaneGeometry(0.45, 0.45, 4, 4);
          planeGeo.rotateX(-Math.PI / 2);
          mesh = new THREE.Mesh(planeGeo, mat);
        }
        if (!mesh) {
          mat.dispose();
          continue;
        }
        mesh.renderOrder = 8;
        mesh.frustumCulled = false;
        group.add(mesh);
        this._physOverlayItems.push({
          mesh,
          bone,
          restWorldQInv: bone.getWorldQuaternion(new THREE.Quaternion()).invert(),
          offsetVec: new THREE.Vector3(...(c.offset || [0, 0, 0])),
          localAlignQ,
        });
      }
    }

    if (this._physOverlayOpts.showLinks && boneConstraints?.length) {
      const pairs = [];
      for (const l of boneConstraints) {
        const a = fitted.bones.get(l.boneA);
        const b = fitted.bones.get(l.boneB);
        if (a && b) pairs.push([a, b]);
      }
      if (pairs.length) {
        const geo = new THREE.BufferGeometry();
        geo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(pairs.length * 6), 3));
        const lines = new THREE.LineSegments(geo, lineMaterial(0xff7aa2, 0.92));
        lines.renderOrder = 9;
        lines.frustumCulled = false;
        lines.userData.pairs = pairs;
        group.add(lines);
        this._physLinkLines = lines;
      }
    }

    this.scene.add(group);
    this.layout();
  }

  // Marks a bone of the original (an Object3D) and of the fitted model (a game bone name).
  mark(originalBone, fittedName) {
    this.markBone.original = originalBone || null;
    this.markBone.fitted = fittedName || null;
  }

  onTick(fn) {
    this.tickers.push(fn);
  }

  render() {
    const dt = Math.min(0.1, this.clock.getDelta());
    for (const fn of this.tickers) fn(dt);
    if (this.flight) {
      const f = this.flight;
      f.t = Math.min(1, f.t + dt / 0.45);
      const e = 1 - (1 - f.t) ** 3;
      this.controls.target.lerpVectors(f.from[0], f.to[0], e);
      this.camera.position.lerpVectors(f.from[1], f.to[1], e);
      if (f.t === 1) this.flight = null;
    }
    this.scene.updateMatrixWorld(true);
    if (this.fittedLines && this.fittedLines.visible) {
      const attr = this.fittedLines.geometry.attributes.position;
      const v = new THREE.Vector3();
      this.fittedLines.userData.pairs.forEach(([a, b], i) => {
        a.getWorldPosition(v).toArray(attr.array, i * 6);
        b.getWorldPosition(v).toArray(attr.array, i * 6 + 3);
      });
      attr.needsUpdate = true;
    }
    if (this.physicsOverlay && this.physicsOverlay.visible) {
      const tmpP = new THREE.Vector3();
      const tmpOff = new THREE.Vector3();
      const tmpQ = new THREE.Quaternion();
      for (const item of this._physOverlayItems || []) {
        item.bone.getWorldPosition(tmpP);
        item.bone.getWorldQuaternion(tmpQ).multiply(item.restWorldQInv);
        tmpOff.copy(item.offsetVec).applyQuaternion(tmpQ);
        item.mesh.position.copy(tmpP).add(tmpOff);
        item.mesh.quaternion.copy(tmpQ).multiply(item.localAlignQ);
      }
      if (this._physLinkLines) {
        const attr = this._physLinkLines.geometry.attributes.position;
        this._physLinkLines.userData.pairs.forEach(([a, b], i) => {
          a.getWorldPosition(tmpP).toArray(attr.array, i * 6);
          b.getWorldPosition(tmpP).toArray(attr.array, i * 6 + 3);
        });
        attr.needsUpdate = true;
      }
    }
    const o = this.markBone.original;
    this.markOriginal.visible = !!o && this.originalHolder.visible;
    if (this.markOriginal.visible) o.getWorldPosition(this.markOriginal.position);
    const f = this.fitted && this.markBone.fitted && this.fitted.bones.get(this.markBone.fitted);
    this.markFitted.visible = !!f && this.fittedHolder.visible;
    if (this.markFitted.visible) f.getWorldPosition(this.markFitted.position);
    // The markers stay the same size on the screen, however close the camera is.
    for (const m of [this.markOriginal, this.markFitted]) m.scale.setScalar(m.position.distanceTo(this.camera.position) * 0.22);
    if (this.placing) {
      this.followJoints();
      this.joints.visible = this.fittedHolder.visible;
      this.gizmo.getHelper().visible = this.fittedHolder.visible && !!this.gizmo.object;
      this.gizmo.enabled = this.fittedHolder.visible;
      if (this.gizmo.object) this.markFitted.visible = false;
      // An arrow that points at the camera can't be dragged, and would catch clicks meant for the other two.
      if (this.gizmo.object && !this.gizmo.dragging) {
        const eye = this.camera.position.clone().sub(this.handle.position).normalize();
        for (const k of ["x", "y", "z"]) this.gizmo["show" + k.toUpperCase()] = Math.abs(eye[k]) < 0.85;
      }
    }
    this.controls.update();
    this.draw();
  }
}
