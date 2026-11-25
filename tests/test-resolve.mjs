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

const campaign = page(`---
title: Launch
product: Tanit
language: en
---
\`\`\`ai brief
Hello @language @title.
Document @document.title / @document.product.
Mail name@example.com about \\@product and @product.
\`\`\`
\`\`\`ai later
Use @early.
\`\`\`
\`\`\`ai early
Ready @product.
\`\`\`
\`\`\`ai loop_a
See @loop_b.
\`\`\`
\`\`\`ai loop_b
See @loop_a.
\`\`\`
`);

const overridden = run(['resolve', campaign, '--block', 'brief', '--input', 'language=de', '--input', 'title=Other']);
checks.assert(overridden.status === 0 && overridden.json && overridden.json.ok === true, 'resolve exits 0');
if (!overridden.json) console.error(overridden.stdout, overridden.stderr, overridden.spawnError);
checks.assert(overridden.json.prompt.includes('Hello de Other.'), 'caller input replaces the whole value');
checks.assert(overridden.json.prompt.includes('Document Launch / Tanit.'), 'document metadata ignores caller overrides');
checks.assert(overridden.json.prompt.includes('Mail name@example.com about @product and Tanit.'), 'escapes and emails stay literal');
checks.assert(overridden.json.dependencies.length === 0, 'resolved inputs are not dependencies');

const order = run(['order', campaign]);
checks.assert(order.status === 1 && order.json && order.json.code === 'cycle', 'a reference cycle fails');
checks.assert(order.json.cycle.includes('loop_a') && order.json.cycle.includes('loop_b'), 'the cycle names both blocks');

const forward = page(`---
product: Tanit
---
\`\`\`ai later
Use @early.
\`\`\`
\`\`\`ai early
Ready.
\`\`\`
\`\`\`table show
@pricing
\`\`\`
\`\`\`excel pricing
Suggest tiers.
\`\`\`
`);
const forwardOrder = run(['order', forward]);
checks.assert(forwardOrder.status === 0 && forwardOrder.json.ok === true, 'forward references order');
const position = (id) => forwardOrder.json.order.indexOf(id);
checks.assert(position('early') !== -1 && position('early') < position('later'), 'early runs before later');
checks.assert(forwardOrder.json.views.includes('show'), 'the table is listed as a view');
checks.assert(!forwardOrder.json.order.includes('show'), 'views stay out of the generation order');

const missing = run(['resolve', forward, '--block', 'show']);
checks.assert(missing.status === 1 && missing.json.code === 'unresolved', 'a missing view binding is unresolved');

const table = run(['resolve', forward, '--block', 'show', '--bind', 'pricing=[["Free",1]]']);
checks.assert(table.status === 0 && table.json.view_only === true && table.json.prompt.includes('Free'), 'a sole table reference is a view');

const imageText = page('```image shot\n@description\n```\n');
const incompatible = run(['resolve', imageText, '--block', 'shot', '--bind', 'description=hello']);
checks.assert(incompatible.status === 1 && incompatible.json.code === 'incompatible', 'a text reference is not an image');

const imageFile = page('```image shot\n@photo\n```\n');
const photo = JSON.stringify({ kind: 'artifact', uri: 'asset://a', mime: 'image/png' });
const viewed = run(['resolve', imageFile, '--block', 'shot', '--bind', `photo=${photo}`]);
checks.assert(viewed.status === 0 && viewed.json.view_only === true && viewed.json.prompt.includes('image/png'), 'a compatible artifact is a view');

const spoken = page('```speech talk\n@description\n```\n');
const speech = run(['resolve', spoken, '--block', 'talk', '--bind', 'description=Hello there']);
checks.assert(speech.status === 0 && speech.json.view_only === false && speech.json.prompt === 'Hello there', 'speech synthesizes a sole text reference');

const field = page('```excel rows\ntable\n```\n```ai brief\n@rows[0][1]\n```\n');
const indexed = run(['resolve', field, '--block', 'brief', '--bind', 'rows=[["Free",9]]']);
checks.assert(indexed.status === 0 && indexed.json.prompt === '9', 'field and index paths resolve');

const callerBlock = run(['resolve', campaign, '--block', 'early', '--input', 'early=nope']);
checks.assert(callerBlock.status === 1 && callerBlock.json.code === 'namespace_collision', 'caller input cannot overwrite a block');

finish(checks);
