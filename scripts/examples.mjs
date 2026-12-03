#!/usr/bin/env node
import { existsSync, readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { PKG, createAssert, finish, requireExe, run } from '../tests/commons.mjs';

requireExe();
const checks = createAssert();
const root = join(PKG, 'examples');
const args = process.argv.slice(2);
const doRun = args.includes('--run');
const wanted = args.filter((name) => name !== '--run');
const folders = readdirSync(root)
  .filter((name) => statSync(join(root, name)).isDirectory())
  .sort();
const unknown = wanted.filter((name) => !folders.includes(name));
if (unknown.length) {
  console.error(`unknown example: ${unknown.join(', ')}`);
  console.error(`known: ${folders.join(', ')}`);
  process.exit(1);
}
const selected = wanted.length ? wanted : folders;

function labelOf(block) {
  return block.name || block.id;
}

const expectText = {
  campaign: 'Introduce Tanit to Content creators.',
  pricing: 'EUR',
  edit: '![photo](photo.png)',
  review: 'asset://review/report.pdf',
};

for (const name of selected) {
  const dir = join(root, name);
  const pages = readdirSync(dir).filter((file) => file.endsWith('.md') && !file.endsWith('_result.md')).sort();
  const inputs = join(dir, 'inputs.json');
  const inputArgs = existsSync(inputs) ? ['--inputs', inputs] : [];
  console.log(`\n${name}`);
  checks.assert(pages.length > 0, `${name} has a page`);
  for (const page of pages) {
    const file = join(dir, page);
    const parsed = run(['parse', file]);
    checks.assert(parsed.status === 0 && parsed.json && parsed.json.ok === true, `${name}/${page} parse`);
    if (!parsed.json || parsed.json.ok !== true) {
      console.error(parsed.stdout || parsed.stderr || parsed.spawnError);
      continue;
    }
    const ordered = run(['order', file]);
    checks.assert(ordered.status === 0 && ordered.json && ordered.json.ok === true, `${name}/${page} order`);
    if (!ordered.json || ordered.json.ok !== true) console.error(ordered.stdout || ordered.stderr);
    for (const block of parsed.json.blocks) {
      if (block.dependencies.length) continue;
      const label = labelOf(block);
      if (block.view_only) {
        const resolved = run(['resolve', file, '--block', block.id, ...inputArgs]);
        checks.assert(resolved.status === 0 && resolved.json && resolved.json.ok === true, `${name} resolve ${label}`);
        if (!resolved.json || resolved.json.ok !== true) console.error(resolved.stdout || resolved.stderr);
        continue;
      }
      const prepared = run(['prepare', file, '--block', block.id, ...inputArgs]);
      checks.assert(prepared.status === 0 && prepared.json && prepared.json.ok === true, `${name} prepare ${label}`);
      if (!prepared.json || prepared.json.ok !== true) console.error(prepared.stdout || prepared.stderr);
    }
    const out = file.replace(/\.md$/i, '_result.md');
    const rendered = run(['render', file, '--out', out, ...inputArgs, ...(doRun ? ['--run'] : [])], {
      timeout: doRun ? 300_000 : 20_000,
    });
    checks.assert(rendered.status === 0 && rendered.json && rendered.json.ok === true, `${name}/${page} render`);
    if (!rendered.json || rendered.json.ok !== true) console.error(rendered.stdout || rendered.stderr || rendered.spawnError);
    const written = existsSync(out) ? readFileSync(out, 'utf8') : '';
    checks.assert(written.trim().length > 0, `${name} wrote ${page.replace(/\.md$/i, '_result.md')}`);
    if (expectText[name]) checks.assert(written.includes(expectText[name]), `${name} result includes ${expectText[name]}`);
    if (name === 'campaign') {
      checks.assert(written.includes('![cover](cover.png)') && !written.includes('```image'), 'campaign cover is a relative markdown image');
      checks.assert(written.includes('```speech\nspeech.mp3\n```'), 'campaign speech is a relative path fence');
      checks.assert(written.includes('```video\nvideo.mp4\n```'), 'campaign video is a relative path fence');
    }
    if (doRun && name === 'math') checks.assert(written.includes('42'), 'math result includes 42');
  }
}

finish(checks);
