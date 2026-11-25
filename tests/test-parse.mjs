import { mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createAssert, finish, requireExe, run } from './commons.mjs';

requireExe();
const checks = createAssert();
const dir = mkdtempSync(join(tmpdir(), 'pm-lang-'));
let n = 0;

function page(text) {
  const path = join(dir, `page-${n++}.md`);
  writeFileSync(path, text);
  return path;
}

function parsed(text) {
  const result = run(['parse', page(text)]);
  if (!result.json) console.error(result.stdout, result.stderr, result.spawnError);
  return result;
}

function named(result, name) {
  return result.json.blocks.find((block) => block.name === name);
}

const canonical = parsed(`---
title: Product campaign
product: Tanit
language: English
audience: Content creators
---

# @document.title

\`\`\`ai description
Introduce @product to @audience.
Write in @language.
\`\`\`

\`\`\`cpp
int ordinary = 1;
\`\`\`

\`\`\`image cover
Illustrate @description in a minimalist style.
\`\`\`

\`\`\`excel pricing
Suggest three subscription tiers for @product.
\`\`\`

\`\`\`chart
Show the monthly prices from @pricing.
\`\`\`

\`\`\`speech
@description
\`\`\`

\`\`\`video
Use @cover as the opening frame.
\`\`\`
`);

checks.assert(canonical.status === 0 && canonical.json.ok === true, 'canonical page parses');
checks.assert(canonical.json.inputs.product === 'Tanit', 'front matter product is an input');
checks.assert(canonical.json.document.title === 'Product campaign', 'document title is author metadata');
checks.assert(canonical.json.blocks.length === 6, 'ordinary cpp fence is not a block');
const description = named(canonical, 'description');
const cover = named(canonical, 'cover');
const pricing = named(canonical, 'pricing');
checks.assert(description && description.keyword === 'ai' && description.mode === 'generate' && description.view_only === false, 'ai block generates');
checks.assert(description.references.includes('@product') && description.references.includes('@audience') && description.references.includes('@language'), 'ai block references inputs');
checks.assert(description.dependencies.length === 0, 'input references are not block dependencies');
checks.assert(cover && cover.dependencies.includes('description') && cover.mode === 'generate', 'image prose depends on description');
checks.assert(pricing && pricing.keyword === 'excel' && pricing.dependencies.length === 0, 'excel prose names pricing');
const chart = canonical.json.blocks.find((block) => block.keyword === 'chart');
const speech = canonical.json.blocks.find((block) => block.keyword === 'speech');
const video = canonical.json.blocks.find((block) => block.keyword === 'video');
checks.assert(chart && chart.name === '' && chart.id.startsWith('anon:') && chart.dependencies.includes('pricing'), 'unnamed chart keeps a source id');
checks.assert(speech && speech.mode === 'generate' && speech.view_only === false && speech.dependencies.includes('description'), 'speech of one reference still generates');
checks.assert(video && video.dependencies.includes('cover'), 'video prose depends on cover');

const structured = parsed(`---
title: Launch kit
product: Tanit
budget_eur: 500
features:
  - Screen recording
  - Voice editing
ai:
  version: 1
  defaults:
    model: fast
    auto: false
  blocks:
    cover:
      aspect: "16:9"
    clip:
      start_frame: "@cover"
      duration: 5
items:
  - name: a
    n: 1
  - name: b
    n: 2
---
\`\`\`image cover
Draw @product.
\`\`\`
\`\`\`video clip
Animate.
\`\`\`
`);
checks.assert(structured.status === 0 && structured.json.ok === true, 'nested front matter parses');
if (!structured.json) console.error(structured.stdout, structured.stderr);
checks.assert(structured.json && structured.json.inputs.budget_eur === 500, 'yaml integer stays a number');
checks.assert(structured.json && structured.json.inputs.features[1] === 'Voice editing', 'yaml list stays a list');
checks.assert(structured.json && structured.json.ai.defaults.auto === false && structured.json.ai.defaults.model === 'fast', 'ai defaults stay typed');
checks.assert(structured.json && structured.json.inputs.items[1].name === 'b', 'list items keep their own keys');
const clip = named(structured, 'clip');
checks.assert(clip && clip.options.duration === 5 && clip.options.start_frame === '@cover' && clip.dependencies.includes('cover'), 'option reference is a dependency');
checks.assert(named(structured, 'cover').options.aspect === '16:9', 'quoted ratio stays a string');

const crlf = parsed('\uFEFF---\r\nproduct: Tanit\r\n---\r\n~~~\rai note\r\nhello @product.\r\n~~~\r\n');
checks.assert(crlf.status === 0 && named(crlf, 'note') && named(crlf, 'note').keyword === 'ai', 'BOM, CRLF, and tilde fences parse');
checks.assert(crlf.json && named(crlf, 'note').references.length === 1 && named(crlf, 'note').references[0] === '@product', 'sentence period stays punctuation');

const literal = parsed('````markdown\n```ai description\nnot a block\n```\n````\n\n```ai shown\nSee name@example.com and https://example.com/@shown plus `@shown` and \\@shown and @shown.\n```\n');
checks.assert(literal.status === 0 && literal.json.blocks.length === 1 && literal.json.blocks[0].name === 'shown', 'a longer fence hides an example block');
checks.assert(literal.json.blocks[0].references.length === 1 && literal.json.blocks[0].references[0] === '@shown', 'email, URL, inline code, and escapes are not references');

const nested = parsed('- item\n\n  ```ai hidden\n  nope\n  ```\n\n```ai shown\nyes\n```\n');
checks.assert(nested.status === 0 && nested.json.blocks.length === 1 && nested.json.blocks[0].name === 'shown', 'an indented fence is not a block');
checks.assert(nested.json.diagnostics.some((item) => item.code === 'nested_fence'), 'nested fence warns');

function fails(text, code, label) {
  const result = parsed(text);
  checks.assert(result.status === 1 && result.json && result.json.code === code, label);
}

fails('---\ntitle: a\ntitle: b\n---\n', 'invalid_yaml', 'duplicate yaml keys fail');
fails('---\ntitle: [unterminated\n---\n', 'invalid_yaml', 'invalid yaml fails');
fails('---\ninput: 1\n---\n', 'reserved_namespace', 'reserved front matter keys fail');
fails('---\ncover: x\n---\n```image cover\ny\n```\n', 'namespace_collision', 'a block cannot reuse an input name');
fails('```ai document\nx\n```\n', 'reserved_namespace', 'a block cannot use a reserved name');
fails('```ai description\nx\n```\n```ai description\ny\n```\n', 'duplicate_name', 'duplicate block names fail');
fails('```ai 1bad\nx\n```\n', 'invalid_header', 'a malformed header fails');
fails('```pdf\nRead this.\n```\n', 'view_requires_reference', 'pdf prose is not a generation');
fails('```ai open\nno close\n', 'unclosed_fence', 'an unclosed fence fails');
fails(`---\ntitle: ${'x'.repeat(70 * 1024)}\n---\n`, 'front_matter_limit', 'oversized front matter fails');
fails('x'.repeat(2 * 1024 * 1024 + 1), 'source_limit', 'oversized source fails');

const ordinary = parsed('```json\n{"a": 1}\n```\n');
checks.assert(ordinary.status === 0 && ordinary.json.blocks.length === 0, 'unknown languages stay code');

finish(checks);
