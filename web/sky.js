// LeakD Env Logger - by Prostone - leakd.fr
'use strict';

const PLACES = {
  alps: { lat: 46.0, lst: 303, look: 211, land: 'alps.webp', size: [2560, 800], top: .665, horizon: .13, faint: 8.2, stars: 1, milky: 1 },
  ortler: { lat: 46.5, lst: 131, look: 232, land: 'ortler.webp', size: [2560, 860], top: .56, horizon: .16, faint: 6.0, stars: .62, milky: .10 },
  smoky: { lat: 35.65, lst: 225, look: 247, land: 'smoky.webp', size: [2560, 700], top: .60, horizon: .25, faint: 5.4, stars: .55, milky: .05,
    more: [[167.5, 6.6, -1.9, .8]] },
  iceland: { lat: 64.87, lst: 118, look: 352, land: 'iceland.webp', size: [2560, 700], top: .60, horizon: .17, faint: 7.0, stars: .60, milky: .42 },
  evening: { lat: 28.4, lst: 305, look: 44, land: 'evening.webp', size: [2560, 860], top: .43, horizon: .22, faint: 3.6, stars: .30, milky: 0, still: true },
};

const Sky = (() => {
  const SPEED = 6, SPAN = 20 * 60, DISSOLVE = 6;
  const rad = Math.PI / 180;

  const COMMON = `#version 300 es
precision highp float;
float hash(vec2 p) { vec3 q = fract(vec3(p.xyx) * .1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float noise(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3. - 2. * f);
  return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y); }
float fbm(vec2 p) { float v = 0., a = .5; for (int i = 0; i < 4; i++) { v += a * noise(p); p = mat2(1.6, 1.2, -1.2, 1.6) * p + 7.3; a *= .5; } return v; }
// Kasten and Young: how much more air there is towards the horizon.
float airmass(float up) { float a = max(up, 0.); return 1. / (a + .15 * pow(degrees(asin(min(a, 1.))) + 3.885, -1.253)); }
const vec3 AIR = vec3(.075, .115, .20);
vec3 film(vec3 l) { vec3 c = pow(1. - exp(-l), vec3(1. / 2.2)); return mix(c, c * c * (3. - 2. * c), .55); }
`;

  const QUAD = `#version 300 es
in vec2 at; out vec2 uv; void main() { uv = at * .5 + .5; gl_Position = vec4(at, 0, 1); }`;

  const BACK = COMMON + `
in vec2 uv; out vec4 ink;
uniform vec2 size; uniform float focal, time, dpr; uniform mat3 cam, gal; uniform float milky, sun;
uniform sampler2D galaxy, allsky, curtain;
const float PI = 3.14159265;
vec3 ramp(float x, vec3 a, vec3 b, vec3 c, vec3 d, vec3 e, vec4 s) {
  vec3 v = mix(a, b, smoothstep(0., s.x, x)); v = mix(v, c, smoothstep(s.x * .55, s.y, x)); v = mix(v, d, smoothstep(s.y * .6, s.z, x)); return mix(v, e, smoothstep(s.z * .55, s.w, x)); }
void main() {
  vec2 px = (uv - .5) * size; vec3 d = normalize(cam * vec3(px / focal, 1.)); float up = d.z, alt = degrees(asin(up));
  float air = airmass(up); vec3 clear = exp(-AIR * air);
  vec3 g = gal * d; float l = degrees(atan(g.y, g.x)), b = degrees(asin(clamp(g.z, -1., 1.)));
  // The Galaxy: the fine map where there is one, the small one elsewhere; both hold square roots.
  vec3 wide = textureLod(allsky, vec2(l / 360. + .5, .5 - b / 180.), 0.).rgb; wide *= wide;
  vec2 f = vec2((l + 32.) / 140., (30. - b) / 60.); vec3 fine = textureLod(galaxy, f, log2(max(20. / (focal * PI / 180.), 1.))).rgb; fine *= fine;
  vec2 e = smoothstep(vec2(0.), vec2(.07, .16), f) * smoothstep(vec2(0.), vec2(.07, .16), 1. - f);
  vec3 way = mix(wide, fine, e.x * e.y) * .5;
  float mid = atan(cam[2].x, cam[2].y), az = atan(d.x, d.y) - mid; az = mid + atan(sin(az), cos(az)); vec3 v; // no seam due south
  float low = exp(-max(alt, 0.) / 7.), hug = exp(-max(alt, 0.) / 3.2);
#if PLACE == 0 // No moon: airglow, brightest a hand above the horizon, in slow uneven bands.
    float rhijn = 1. / sqrt(1. - .972 * (1. - up * up)); vec2 q = d.xy / (up + .16);
    float bands = fbm(q * vec2(1.1, 2.6) + vec2(time * .0021, time * .0012)) * .8 + fbm(q * 5. + 3.1) * .25;
    vec3 glow = vec3(.38, .50, .46) * rhijn * (.40 + bands * 1.1) * .0100 + vec3(.0085, .0120, .0200);
    v = glow * exp(-AIR * vec3(.8, .8, .62) * air) * 1.12;
    way = max(way - .0020, 0.); float luma = dot(way, vec3(.3, .6, .1));
    way = mix(vec3(luma), way, 1.18) * vec3(.98, 1., 1.06) * (.60 + 1.05 * smoothstep(.004, .085, luma)); // the contrast a long exposure keeps
    v += max(way, 0.) * milky * exp(-AIR * vec3(1., .85, .72) * air) * 2.0;
    v += vec3(.027, .026, .025) * low * (.30 + .70 * exp(-pow(sin((az - 3.73) * .5) * 3.2, 2.))) + vec3(.034, .020, .010) * hug * exp(-pow(sin((az - 3.56) * .5) * 6., 2.));
#elif PLACE == 1 // Full moon: air scatters it as it does the sun, blue and even.
    float t = pow(1. - clamp(up, 0., 1.), 3.2);
    v = mix(vec3(.0100, .0240, .0570), vec3(.046, .086, .150), t) + vec3(.018, .026, .034) * low;
    v *= .92 + .16 * fbm(vec2(az * 3., alt * .09)); v += way * milky;
#elif PLACE == 2 // The sun a hand below the horizon.
    float side = cos(az - sun) * .5 + .5; float x = alt + (1. - side) * 6.;
    v = ramp(max(x, 0.), vec3(.52, .185, .080), vec3(.42, .205, .105), vec3(.165, .160, .160), vec3(.034, .068, .132), vec3(.0080, .0180, .052), vec4(9., 17., 30., 56.));
    v *= mix(.60, 1., pow(side, 1.5)); v *= .96 + .08 * fbm(vec2(az * 2.5, alt * .22)); v += way * milky;
#elif PLACE == 4 // Evening, away from the sun: the last light on the haze of the hills, graded warm.
    v = ramp(max(alt, 0.), vec3(.250, .118, .062), vec3(.200, .096, .056), vec3(.104, .058, .043), vec3(.044, .029, .025), vec3(.0170, .0128, .0122), vec4(7., 15., 30., 60.));
    v *= .94 + .12 * fbm(vec2(az * 2.2, alt * .16));
#else // Aurora: vertical sheets of light along the magnetic field, lower edge about 100 km up.
    v = vec3(.0052, .0086, .0132) * (1. + 1.6 * low) + way * milky * clear * 1.1;
    float tg = up / max(length(d.xy), .02), at = (az - mid) / 2.6 + .5; vec3 a = vec3(0.);
    float jig = hash(gl_FragCoord.xy) * .85;
    for (int i = 0; i < 56; i++) {
      float s = (float(i) + jig) / 56.; float km = 90. + 760. * s * s; vec4 c = texture(curtain, vec2(at, s));
      float h = km * tg + km * km / 12742.; float dk = 1520. * s / 56.;
      float edge = smoothstep(95., 102. + c.b * 5., h); float green = edge * (.45 * exp(-max(h - 103., 0.) / 11.) + .62 * exp(-max(h - 104., 0.) / (16. + 46. * c.g))); float red = smoothstep(140., 215., h) * exp(-max(h - 215., 0.) / 55.);
      float pink = smoothstep(88., 95., h) * (1. - smoothstep(97., 106., h));
      a += c.r * (vec3(.135, 1., .40) * green + vec3(.30, .05, .25) * red * (.10 + .62 * c.g) + vec3(.55, .06, .50) * pink * c.g * .5) * dk; }
    a *= exp(-AIR * air * 1.2); a = pow(a, vec3(1.22)); v += a * .0150 + vec3(.42, .75, .60) * pow(max(a.g - 9., 0.) * .017, 1.5);
#endif
  vec3 c = film(v * 1.5); float grain = hash(gl_FragCoord.xy + 17.) + hash(gl_FragCoord.yx + 91.) - 1.;
  c += grain * .0085; ink = vec4(c, 1.); }`;

// leakd.fr
  const CURTAIN = COMMON + `
in vec2 uv; out vec4 ink; uniform float time, north;
void main() {
  float a = (uv.x - .5) * 2.6 + north, s = uv.y, km = 90. + 760. * s * s; vec2 p = vec2(sin(a), cos(a)) * km; float t = time; vec4 o = vec4(0.);
  for (int k = 0; k < 2; k++) { float n = float(k);
    float x = p.x * .0042 + n * 5.7; float fold = (noise(vec2(x + t * .010, n * 3. + t * .017)) - .5) * 190. + (noise(vec2(x * 3.1 - t * .021, n + t * .03)) - .5) * 86. + (noise(vec2(x * 9. + t * .05, n * 2. + t * .06)) - .5) * 22.;
    float off = p.y - (215. + n * 190. + fold + p.x * .20); float w = 6. + 16. * s;
    float sheet = exp(-off * off / (w * w)) + .10 * exp(-off * off / (w * w * 34.));
    float live = smoothstep(.30, .78, noise(vec2(p.x * .0062 - t * .013 + n * 9.1, t * .011 + n)));
    float r = noise(vec2(p.x * .11 + t * .16 + n * 4., t * .09)) * .55 + noise(vec2(p.x * .33 - t * .22, n * 7. + t * .13)) * .45;
    float ray = mix(.55, smoothstep(.18, .85, r) * 1.7, .75);
    float w2 = (1. - n * .45) * live * ray * sheet; o.r += w2; o.g = max(o.g, live * ray * .62 * sheet); o.b = max(o.b, noise(vec2(p.x * .05, t * .1)) * sheet); }
  ink = vec4(clamp(o.r * .62, 0., 1.), clamp(o.g, 0., 1.), o.b, 1.); }`;

  const STAR = COMMON + `
in vec2 where; in vec2 what; out vec3 tint; out float spread, flux, wide;
uniform mat3 eq; uniform mat3 cam; uniform vec2 size; uniform float focal, dpr, gain, faint, clock, calm;
vec3 body(float bv) { return bv < .4 ? mix(vec3(.62, .75, 1.), vec3(1., .98, .97), clamp((bv + .3) / .7, 0., 1.)) : bv < 1.2 ? mix(vec3(1., .98, .97), vec3(1., .79, .52), (bv - .4) / .8) : mix(vec3(1., .79, .52), vec3(1., .60, .30), clamp((bv - 1.2) / .7, 0., 1.)); }
void main() {
  float ra = where.x * 6.2831853, dec = (where.y - .5) * 3.14159265; vec3 d = eq * vec3(cos(dec) * cos(ra), cos(dec) * sin(ra), sin(dec));
  vec3 c = d * cam; float mag = what.x * 255. / 24. - 2.; gl_Position = vec4(2, 2, 2, 1); gl_PointSize = wide = 1.; tint = vec3(0); spread = 1.; flux = 0.;
  if (c.z < .2 || d.z < .01 || mag > faint) return;
  vec2 px = c.xy / c.z * focal; if (abs(px.x) > size.x * .5 + 40. || abs(px.y) > size.y * .5 + 40.) return;
  float air = airmass(d.z); vec3 clear = exp(-AIR * (air - .6)); float id = float(gl_VertexID);
  // Air makes a star flicker, the more the lower it stands; low bright ones flash in colour.
  float shake = (.05 + .55 * exp(-degrees(asin(d.z)) / 13.)) * calm; vec3 ph = id * vec3(1.7, 1.7, 1.7) + vec3(0., .5, 1.1) * shake * 1.6; float w = 5. + 7. * fract(id * .618);
  vec3 tw = 1. + shake * (sin(clock * w + ph) * .6 + sin(clock * w * 1.73 + ph * 2.3) * .4);
  flux = gain * pow(10., -.47 * (mag - 4.6)) * .42 * (1. - smoothstep(faint - 1.1, faint, mag) * .6);
  tint = mix(vec3(1.), body(what.y * 2.55 - .5), .88) * clear * tw;
  spread = clamp(size.y / dpr / 1000., 1., 1.5); float r = min((2.4 + 3.6 * pow(flux, .40)) * spread, 40.);
  gl_PointSize = wide = ceil(r * 2. * dpr); gl_Position = vec4(px / size * 2., 0, 1); }`;
  const STARLIGHT = COMMON + `
in vec3 tint; in float spread, flux, wide; out vec4 ink; uniform float dpr;
void main() { float r = length(gl_PointCoord - .5) * wide / dpr / spread;
  float R = wide * .5 / dpr / spread, core = exp(-r * r / .72) / spread, wing = .020 * pow(max(1. - r / R, 0.), 2.) / pow(1. + r * r / 1.7, 1.35);
  vec3 l = flux * (tint * core + tint * tint * wing); ink = vec4(pow(1. - exp(-l * 1.5), vec3(1. / 2.2)), 1.); }`;

  const LAND = COMMON + `
in vec2 uv; out vec4 ink; uniform sampler2D land; uniform vec2 size; uniform vec4 box; uniform float dpr, glowing;
void main() {
  vec2 page = vec2(uv.x, 1. - uv.y) * size / dpr; vec2 t = (page - box.xy) / box.zw; if (t.y < 0.) discard;
  vec4 s = textureLod(land, vec2(t.x, min(t.y, .998)), max(log2(float(textureSize(land, 0).x) / (box.z * dpr)), 0.));
  vec3 v = pow(s.rgb, vec3(2.2)); float y = dot(v, vec3(.3, .6, .1)); float down = clamp(t.y, 0., 1.);
#if PLACE == 0
  v = pow(v, vec3(1.15)) * vec3(.086, .102, .126) + vec3(.0030, .0040, .0060) * (1. - down * .5) + vec3(.0060, .0052, .0045) * exp(-down * 6.); v *= mix(1., .55, smoothstep(.30, .9, down));
#elif PLACE == 1
  v = pow(v, vec3(1.18)) * vec3(.300, .385, .500) + vec3(.0024, .0052, .0110); v *= mix(1., .80, smoothstep(.45, 1., down));
#elif PLACE == 2
  float hot = smoothstep(.02, .30, y); v = v * mix(vec3(.42, .50, .66), vec3(.47, .34, .40), hot); v = mix(v, vec3(dot(v, vec3(.3, .6, .1))) * vec3(.80, .95, 1.30), .25 * (1. - hot)) + vec3(.0012, .0020, .0044);
#elif PLACE == 4
  v = pow(v, vec3(1.12)) * mix(vec3(.250, .165, .125), vec3(.400, .235, .150), smoothstep(.05, .45, y)) + vec3(.0120, .0072, .0052) * (.4 + .6 * down);
#else
  vec3 lit = vec3(.052, .064, .084) + vec3(.048, .150, .090) * glowing; v = pow(v, vec3(1.22)) * lit + vec3(.0009, .0024, .0030); v *= mix(1., .70, smoothstep(.40, 1., down));
#endif
  vec3 c = film(v * 1.5) + (hash(gl_FragCoord.xy + 5.) + hash(gl_FragCoord.yx + 57.) - 1.) * .006;
  ink = vec4(c, s.a); }`;

// by Prostone
  const COPY = COMMON + `
in vec2 uv; out vec4 ink; uniform sampler2D now, was; uniform float mixed, cap, soft, dpr; uniform vec2 size; uniform vec4 glass[5]; uniform float fades[5];
vec3 at(vec2 p) { return mixed < 1. ? mix(texture(was, p).rgb, texture(now, p).rgb, mixed) : texture(now, p).rgb; }
void main() {
  vec3 c = at(uv); vec2 page = vec2(uv.x, 1. - uv.y) * size / dpr; float under = 0.;
  for (int i = 0; i < 5; i++) { vec4 g = glass[i]; vec2 d = min(page - g.xy, g.zw - page); under = max(under, clamp(min(d.x, page.y - g.y) + .5, 0., 1.) * clamp((g.w - page.y) / max(fades[i], 1.) + .5 / max(fades[i], 1.), 0., 1.)); }
  if (under > 0.) { vec3 g = c;
    if (soft > 0.) { g = vec3(0.); float turn = hash(gl_FragCoord.xy) * 6.2832; for (int i = 0; i < 24; i++) { float a = float(i) * 2.39996 + turn; g += at(uv + vec2(cos(a), sin(a)) * sqrt((float(i) + .5) / 24.) * soft * dpr / size); } g /= 24.; }
    // Darks and middle tones stay as they are; what is brighter bends towards the cap.
    float top = max(max(g.r, g.g), max(g.b, .001)), knee = cap * .55, held = top < knee ? top : knee + (cap - knee) * (1. - exp((knee - top) / (cap - knee))); c = mix(c, g * held / top, under); }
  ink = vec4(c, 1.); }`;

  const STREAKV = `#version 300 es
in vec2 at; out vec2 q; uniform vec2 size, from, to; uniform float wide, dpr;
void main() { vec2 d = to - from; float n = length(d); vec2 u = d / n, v = vec2(-u.y, u.x); float s = mix(-wide, n + wide, at.x * .5 + .5), w = at.y * wide; q = vec2(s / n, w / dpr);
  vec2 p = from + u * s + v * w; gl_Position = vec4(p.x / size.x * 2. - 1., 1. - p.y / size.y * 2., 0, 1); }`;
  const STREAK = COMMON + `
in vec2 q; out vec4 ink; uniform float t, life, power, span, dpr; uniform sampler2D land; uniform vec2 size; uniform vec4 box; uniform float bend; uniform vec4 glass[5];
float light(float s) { s = clamp(s, 0., 1.); float rise = smoothstep(0., .62, s) * (.12 + .88 * s), fall = 1. - smoothstep(.80, 1., s); return (rise + .9 * exp(-pow((s - .80) / .055, 2.)) * bend) * fall; }
void main() {
  // Ahead of the head only its round glow; behind it the light it left, by age.
  float head = min(t / life, 1.), s = min(q.x, head), px = span / dpr, front = max(q.x - head, 0.) * px, r = length(vec2(q.y, front)), age = max(t - max(s, 0.) * life, 0.);
  if (s < -.01) discard; float l = light(s), hot = exp(-age / .060), train = exp(-age / (.14 + .42 * bend)) * .13 * (1. - exp(-age / .05)) * smoothstep(0., .02, head - q.x) * smoothstep(.15, .7, s);
  float thin = .52 + .16 * l * sqrt(power), line = exp(-r * r / (2. * thin * thin)), veil = .010 / (1. + r * r / 3.), drift = 1. + age * .55, soft = exp(-r * r / (2. * thin * thin * drift * drift)) / drift;
  vec3 green = vec3(.34, 1., .62), white = vec3(1., .985, .95), warm = vec3(1., .80, .60);
  vec3 c = mix(green, white, smoothstep(.22, .74, s)); c = mix(c, warm, smoothstep(.84, 1., s) * .6);
  float d = (q.x - head) * px; float bulb = exp(-(d * d * .30 + q.y * q.y) / (.9 + .8 * power)) * light(head) * step(t, life);
  vec3 v = c * l * power * (hot * (line + veil) + train * soft * vec3(.75, 1., .85)) * 1.9 + mix(green, white, .8) * bulb * power * .8;
  vec2 page = vec2(gl_FragCoord.x, size.y - gl_FragCoord.y) / dpr; vec2 k = (page - box.xy) / box.zw; float hill = k.y < 0. ? 0. : texture(land, vec2(k.x, min(k.y, .99))).a;
  for (int i = 0; i < 5; i++) { vec4 g = glass[i]; if (page.x > g.x && page.y > g.y && page.x < g.z && page.y < g.w) hill = max(hill, .8); }
  ink = vec4(film(v) * (1. - hill), 1.); }`;

  let gl = null, canvas = null, place = null, ready = false, P = {}, buf = {}, tex = {}, target = [], W = 0, H = 0, dpr = 1, focal = 1, box = [0, 0, 1, 1];
  let count = 0, starBytes = null, started = 0, timer = 0, frame = 0, meteor = null, meteorTimer = 0, on = true, hush = false, cover = 0, last = null, onready = null, mixAt = 0, base = 0;
  const glass = new Float32Array(20), fades = new Float32Array(5); let rects = [], stale = true, skipped = 0, cap = .42, soft = 0;
  const reduce = matchMedia('(prefers-reduced-motion: reduce)');

  const program = (vs, fs) => {
    const p = gl.createProgram();
    for (const [kind, text] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
      const s = gl.createShader(kind); gl.shaderSource(s, text); gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw Error('sky: ' + gl.getShaderInfoLog(s));
      gl.attachShader(p, s); gl.deleteShader(s);
    }
    gl.bindAttribLocation(p, 0, vs === STAR ? 'where' : 'at'); gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw Error('sky: ' + gl.getProgramInfoLog(p));
    const at = {}; for (let i = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS) - 1; i >= 0; i--) { const n = gl.getActiveUniform(p, i).name.replace('[0]', ''); at[n] = gl.getUniformLocation(p, n); }
    return { p, at };
  };

// made by Prostone - leakd.fr
  const file = async name => { const r = await fetch(asset(name)); if (!r.ok) throw Error('sky: no ' + name); return r; };
  const picture = async name => createImageBitmap(await (await file(name)).blob(), { premultiplyAlpha: 'none', colorSpaceConversion: 'none' });
  const breath = () => new Promise(ok => setTimeout(ok, 0));
  const upload = (img, alpha, repeat) => {
    const t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t); gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.texImage2D(gl.TEXTURE_2D, 0, alpha ? gl.RGBA8 : gl.RGB8, alpha ? gl.RGBA : gl.RGB, gl.UNSIGNED_BYTE, img); gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, repeat ? gl.REPEAT : gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE); img.close(); return t;
  };
  const surface = (w, h, old) => {
    if (old) { gl.deleteTexture(old.t); gl.deleteFramebuffer(old.f); }
    const t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t); gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA8, w, h);
    for (const k of [gl.TEXTURE_MIN_FILTER, gl.TEXTURE_MAG_FILTER]) gl.texParameteri(gl.TEXTURE_2D, k, gl.LINEAR); for (const k of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T]) gl.texParameteri(gl.TEXTURE_2D, k, gl.CLAMP_TO_EDGE);
    const f = gl.createFramebuffer(); gl.bindFramebuffer(gl.FRAMEBUFFER, f); gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, 0); return { t, f, w, h };
  };

  function dress(name) {
    const id = Object.keys(PLACES).indexOf(name), with_ = text => text.replace('precision highp float;', 'precision highp float;\n#define PLACE ' + id);
    for (const k of ['back', 'land']) if (P[k]) gl.deleteProgram(P[k].p);
    P.back = program(QUAD, with_(BACK)); P.land = program(QUAD, with_(LAND)); if (id === 3 && !P.curtain) P.curtain = program(QUAD, CURTAIN);
  }

  function build() {
    P.copy = program(QUAD, COPY); P.streak = program(STREAKV, STREAK);
    P.star = program(STAR, STARLIGHT);
    buf.quad = gl.createVertexArray(); gl.bindVertexArray(buf.quad); const q = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, q); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);

    gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    target = []; W = H = 0; tex = {};
    const none = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, none); gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(4)); tex.none = none;
    buf.curtain = surface(720, 56);
  }

  function loadStars(more) {
    const extra = (more || []).map(s => [s[0] / 360 * 65535, (s[1] + 90) / 180 * 65535, (s[2] + 2) * 24, (s[3] + .5) * 100]);
    const b = new Uint8Array(starBytes.byteLength + extra.length * 6); const v = new DataView(b.buffer);
    extra.forEach((s, i) => { v.setUint16(i * 6, s[0], true); v.setUint16(i * 6 + 2, s[1], true); v.setUint8(i * 6 + 4, s[2]); v.setUint8(i * 6 + 5, s[3]); });
    b.set(new Uint8Array(starBytes), extra.length * 6); count = b.length / 6;
    if (!buf.stars) buf.stars = gl.createVertexArray(); gl.bindVertexArray(buf.stars); if (buf.data) gl.deleteBuffer(buf.data); buf.data = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf.data); gl.bufferData(gl.ARRAY_BUFFER, b, gl.STATIC_DRAW);
    const a = gl.getAttribLocation(P.star.p, 'where'), m = gl.getAttribLocation(P.star.p, 'what'); gl.enableVertexAttribArray(a); gl.enableVertexAttribArray(m);
    gl.vertexAttribPointer(a, 2, gl.UNSIGNED_SHORT, true, 6, 0); gl.vertexAttribPointer(m, 2, gl.UNSIGNED_BYTE, true, 6, 4);
  }

  function measure() {
    const w = innerWidth, h = innerHeight; dpr = Math.min(devicePixelRatio || 1, 2, Math.sqrt(4.2e6 / (w * h))); const pw = Math.max(1, Math.round(w * dpr)), ph = Math.max(1, Math.round(h * dpr));
    if (pw !== W || ph !== H) { W = canvas.width = pw; H = canvas.height = ph; target = [surface(W, H, target[0]), surface(W, H, target[1])]; last = null; }
    focal = Math.max(W / (2 * Math.tan(42 * rad)), H / (2 * Math.tan(31 * rad)));
    const p = PLACES[place], wide = w > 900 ? Math.max(w, h * 1.5) : Math.max(w, h * .85), tall = wide * p.size[1] / p.size[0], open = w > 900 ? .68 : .5;
    box = [Math.min(0, Math.max(w - wide, w * open - wide * .6)), Math.max(h * (w > 900 ? p.top : .86), h - tall + 1), wide, tall];
    for (let i = 0; i < 5; i++) { const r = rects[i] || [-9, -9, -9, -9]; glass.set(r.slice(0, 4), i * 4); fades[i] = r[4] || 1; }
  }

// LeakD Env Logger
  const mat = {
    sky: (lat, lst) => { const s = Math.sin(lat * rad), c = Math.cos(lat * rad), a = Math.sin(lst * rad), b = Math.cos(lst * rad); return [-a, -s * b, c * b, b, -s * a, c * a, 0, c, s]; },
    look: (az, alt) => { const s = Math.sin(az), c = Math.cos(az), u = Math.sin(alt), v = Math.cos(alt); return [c, -s, 0, -s * u, -c * u, v, s * v, c * v, u]; },
    mul: (a, b) => { const o = []; for (let j = 0; j < 3; j++) for (let i = 0; i < 3; i++) o.push(a[i] * b[j * 3] + a[i + 3] * b[j * 3 + 1] + a[i + 6] * b[j * 3 + 2]); return o; },
    turn: a => [a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]],
  };
  const GAL = [-.0548755604, .4941094279, -.8676661490, -.8734370902, -.4448296300, -.1980763734, -.4838350155, .7469822445, .4559837762];

  const bind = (unit, t) => { gl.activeTexture(gl.TEXTURE0 + unit); gl.bindTexture(gl.TEXTURE_2D, t); return unit; };
  function paint(into, now, passage) {
    const p = PLACES[place], id = Object.keys(PLACES).indexOf(place), lst = p.lst + (passage - SPAN / 2) * SPEED * 15 / 3600;
    const alt = Math.atan((.5 - (innerWidth > 900 ? p.horizon : .06)) * H / focal), open = innerWidth > 900 ? .68 : .5, az = p.look * rad - Math.atan((open - .5) * W / focal * Math.cos(alt));
    const eq = mat.sky(p.lat, lst), cam = mat.look(az, alt), gal = mat.mul(GAL, mat.turn(eq)); let u;
    gl.disable(gl.BLEND); gl.bindVertexArray(buf.quad);
    if (id === 3) {
      gl.bindFramebuffer(gl.FRAMEBUFFER, buf.curtain.f); gl.viewport(0, 0, buf.curtain.w, buf.curtain.h); gl.useProgram(P.curtain.p); u = P.curtain.at;
      gl.uniform1f(u.time, now + 40); gl.uniform1f(u.north, az); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }
    gl.bindFramebuffer(gl.FRAMEBUFFER, into); gl.viewport(0, 0, W, H);
    gl.useProgram(P.back.p); u = P.back.at; gl.uniform2f(u.size, W, H); gl.uniform1f(u.focal, focal); gl.uniform1f(u.time, now); gl.uniform1f(u.dpr, dpr); gl.uniform1f(u.milky, p.milky); gl.uniform1f(u.sun, 303 * rad);
    gl.uniformMatrix3fv(u.cam, false, cam); gl.uniformMatrix3fv(u.gal, false, gal);
    gl.uniform1i(u.galaxy, bind(0, tex.galaxy || tex.none)); gl.uniform1i(u.allsky, bind(1, tex.allsky || tex.none)); gl.uniform1i(u.curtain, bind(2, buf.curtain.t)); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    if (count) {
      gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_COLOR); gl.bindVertexArray(buf.stars); gl.useProgram(P.star.p); u = P.star.at;
      gl.uniformMatrix3fv(u.eq, false, eq); gl.uniformMatrix3fv(u.cam, false, cam); gl.uniform2f(u.size, W, H); gl.uniform1f(u.focal, focal); gl.uniform1f(u.dpr, dpr); gl.uniform1f(u.gain, p.stars); gl.uniform1f(u.faint, p.faint);
      gl.uniform1f(u.clock, now % 1000); gl.uniform1f(u.calm, reduce.matches || hush || cover > .97 ? 0 : 1); gl.drawArrays(gl.POINTS, 0, count); gl.bindVertexArray(buf.quad);
    }
    if (tex.land) {
      gl.enable(gl.BLEND); gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA); gl.useProgram(P.land.p); u = P.land.at; gl.uniform1i(u.land, bind(0, tex.land)); gl.uniform2f(u.size, W, H); gl.uniform4fv(u.box, box); gl.uniform1f(u.dpr, dpr);
      gl.uniform1f(u.glowing, .85 + .18 * Math.sin(now * .13) + .10 * Math.sin(now * .31 + 1)); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }
    gl.disable(gl.BLEND);
  }

  function show(mixed) {
    gl.bindFramebuffer(gl.FRAMEBUFFER, null); gl.viewport(0, 0, W, H); gl.disable(gl.BLEND); gl.bindVertexArray(buf.quad); gl.useProgram(P.copy.p); const u = P.copy.at;
    gl.uniform1i(u.now, bind(0, target[0].t)); gl.uniform1i(u.was, bind(1, mixed < 1 ? target[1].t : target[0].t)); gl.uniform1f(u.mixed, mixed); gl.uniform1f(u.cap, cap); gl.uniform1f(u.soft, soft); gl.uniform1f(u.dpr, dpr); gl.uniform2f(u.size, W, H); gl.uniform4fv(u.glass, glass); gl.uniform1fv(u.fades, fades); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    if (meteor && meteor.t < meteor.life + 1.6) {
      const m = meteor, s = P.streak.at; gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_COLOR); gl.useProgram(P.streak.p); gl.uniform2f(s.size, W, H); gl.uniform2f(s.from, m.from[0] * dpr, m.from[1] * dpr); gl.uniform2f(s.to, m.to[0] * dpr, m.to[1] * dpr);
      gl.uniform1f(s.wide, 22 * dpr); gl.uniform1f(s.t, m.t); gl.uniform1f(s.life, m.life); gl.uniform1f(s.power, m.power); gl.uniform1f(s.bend, m.bend); gl.uniform1f(s.span, m.span * dpr); gl.uniform1f(s.dpr, dpr); gl.uniform4fv(s.box, box); gl.uniform4fv(s.glass, glass);
      gl.uniform1i(s.land, bind(0, tex.land || tex.none)); gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4); gl.disable(gl.BLEND);
    }
  }

  const now = () => performance.now() / 1000;
  function draw() {
    if (!ready || !gl || gl.isContextLost()) return; if (stale) { measure(); stale = false; } const t = now() - started; let passage = (t + base) % SPAN; const round = Math.floor((t + base) / SPAN);
    let mixed = 1; if (round > 0 && passage < DISSOLVE) { const k = passage / DISSOLVE; mixed = k * k * (3 - 2 * k); paint(target[1].f, t, SPAN + passage); }
    paint(target[0].f, t, passage); show(mixed); last = mixed;
  }

// by LeakD
  const moving = () => on && ready && !document.hidden && !reduce.matches && !PLACES[place].still;
  function tick() { clearTimeout(timer); timer = 0; if (!moving()) return; draw(); timer = setTimeout(tick, hush || (cover > .97 && place !== 'iceland') ? 1000 : 200); }
  function wake() { cancelAnimationFrame(frame); clearTimeout(timer); clearTimeout(meteorTimer); timer = 0; if (!ready) return; if (moving()) { tick(); nextMeteor(); } else if (!document.hidden) draw(); }

  function nextMeteor() { clearTimeout(meteorTimer); if (moving()) meteorTimer = setTimeout(() => { fall(); nextMeteor(); }, 8000 + Math.random() * 12000); }
  function fall(given) {
    if (!ready || meteor || (!given && (!moving() || hush))) return; const w = innerWidth, h = innerHeight, split = w > 900 && cover < .97;
    const big = given ? given.big : Math.random() < .16, x = w * (split ? .50 + Math.random() * .46 : .05 + Math.random() * .9), y = h * (.06 + Math.random() * .36);
    const from = [w * .82, -h * .75], a = Math.atan2(y - from[1], x - from[0]) + (Math.random() - .5) * .25, span = Math.min(w, h * 1.6) * (big ? .20 + Math.random() * .12 : .07 + Math.random() * .11);
    meteor = Object.assign({ from: [x, y], to: [x + Math.cos(a) * span, y + Math.sin(a) * span], span, life: big ? .75 + Math.random() * .35 : .28 + Math.random() * .34, power: big ? 2.6 : .55 + Math.random() * .9, bend: big ? 1 : 0, t: 0 }, given || {});
    const t0 = now(); const step = () => { if (!meteor) return; meteor.t = now() - t0; if (gl.isContextLost()) { meteor = null; return; }
      if (meteor.t > meteor.life + (meteor.bend ? 1.5 : .5)) { meteor = null; show(last ?? 1); return; }
      const fading = meteor.t > meteor.life + .1; if (!fading || ++skipped % 4 === 0) show(last ?? 1); requestAnimationFrame(step); };
    requestAnimationFrame(step);
  }

  async function setPlace(name) {
    if (!PLACES[name]) name = 'alps'; const changed = place !== name; place = name; if (!gl || !changed) return;
    const mine = name, p = PLACES[name];
    try {
      const jobs = [picture(p.land), tex.allsky ? null : picture('allsky.webp'), p.milky < .8 || tex.galaxy ? null : picture('galaxy.webp'), starBytes ? null : file('stars.bin').then(r => r.arrayBuffer())];
      const [land, all, fine, bytes] = await Promise.all(jobs); if (place !== mine || !gl || gl.isContextLost()) return;
      if (all) { tex.allsky = upload(all, false, true); await breath(); } if (fine) { tex.galaxy = upload(fine); await breath(); } if (bytes) starBytes = bytes;
      const ground = upload(land, true); await breath(); if (place !== mine || !gl || gl.isContextLost()) return;
      ready = false; if (tex.land) gl.deleteTexture(tex.land); tex.land = ground; dress(name); loadStars(p.more); stale = true; started = now(); base = SPAN * .5; ready = true; meteor = null; draw(); wake(); if (onready) onready(true);
    } catch (e) { ready = false; if (onready) onready(false); console.warn(String(e && e.message || e)); }
  }

  return {
    places: PLACES,
    start(node, name, done) {
      canvas = node; onready = done; place = null;
      gl = canvas.getContext('webgl2', { alpha: false, antialias: false, depth: false, stencil: false, powerPreference: 'low-power' });
      if (!gl) return false;
      try { build(); } catch (e) { console.warn(String(e.message || e)); gl = null; return false; }
      canvas.addEventListener('webglcontextlost', e => { e.preventDefault(); ready = false; clearTimeout(timer); if (onready) onready(false); });
      canvas.addEventListener('webglcontextrestored', () => { const n = place; buf = {}; P = {}; try { build(); place = null; setPlace(n); } catch (e) { gl = null; } });
      let soon = 0; addEventListener('resize', () => { stale = true; cancelAnimationFrame(soon); soon = requestAnimationFrame(draw); });
      document.addEventListener('visibilitychange', wake); reduce.addEventListener('change', wake);
      addEventListener('blur', () => { hush = true; }); addEventListener('focus', () => { if (hush) { hush = false; wake(); } });
      setPlace(name); return true;
    },
    set: setPlace,
    veil(most, blur) { cap = most; soft = blur; stale = true; if (ready && !meteor) draw(); },
    glass(list, part) { rects = list; cover = part; stale = true; if (ready && !meteor) { cancelAnimationFrame(frame); frame = requestAnimationFrame(() => { draw(); wake(); }); } },
    move(v) { on = v; wake(); },
    get running() { return moving(); }, get ready() { return ready; }, fall, draw,
    freeze(t, given) { on = false; wake(); meteor = Object.assign({ t }, given); meteor.t = t; show(1); },
    at(passage) { base = passage; started = now(); draw(); },
  };
})();

// Discord: prostone_hel - leakd.fr
