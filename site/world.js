// The disk. Its rings are the tree: the root in the middle, the branches around it, and the leaves around those.
// It turns until the leaf that's wanted is in front, under the arm.
//
// Everything is drawn by one small shader that knows how brushed steel reflects a room. `story` follows the scroll:
// 0 the opening, 1 the way to a record, 2 a page splits, 3 the memory from above, 4 the power, 5 the results, 6 the end.
import * as THREE from "./vendor/three.module.min.js";

const V = THREE.Vector3, TAU = Math.PI * 2, FRONT = Math.PI / 2; // the angle that faces the visitor
const clamp = (v, a = 0, b = 1) => Math.min(b, Math.max(a, v)), mix = (a, b, t) => a + (b - a) * t, ease = (t) => t * t * (3 - 2 * t);
// Where each ring begins and ends
const ROOT = [0.17, 0.6], BRANCH = [0.64, 1.5], LEAF = [1.54, 2.5], LOG = [2.56, 2.66], EDGE = 2.78, THICK = 0.2;
const LOG_MARKS = 180, PER_LEAF = 5, COLUMNS = 48, CELL = 64, SHEET = [3072, 3008];

const LIGHT = /* glsl */ `
  uniform float power, time; uniform vec3 sky, ground;
  float box(vec3 d, vec3 at, vec2 size, float soft) { // a lamp: a rectangle of light, somewhere in the room
    vec3 z = normalize(at), x = normalize(cross(vec3(0., 1., 0.), z)), y = cross(z, x); float k = dot(d, z); if (k <= 0.) return 0.;
    vec2 p = abs(vec2(dot(d, x), dot(d, y)) / k); vec2 e = smoothstep(size + soft, size - soft, p); return e.x * e.y;
  }
  vec3 room(vec3 d) {
    vec3 c = mix(ground * .8, sky, smoothstep(-.25, .75, d.y)) * mix(.05, .62, power);
    c += vec3(1., .985, .96) * box(d, vec3(-.55, .8, -.62), vec2(.5, .26), .1) * 2.1 * power;
    c += vec3(.86, .93, 1.) * box(d, vec3(.95, .42, .3), vec2(.12, .8), .08) * 1.5 * power;
    c += vec3(1., .96, .9) * box(d, vec3(-.95, .34, .42), vec2(.07, .8), .06) * 1.25 * power;
    c -= .3 * box(d, vec3(.2, .7, .75), vec2(.55, .22), .2) * power; // something dark, so that the steel has contrast
    c += vec3(.42, .56, .78) * box(d, vec3(.1, .3, -1.), vec2(1.6, .05), .05) * .8 * (1. - power); // all that's left when the power goes
    return max(c, vec3(.0));
  }
  float hash(float n) { return fract(sin(n * 91.345) * 47453.545); }
  float noise(float x) { float i = floor(x), f = fract(x); return mix(hash(i), hash(i + 1.), f * f * (3. - 2. * f)); }
  vec3 finish(vec3 c) { c = c * (1. + c * .12) / (1. + c * .42) * 1.12; return pow(clamp(c, 0., 1.), vec3(1. / 2.2)); }
`;
// The colours that steel takes when it's heated: bronze first, then purple, then blue
const TEMPER = /* glsl */ `
  vec3 temper(float h) {
    vec3 c = mix(vec3(1.), vec3(.84, .67, .47), smoothstep(.0, .15, h)); c = mix(c, vec3(.62, .3, .17), smoothstep(.14, .34, h)); c = mix(c, vec3(.36, .1, .3), smoothstep(.33, .52, h));
    c = mix(c, vec3(.13, .09, .5), smoothstep(.5, .7, h)); c = mix(c, vec3(.03, .16, .56), smoothstep(.68, .86, h)); return mix(c, vec3(.03, .3, .55), smoothstep(.86, 1., h));
  }
`;

export async function createWorld(canvas) {
  const gl = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: "high-performance" }), // the shaders do their own colours
     scene = new THREE.Scene(), camera = new THREE.PerspectiveCamera(30, 1, 0.05, 60);
  gl.outputColorSpace = THREE.LinearSRGBColorSpace;
  const letters = await new THREE.TextureLoader().loadAsync("assets/characters.webp"); letters.generateMipmaps = true; letters.minFilter = THREE.LinearMipmapLinearFilter; letters.anisotropy = 8; letters.flipY = false;
  const shared = { power: { value: 1 }, time: { value: 0 }, sky: { value: new THREE.Color("#ffffff") }, ground: { value: new THREE.Color("#a9b1b8") }, letters: { value: letters }, arm: { value: 0 }, carriage: { value: LEAF[1] }, cuts: { value: new Float32Array(12) }, pulse: { value: 0 }, pixel: { value: 0.001 } };

  /* ---------- Pieces of a ring ---------- */
  const steel = new THREE.ShaderMaterial({
    uniforms: shared,
    vertexShader: /* glsl */ `
      attribute vec2 angle, radius; attribute vec4 look; attribute vec2 more; // look: heat, lift, glow, fill. more: first character, kind
      varying vec3 vAt; varying vec2 vIn; varying vec2 vSize; varying vec4 vLook; varying vec2 vMore; varying vec3 vFlat; varying float vAngle, vThin; uniform float pixel;
      void main() {
        float gap = min(.0045, angle.y * mix(radius.x, radius.y, position.x) * .13), far = distance(cameraPosition, (modelMatrix * vec4(cos(angle.x) * radius.y, 0., sin(angle.x) * radius.y, 1.)).xyz) * pixel;
        // A gap that's narrower than a dot on the screen would flicker, so far away it closes, and the metal gets darker instead
        float open_ = smoothstep(.9, 2.2, gap / far); vThin = (1. - open_) * min(.5, gap * 2. / (angle.y * radius.y)); gap *= open_; float r = mix(radius.x, radius.y, position.x), a = angle.x + angle.y * position.z;
        a += (position.z < .5 ? gap : -gap) / r * step(angle.y, 6.2) * abs(position.z * 2. - 1.);
        vec3 p = vec3(cos(a) * r, (position.y - 1.) * .07 + look.y, sin(a) * r);
        vFlat = normal.y > .5 ? vec3(0., 1., 0.) : normal.x != 0. ? vec3(cos(a), 0., sin(a)) * normal.x : vec3(-sin(a), 0., cos(a)) * normal.z;
        vFlat = mat3(modelMatrix) * vFlat; vIn = vec2(position.z, position.x); vSize = vec2(angle.y * r, radius.y - radius.x); vLook = look; vMore = more; vAngle = a;
        vec4 w = modelMatrix * vec4(p, 1.); vAt = w.xyz; gl_Position = projectionMatrix * viewMatrix * w;
      }`,
    fragmentShader: /* glsl */ `
      varying vec3 vAt; varying vec2 vIn; varying vec2 vSize; varying vec4 vLook; varying vec2 vMore; varying vec3 vFlat; varying float vAngle, vThin;
      uniform sampler2D letters; uniform float arm, carriage, pulse; uniform float cuts[12]; ${LIGHT} ${TEMPER}
      float shape(vec2 cell, vec2 p) { return texture2D(letters, (cell + clamp(p, .03, .97)) * vec2(${CELL}.) / vec2(${SHEET[0]}., ${SHEET[1]}.)).r; }
      void main() {
        vec3 n = normalize(vFlat), eye = normalize(cameraPosition - vAt), out_ = normalize(vec3(vAt.x, 0., vAt.z)), along = vec3(-out_.z, 0., out_.x); bool top = n.y > .5;
        float r = length(vAt.xz), dark = 1., cut = 0.; vec2 at = vIn * vSize, to = min(at, vSize - at); // how far in from the sides
        if (top) {
          float bevel = min(.012, vSize.x * .16); vec2 b = smoothstep(vec2(bevel), vec2(0.), to) * clamp((bevel / max(fwidth(at), vec2(1e-5)) - .9) * .9, 0., 1.); if (vSize.x > 6. * vSize.y) b.x = 0.;
          n = normalize(n + along * b.x * sign(at.x - vSize.x * .5) * 1.1 + out_ * b.y * sign(at.y - vSize.y * .5) * 1.1);
          if (vMore.y > 1.5 && vMore.x >= 0.) { // a leaf: some of its characters, cut into it
            float w = min(vSize.x * .86, .16), row = (vSize.y - .3 - at.y) / (w * 1.12), i = floor(row); vec2 p = vec2(.5 + (at.x - vSize.x * .5) / w, fract(row) * 1.12 - .06); // they read outwards, like the hours on a clock
            if (i >= 0. && i < ${PER_LEAF}. && p.x > 0. && p.x < 1. && p.y > 0. && p.y < 1.) {
              float k = vMore.x + i; vec2 cell = vec2(mod(k, ${COLUMNS}.), floor(k / ${COLUMNS}.)); float d = shape(cell, p), s = max(fwidth(d) * .75, .03), big = smoothstep(7., 16., w / max(fwidth(at.x), 1e-5)); cut = smoothstep(.5 - s, .5 + s, d) * mix(.35, 1.15, big);
              vec2 g = vec2(shape(cell, p + vec2(.03, 0.)) - shape(cell, p - vec2(.03, 0.)), shape(cell, p + vec2(0., .03)) - shape(cell, p - vec2(0., .03))) * smoothstep(.38, .5, d) * smoothstep(.66, .52, d) * big;
              n = normalize(n - along * g.x * 2. + out_ * g.y * 2.);
            }
          }
          if (vMore.y > 1.5 && vLook.w > 0. && (vMore.x < 0. || vLook.y > .006)) { // a page that's being looked at closely: a line for every few records
            float n = vSize.y * 58., x = at.y / vSize.y * n, l = abs(fract(x) - .5) * vSize.y / n, s_ = fwidth(at.y) * .7; float on = step((floor(x) + .5) / n, vLook.w) * step(vSize.x * .2, to.x) * smoothstep(.0, .006, vLook.y + (vMore.x < 0. ? .006 : 0.));
            cut = max(cut, smoothstep(.0021 + s_, .0012, l) * on * smoothstep(.012, .004, s_));
          }
          if (vMore.y > .5 && vMore.y < 1.5) { // a branch: one line for every page under it
            float x = vIn.x * vMore.x, l = abs(fract(x + .5) - .5) * vSize.x / vMore.x, s = fwidth(at.x) * .7; float long_ = smoothstep(.36, .4, vIn.y);
            cut = smoothstep(.0022 + s, .0014, l) * long_ * smoothstep(2.4, .9, s / (vSize.x / vMore.x) * 6.) * .8;
          }
          if (vMore.y < .5) for (int i = 0; i < 12; i++) { float d = abs(mod(vAngle - cuts[i] + 3.14159, 6.28318) - 3.14159) * r; cut = max(cut, smoothstep(.005, .0025, d) * step(.24, r) * step(-90., cuts[i])); }
        }
        dark = (dark - cut * .72) * (1. - vThin * .8);
        // Turned on a lathe, so its scratches run around it, and spread every reflection inwards and outwards
        float groove = noise(r * 620.) * .6 + noise(r * 1710.) * .4, facing = max(dot(n, eye), 0.), spread = top ? .34 : .16; vec3 light = vec3(0.);
        for (int i = 0; i < 7; i++) { float s = (float(i) - 3.) / 3.; vec3 m = normalize(n + (top ? out_ : vec3(0., 1., 0.)) * (s * spread + (groove - .5) * .07)); light += room(reflect(-eye, m)) * (1. - .32 * abs(s)); }
        light /= 5.88;
        // The heat came from the middle of each piece, so the colours run out towards its ends
        float ends = min(smoothstep(-.02, .3, to.y), vSize.x > .3 ? smoothstep(-.02, .3, to.x) : 1.); float heat = vLook.x * (.58 + .42 * ends) + (noise(r * 34.) - .5) * .05 * step(.02, vLook.x) + (1. - facing) * .06 * step(.02, vLook.x); heat = clamp(heat, 0., 1.); vec3 metal = vec3(.83, .85, .875) * mix(.93, 1.05, groove) * temper(heat);
        vec3 c = light * mix(metal, vec3(1.), pow(1. - facing, 5.) * .7) * dark;
        // The arm keeps some of the light away
        float below = smoothstep(.17, .0, abs(vAt.x + .05)) * smoothstep(-.2, .2, vAt.z) * smoothstep(3.3, 2.7, vAt.z), under = smoothstep(.42, .1, length((vAt.xz - vec2(-.04, carriage)) * vec2(1., .9)));
        if (top) c *= 1. - arm * max(below * .34, under * .5) * power;
        c *= top ? 1. : .55 + .45 * smoothstep(-.06, .0, vAt.y);
        vec3 lamp = mix(vec3(.45, .75, 1.), vec3(1.), .25); c += lamp * vLook.z * (top ? .34 + .5 * cut : .8) * (vMore.y > 1.5 && vMore.x < -.5 ? mix(1.6, 1., power) : power);
        gl_FragColor = vec4(finish(c), 1.);
      }`,
  });
  // One piece: x goes outwards, y up, z around
  function piece(around) {
    const p = [], n = [], idx = []; const quad = (a, b, c, d, m) => { const k = p.length / 3; for (const v of [a, b, c, d]) { p.push(...v); n.push(...m); } idx.push(k, k + 1, k + 2, k, k + 2, k + 3); };
    for (let i = 0; i < around; i++) { const s = i / around, t = (i + 1) / around; quad([0, 1, s], [0, 1, t], [1, 1, t], [1, 1, s], [0, 1, 0]); quad([1, 0, s], [1, 1, s], [1, 1, t], [1, 0, t], [1, 0, 0]); quad([0, 0, t], [0, 1, t], [0, 1, s], [0, 0, s], [-1, 0, 0]); }
    quad([0, 0, 0], [0, 1, 0], [1, 1, 0], [1, 0, 0], [0, 0, -1]); quad([1, 0, 1], [1, 1, 1], [0, 1, 1], [0, 0, 1], [0, 0, 1]);
    const g = new THREE.InstancedBufferGeometry(); g.setAttribute("position", new THREE.Float32BufferAttribute(p, 3)); g.setAttribute("normal", new THREE.Float32BufferAttribute(n, 3)); g.setIndex(idx); return g;
  }
  function pieces(around, most) {
    const g = piece(around), of = (name, size) => { const a = new THREE.InstancedBufferAttribute(new Float32Array(most * size), size); a.setUsage(THREE.DynamicDrawUsage); g.setAttribute(name, a); return a; };
    const a = { angle: of("angle", 2), radius: of("radius", 2), look: of("look", 4), more: of("more", 2) }, mesh = new THREE.Mesh(g, steel); mesh.frustumCulled = false; steel.side = THREE.DoubleSide; g.instanceCount = 0; return { mesh, g, ...a };
  }
  const wide = pieces(160, 24), thin = pieces(2, 900), disk = new THREE.Group(); disk.add(wide.mesh, thin.mesh); scene.add(disk);

  /* ---------- The body under the rings, and the arm over them ---------- */
  const plain = (color, brushed) => new THREE.ShaderMaterial({
    side: THREE.DoubleSide,
    uniforms: { ...shared, color: { value: new THREE.Color(color) }, brushed: { value: brushed } },
    vertexShader: `varying vec3 vAt, vN, vIn; void main() { vIn = position; vN = normalize(mat3(modelMatrix) * normal); vec4 w = modelMatrix * vec4(position, 1.); vAt = w.xyz; gl_Position = projectionMatrix * viewMatrix * w; }`,
    fragmentShader: `varying vec3 vAt, vN, vIn; uniform vec3 color; uniform float brushed; ${LIGHT}
      void main() { vec3 n = normalize(vN), eye = normalize(cameraPosition - vAt); if (dot(n, eye) < 0.) n = -n; float g = noise(brushed > 1.5 ? vIn.y * 900. : vIn.x * 420.); if (brushed > 1.5 && abs(n.y) < .5) { // the grip around the edge, as long as there are enough dots to draw it
          vec2 u = normalize(vIn.xz); float t = atan(u.y, u.x) * 180., w = length(fwidth(u)) * 180.; vec3 a = vec3(-n.z, 0., n.x); n = normalize(n + a * cos(t) * .4 * smoothstep(2.2, .7, w)); }
        vec3 l = vec3(0.); for (int i = 0; i < 5; i++) { float s = (float(i) - 2.) / 2.; l += room(reflect(-eye, normalize(n + vec3(s * .16, 0., 0.) + (g - .5) * .05))); } l /= 5.;
        if (brushed > 1.5 && abs(n.y) < .5) l = (vec3(.16, .175, .19) + .5 * pow(max(dot(n, normalize(vec3(-.8, .2, .55))), 0.), 3.) + vec3(.2, .23, .26) * pow(max(dot(n, normalize(vec3(.95, .1, .35))), 0.), 5.)) * mix(1., .55, smoothstep(-.02, -.2, vAt.y)) * mix(.07, 1.35, power); // a wide, soft light for the edge
        float f = pow(1. - max(dot(n, eye), 0.), 5.);
        gl_FragColor = vec4(finish(l * mix(color, vec3(1.), f * .6)), 1.); }`,
  });
  const lathe = (points) => new THREE.LatheGeometry(points.map(([x, y]) => new THREE.Vector2(x, y)), 200);
  const body = new THREE.Mesh(lathe([[0, -0.03], [EDGE - 0.04, -0.03], [EDGE - 0.04, -0.012], [EDGE - 0.012, 0.012], [EDGE, 0], [EDGE, -THICK + 0.02], [EDGE - 0.02, -THICK], [0, -THICK]]), plain("#7d848b", 2)); disk.add(body);
  const hub = new THREE.Mesh(lathe([[0, 0.075], [0.06, 0.072], [0.075, 0.06], [0.08, 0.03], [0.12, 0.024], [0.135, 0.012], [0.14, -0.05]]), plain("#cfd4d8", 2)); disk.add(hub);
  const block = (w, h, d, c = 0.012) => { const s = new THREE.Shape(), a = w / 2 - c, b = h / 2 - c; s.moveTo(-a, -b); s.lineTo(a, -b); s.lineTo(a, b); s.lineTo(-a, b); const g = new THREE.ExtrudeGeometry(s, { depth: d - 2 * c, bevelSize: c, bevelThickness: c, bevelSegments: 2 }); g.translate(0, 0, -d / 2 + c); return g; };
  const arm = new THREE.Group(), carriage = new THREE.Group(), bright = plain("#dfe3e6", 1), black = plain("#23272b", 1); scene.add(arm);
  for (const x of [-0.044, 0.044]) { const rail = new THREE.Mesh(block(0.02, 0.03, 3.4), bright); rail.position.set(x, 0.17, 1.62); arm.add(rail); }
  for (const z of [-0.07, 3.28]) { const end = new THREE.Mesh(block(0.2, 0.07, 0.13), black); end.position.set(0, 0.165, z); arm.add(end); }
  const post = new THREE.Mesh(new THREE.CylinderGeometry(0.05, 0.06, 0.5, 40), bright); post.position.set(0, -0.06, 3.28); arm.add(post);
  // The reading head: a frame with a lit window, which shows the character that was asked for
  const frameShape = new THREE.Shape(); { const w = 0.17, c = 0.03; frameShape.moveTo(-w + c, -w); frameShape.lineTo(w - c, -w); frameShape.quadraticCurveTo(w, -w, w, -w + c); frameShape.lineTo(w, w - c); frameShape.quadraticCurveTo(w, w, w - c, w); frameShape.lineTo(-w + c, w); frameShape.quadraticCurveTo(-w, w, -w, w - c); frameShape.lineTo(-w, -w + c); frameShape.quadraticCurveTo(-w, -w, -w + c, -w); const h = 0.135, hole = new THREE.Path(); hole.moveTo(-h, -h); hole.lineTo(-h, h); hole.lineTo(h, h); hole.lineTo(h, -h); hole.lineTo(-h, -h); frameShape.holes.push(hole); }
  const frame = new THREE.Mesh(new THREE.ExtrudeGeometry(frameShape, { depth: 0.035, bevelSize: 0.006, bevelThickness: 0.006, bevelSegments: 2 }), black);
  const pen = document.createElement("canvas"); pen.width = pen.height = 256; const ink = pen.getContext("2d"), shown = new THREE.CanvasTexture(pen); shown.colorSpace = THREE.NoColorSpace; shown.anisotropy = 8;
  const pane = new THREE.Mesh(new THREE.PlaneGeometry(0.28, 0.28), new THREE.ShaderMaterial({ uniforms: { ...shared, shown: { value: shown }, lit: { value: 1 } }, vertexShader: `varying vec2 vUv; void main() { vUv = uv; gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.); }`,
    fragmentShader: `varying vec2 vUv; uniform sampler2D shown; uniform float lit, power; void main() { vec4 t = texture2D(shown, vUv); float v = smoothstep(.95, .2, length(vUv - .5)); vec3 c = mix(vec3(.05, .06, .07), vec3(.94, .97, 1.), power * (.86 + .14 * lit) * (.86 + .14 * v)); gl_FragColor = vec4(mix(c, t.rgb * power, t.a), 1.); }` }));
  const window_ = new THREE.Group(); frame.position.z = -0.02; pane.position.z = 0.006; window_.add(frame, pane); window_.rotation.x = -Math.PI / 2 + 0.5; window_.position.set(0, 0.27, 0.05); carriage.add(window_);
  const slide = new THREE.Mesh(block(0.19, 0.055, 0.2), black); slide.position.set(0, 0.185, 0.06); carriage.add(slide); arm.add(carriage);
  function write(text) {
    ink.clearRect(0, 0, 256, 256); if (text) { ink.fillStyle = "#0d1114"; ink.textAlign = "center"; ink.textBaseline = "alphabetic"; let size = 190; ink.font = `500 ${size}px Archivo, "Segoe UI Symbol", "Noto Sans", sans-serif`; let b = ink.measureText(text); size *= Math.min(1.15, 190 / Math.max(b.width, b.actualBoundingBoxAscent + b.actualBoundingBoxDescent, 60)); ink.font = ink.font.replace(/\d+px/, `${size.toFixed(0)}px`); b = ink.measureText(text); ink.fillText(text, 128, 128 + (b.actualBoundingBoxAscent - b.actualBoundingBoxDescent) / 2); }
    shown.needsUpdate = true;
  }

  /* ---------- What it stands on ---------- */
  const floor = new THREE.Mesh(new THREE.PlaneGeometry(80, 80).rotateX(-Math.PI / 2), new THREE.ShaderMaterial({ uniforms: { ...shared, shade: { value: new THREE.Color() } }, vertexShader: `varying vec3 vAt; void main() { vAt = position; gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.); }`,
    fragmentShader: `varying vec3 vAt; ${LIGHT} void main() { float r = length(vAt.xz), d = r - ${EDGE}; vec3 c = mix(vec3(.012, .016, .021), vec3(.60, .635, .665), power); float near = exp(-max(d, 0.) * 7.) * .62 + exp(-max(length(vAt.xz - vec2(.22, .3)) - ${EDGE}, 0.) * 1.9) * .3; c *= 1. - near * mix(.4, 1., power); c *= mix(1., mix(1.12, .82, smoothstep(-6., 7., vAt.x + vAt.z * .4)), power); gl_FragColor = vec4(finish(mix(c, mix(vec3(.012, .016, .021), vec3(.66, .69, .715), power), smoothstep(7., 17., r))), 1.); }` }));
  floor.position.y = -THICK - 0.006; scene.add(floor); const back = new THREE.Color();

  /* ---------- The tree ---------- */
  const seen = new Map(); let first = true, marks = 0, lookedUp = null; // seen: page -> how it's drawn now
  /** Takes the tree as the engine describes it, and lets every page glide to its place. */
  function setTree(tree) {
    const leaves = tree.children?.[0].children ? tree.children.flatMap((b) => b.children) : tree.children ?? [tree], step = TAU / leaves.length, now = new Set(); let i = 0;
    const put = (page, level, at, width) => { now.add(page.id); let p = seen.get(page.id); if (!p) seen.set(page.id, (p = { id: page.id, a: at, w: first ? width : 0, heat: 0, lift: 0, glow: 0, toHeat: 0, cell: first && level === 2 ? i * PER_LEAF : -1 })); Object.assign(p, { level, toA: at, toW: width, fill: page.fill / 100, below: page.children?.length ?? 0, gone: false }); if (!first && p.w === 0) p.a = at; };
    const cuts = []; put(tree, 0, 0, TAU);
    for (const b of tree.children?.[0].children ? tree.children : []) { cuts.push(i * step); put(b, 1, i * step, b.children.length * step); for (const l of b.children) { put(l, 2, i * step, step); i++; } }
    shared.cuts.value.fill(-100); cuts.forEach((c, n) => { shared.cuts.value[n] = c; }); for (const p of seen.values()) if (!now.has(p.id)) { p.gone = true; p.toW = 0; const l = [...seen.values()].find((q) => !q.gone && q.level === p.level && q.toA + q.toW >= p.toA); if (l) p.toA = l.toA + l.toW; } first = false;
  }
  const setHot = (pages, most) => { for (const p of seen.values()) p.toHeat = 0; pages.forEach((id, n) => { const p = seen.get(id); if (p) p.toHeat = 0.12 + 0.88 * (1 - n / most) ** 0.8; }); };

  /* ---------- A look-up: down from the root, one page at a time ---------- */
  let turn = 0, turnTo = 0, spin = 0, trip = null, at = 0, drift = 0, power = 1, powerTo = 1; const PLACES = [(ROOT[0] + ROOT[1]) / 2 + 0.06, 1.16, 2.02];
  const centre = (p) => p.toA + p.toW / 2, facing = (p) => { const want = FRONT - centre(p); return want + Math.round((turnTo - want) / TAU) * TAU; };
  /** Moves the arm along these pages. `slow` stretches it. */
  function visit(pages, text, slow = 1) { drift = 0; trip = { pages: pages.map((id) => seen.get(id)).filter(Boolean), t: 0, slow }; if (text !== undefined) write(text); }
  /** Stands still on one step of the way down, for when the visitor scrolls through it. */
  function stand(pages, step, behind) { drift = 0; trip = null; at = step; for (const p of seen.values()) p.toGlow = 0; pages.forEach((id, i) => { const p = seen.get(id); if (!p) return; p.toGlow = i > step ? 0 : i === step ? 0.2 : 0.04; if (i === pages.length - 1) turnTo = facing(p) + (behind ? Math.PI : 0); }); if (behind) at = 0; }
  /** Lets the disk turn slowly by itself. */
  function roam(speed) { at = 1; if (!drift) for (const p of seen.values()) p.toGlow = 0; trip = null; drift = speed; }
  const TIMES = [0, 0.34, 0.95];

  /* ---------- Where to stand ---------- */
  // Low down, so that the machine fills the lower part of the picture and the words have the rest: `rim` is how far
  // down the screen its far edge should be
  const low = (x, y, z, toX, lens, rim) => { const far = Math.atan2(y, z + EDGE), half = (lens * Math.PI) / 360, pitch = far + Math.atan((0.5 - rim) * 2 * Math.tan(half)); return { eye: [x, y, z], look: [x + (toX - x) * 0.6, y - Math.tan(pitch) * 3, z - 3], lens }; };
  const SHOTS = { wide: [
    low(-0.5, 1.3, 4.95, -0.85, 30, 0.49), low(-0.8, 0.86, 2.35, 0.3, 36, 0.36), low(0.02, 0.4, -1.16, 0, 30, 0.44), { eye: [0, 9.6, 0.9], look: [0, 0, 0], lens: 38 },
    low(-2.2, 0.98, 5.1, 0.2, 33, 0.5), { eye: [-4.1, 3.3, 5.9], look: [-2.75, 0, 0.45], lens: 34 }, { eye: [-0.5, 7.5, 5.4], look: [-2.1, 0, 0.7], lens: 34 },
  ], tall: [
    low(0.12, 2, 5.9, -0.05, 36, 0.61), low(-0.4, 1.35, 3.3, 0.12, 44, 0.44), low(0.01, 0.52, -0.95, 0, 40, 0.5), { eye: [0, 12.6, 1.2], look: [0, 0, -1.5], lens: 40 },
    low(-0.6, 1.9, 7.6, 0.05, 42, 0.6), { eye: [-2.4, 5.6, 9], look: [0, 0, 1.5], lens: 42 }, { eye: [0, 8.4, 7.9], look: [0, 0, 1.5], lens: 42 },
  ] };
  let W = 1, H = 1, fallen = -1, fall = 0, fallFor = 0; const pointer = { x: 0, y: 0, tx: 0, ty: 0 }, eye = new V(), look = new V();
  let below = null, beside = null, moved = 0, size = ""; const ring = new V(); /** Where the words end in each chapter, in pixels, and how far to the side the disk goes */
  const makeRoom = (down, aside) => { below = down; beside = aside; };
  function resize(w, h, quality = 1) { if (size === (size = `${w} ${h} ${quality} ${window.devicePixelRatio}`)) return; W = w; H = h; gl.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2) * quality); gl.setSize(w, h, false); camera.aspect = w / h; }

  function update(dt, story, along = 0) {
    shared.time.value += dt; power += (powerTo - power) * (1 - Math.exp(-dt * (powerTo < power ? 9 : 2.6))); shared.power.value = power;
    const k = Math.min(5, Math.floor(story)), f = ease(clamp(story - k)), shots = W / H < 0.9 ? SHOTS.tall : SHOTS.wide, A = shots[k], B = shots[k + 1], near = 1 - clamp(Math.abs(story - 1));
    pointer.x = mix(pointer.x, pointer.tx, 0.05); pointer.y = mix(pointer.y, pointer.ty, 0.05);
    eye.set(...A.eye.map((v, i) => mix(v, B.eye[i], f))); look.set(...A.look.map((v, i) => mix(v, B.look[i], f)));
    if (near > 0) { const z = mix(-0.25, 1.35, ease(along)) * near; eye.z += z; look.z += z; } // follows the arm outwards
    camera.fov = mix(A.lens, B.lens, f) * (W / H < 0.9 ? 1 : clamp(1.5 / camera.aspect, 1, k + f > 2.5 && k + f < 3.5 ? 1.7 : 1.3)); camera.clearViewOffset(); camera.updateProjectionMatrix(); shared.pixel.value = (2 * Math.tan((camera.fov * Math.PI) / 360)) / (H * gl.getPixelRatio()); camera.position.set(eye.x + pointer.x * 0.12, eye.y + pointer.y * 0.06, eye.z); camera.lookAt(look);
    let need = 0; if (below) { // the top of the rim, as it would be drawn, has to come after the last line
      let top = 1; camera.updateMatrixWorld(); for (let i = 0; i < 48; i++) { ring.set(Math.cos(i / 48 * TAU) * EDGE, 0, Math.sin(i / 48 * TAU) * EDGE).applyMatrix4(camera.matrixWorldInverse); if (ring.z < -0.1) top = Math.min(top, (1 - ring.applyMatrix4(camera.projectionMatrix).y) / 2); }
      need = Math.max(0, mix(below[k], below[k + 1], f) / H - top);
    }
    moved = below ? moved + (need - moved) * (1 - Math.exp(-dt * 9)) : 0; if (moved > 0.0005 || beside) camera.setViewOffset(W, H, beside ? -mix(beside[k], beside[k + 1], f) * W : 0, -moved * H, W, H);

    if (trip) { trip.t += dt / trip.slow; const n = trip.pages.length, now = TIMES.findLastIndex((t) => trip.t >= t); if (trip.pages[n - 1]) turnTo = trip.t > TIMES[1] * 0.6 ? facing(trip.pages[n - 1]) : turnTo; at = Math.min(now, n - 1, 2); trip.pages.forEach((p, i) => { p.toGlow = i <= at ? (i === at ? 0.6 : 0.12) : 0; }); if (trip.t > 2.4) { for (const p of trip.pages) p.toGlow = 0.05; } }
    turnTo += drift * dt * power;
    // The disk is heavy: it takes a moment to start, and it doesn't stop dead
    spin += ((turnTo - turn) * 46 - spin * 12.5) * dt * clamp(power * 1.6); if (power < 0.5) spin *= 1 - dt * 1.5; turn += spin * dt; disk.rotation.y = -turn;
    carriage.position.z = mix(carriage.position.z, PLACES[at] - 0.02, 1 - Math.exp(-dt * 9)); shared.carriage.value = carriage.position.z; shared.arm.value = 1;

    const quick = 1 - Math.exp(-dt * 7), slow = 1 - Math.exp(-dt * 3.2); let a = 0, b = 0;
    const set = (to, n, p, r) => { to.angle.setXY(n, p.a, p.w); to.radius.setXY(n, r[0], r[1]); to.look.setXYZW(n, p.heat, p.lift, p.glow, p.fill); to.more.setXY(n, p.level === 1 ? p.below : p.cell, p.level); };
    for (const p of seen.values()) {
      p.a += (p.toA - p.a) * quick; p.w += (p.toW - p.w) * quick; p.heat += (p.toHeat - p.heat) * slow; p.glow += ((p.toGlow ?? 0) - p.glow) * quick; p.lift += ((p.toGlow > 0.03 && p.level === 2 ? 0.045 : 0) - p.lift) * quick;
      if (p.gone && p.w < 0.0004) { seen.delete(p.id); continue; }
      if (p.level === 2) set(thin, b++, p, LEAF); else if (a < 24) set(wide, a++, p, p.level ? BRANCH : ROOT);
    }
    if (fallen >= 0) { fallFor += dt; fall = fallFor < 0.7 ? 0 : Math.min(3, (fallFor - 0.7) ** 2 * 1.6); } const w = TAU / LOG_MARKS; for (let i = 0; i < LOG_MARKS && b < 900; i++) { const on = i < marks % LOG_MARKS || marks >= LOG_MARKS, falls = i === fallen, out = falls ? Math.min(0.5, fall * 0.9 + (fallFor > 0.45 ? 0.16 * clamp((fallFor - 0.45) * 4) : 0)) : 0; thin.angle.setXY(b, i * w, w); thin.radius.setXY(b, LOG[0] + out, LOG[1] + out); thin.look.setXYZW(b, on ? 0.3 : 0, falls ? 0.03 - fall : on ? 0.012 : -0.02, falls ? 0.5 : on && power < 0.5 ? 0.25 : 0, 0); thin.more.setXY(b++, -1, 2); }
    wide.g.instanceCount = a; thin.g.instanceCount = b; for (const m of [wide, thin]) for (const n of ["angle", "radius", "look", "more"]) { m[n].clearUpdateRanges(); m[n].addUpdateRange(0, m.g.instanceCount * m[n].itemSize); m[n].needsUpdate = true; }
    // The same as the far end of the floor, after the shader's own finish
    const far = [[0.012, 0.66], [0.016, 0.69], [0.021, 0.715]].map(([off, on]) => { const c = mix(off, on, power); return ((c * (1 + c * 0.12)) / (1 + c * 0.42) * 1.12) ** (1 / 2.2); }); back.setRGB(...far, THREE.LinearSRGBColorSpace); gl.setClearColor(back, 1);
  }

  // The log mark that faces the visitor most
  const nearest = () => { const a = ((FRONT - turn + 0.2) % TAU + TAU) % TAU; return Math.floor((a / TAU) * LOG_MARKS); };
  write("");
  return { resize, makeRoom, update, setTree, setHot, visit, stand, roam, write, dim: () => { trip = null; for (const p of seen.values()) p.toGlow = 0; }, render: () => gl.render(scene, camera), /** Without power, the entry that wasn't finished comes loose, and everything in memory goes cold. */
    setPower: (on, lost) => { powerTo = on ? 1 : 0; fallFor = fall = 0; fallen = lost ? nearest() : -1; if (!on) setHot([], 1); }, setLog: (n) => { marks = n; }, point: (x, y) => { pointer.tx = x; pointer.ty = y; }, busy: () => trip && trip.t < TIMES[2] + 0.3, get power() { return power; } };
}
