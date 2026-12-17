// Makes assets/shapes.json and assets/stencils.json from draw.io's own shape libraries, so that the app
// offers the same shapes under the same names. The result is not kept in this repository: see README.
//
// shapes.json:   [{group, name, style, w, h, label, tags}]
// stencils.json: {"mxgraph.aws4.lambda": "<shape ...>...</shape>", ...}
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { inflateRawSync } from 'node:zlib';
import vm from 'node:vm';

const root = new URL('..', import.meta.url).pathname;
const base = 'https://raw.githubusercontent.com/jgraph/drawio/2b09b3e228467cb4b74c2318ad364d5542ec76fb/src/main/webapp/';
const sources = {
  'js/stencils.min.js': 'd36f8cd1c7e59f884446fa1d9f65b684b705b926e96210d4555b628c03c6b376',
  'js/diagramly/sidebar/Sidebar-AWS4.js': 'f633e20b449058c6cb92f1666db0d9678da09aaa894da82bdcbb01ac96d0bc32',
};
const libraries = { 'aws4.xml': 'aws4', 'flowchart.xml': 'flowchart', 'basic.xml': 'basic' };

async function source(path) {
  const file = `${root}assets/.cache/${path.split('/').pop()}`;
  if (!existsSync(file)) {
    const answer = await fetch(base + path);
    if (!answer.ok) throw new Error(`${path}: ${answer.status}`);
    mkdirSync(`${root}assets/.cache`, { recursive: true });
    writeFileSync(file, Buffer.from(await answer.arrayBuffer()));
  }
  const data = readFileSync(file);
  const sum = createHash('sha256').update(data).digest('hex');
  if (sum !== sources[path]) throw new Error(`${path}: unexpected checksum ${sum}`);
  return data.toString();
}

// The icons: run draw.io's own decoder.
const registry = { loadStencil() { throw new Error('not packed'); } };
vm.runInNewContext(await source('js/stencils.min.js'), {
  mxStencilRegistry: registry, STENCIL_PATH: 'stencils', TextDecoder, Uint8Array, DataView,
  atob, pako: { inflateRaw: a => new Uint8Array(inflateRawSync(a)) },
});
const escape = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/"/g, '&quot;');
function xml(node) {
  let inside = '';
  for (let c = node.firstChild; c; c = c.nextSibling) if (c.nodeName !== 'connections') inside += xml(c);
  const attrs = node.attributes.map(a => ` ${a.name}="${escape(a.value)}"`).join('');
  return inside ? `<${node.nodeName}${attrs}>${inside}</${node.nodeName}>` : `<${node.nodeName}${attrs}/>`;
}
const stencils = {}, shapes = [];
const size = {};
for (const [file, name] of Object.entries(libraries)) {
  const library = registry.loadStencil(`stencils/${file}`).documentElement;
  for (let c = library.firstChild; c; c = c.nextSibling) {
    if (c.nodeName !== 'shape') continue;
    const key = `${library.getAttribute('name')}.${c.getAttribute('name')}`.toLowerCase().replace(/ /g, '_');
    stencils[key] = xml(c);
    size[key] = { library: name, name: c.getAttribute('name'), w: +(c.getAttribute('w') ?? 100), h: +(c.getAttribute('h') ?? 100) };
  }
}

for (const [name, style, w, h, tags] of JSON.parse(readFileSync(`${root}tools/general.json`)))
  shapes.push({ group: 'General', name, style, w, h, label: name === 'Text' ? 'Text' : '', tags });
for (const [key, s] of Object.entries(size))
  if (s.library === 'flowchart')
    shapes.push({ group: 'Flowchart', name: s.name, style: `html=1;whiteSpace=wrap;strokeWidth=2;shape=${key};`,
      w: Math.round(s.w), h: Math.round(s.h), label: '', tags: '' });

// The AWS palette: run draw.io's own code, with a sidebar that only writes down what it is asked to add.
class Sidebar {
  setCurrentSearchEntryLibrary() {}
  getTagsForStencil(_, name, more) { return [name.replace(/_/g, ' '), more ?? '']; }
  createVertexTemplateEntry(style, w, h, label, name, _a, _b, tags) { return { name, style, w, h, label: label ?? '', tags: tags ?? '' }; }
  createEdgeTemplateEntry() { return null; }
  addPaletteFunctions(id, title, _, entries) {
    for (const e of entries) if (e) shapes.push({ group: title.replace('AWS / ', 'AWS '), ...e, name: (e.name ?? '').trim() });
  }
}
vm.runInNewContext(await source('js/diagramly/sidebar/Sidebar-AWS4.js'), { Sidebar, mxConstants: { STYLE_SHAPE: 'shape' } });
new Sidebar().addAWS4Palette();

const used = s => [...s.matchAll(/(?:shape|resIcon|prIcon|grIcon)=(mxgraph\.[\w.-]+)/g)].map(m => m[1]);
const drawn = new Set(['resourceIcon', 'productIcon', 'group', 'groupCenter', 'group2'].map(n => `mxgraph.aws4.${n}`));
const common = 'aws amazon web service ';
for (const s of shapes) s.tags = s.tags.replace(common, '').trim();
const missing = [...new Set(shapes.flatMap(s => used(s.style)).filter(n => !drawn.has(n) && !stencils[n]))];
writeFileSync(`${root}assets/shapes.json`, JSON.stringify(shapes));
writeFileSync(`${root}assets/stencils.json`, JSON.stringify(stencils));
console.log(`${shapes.length} shapes, ${Object.keys(stencils).length} drawings` + (missing.length ? `; no drawing for: ${missing.join(' ')}` : ''));
